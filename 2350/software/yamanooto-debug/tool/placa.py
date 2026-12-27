"""Alvo "placa": o MSX real, pelo firmware depurador do PicoVerse 2350, por USB."""
import glob
import hmac
import os
import select
import socket
import time

try:
    import termios
except ImportError:         # Windows
    termios = None

from alvo import Alvo, Erro, Registradores

ORDEM = ("AF", "HL", "SP", "HL'", "DE'", "BC'", "AF'", "IY", "IX", "DE", "BC", "IFF_I")
NOME_USB = "PicoVerse_Depurador"


class Canal:
    """Linhas de pedido e resposta sobre _ler(segundos) -> bytes e _escrever(bytes)."""

    def pedir(self, linha, prazo=2.0, fim_da_linha=""):
        """Devolve a primeira linha que termina com fim_da_linha; as outras são respostas atrasadas."""
        fim, dados = time.monotonic() + prazo, b""
        self._escrever(linha.encode() + b"\n")
        while True:
            t = fim - time.monotonic()
            if t <= 0:
                raise TimeoutError
            dados += self._ler(t)
            *linhas, dados = dados.split(b"\n")
            for l in linhas:
                l = l.decode("ascii", "replace").strip()
                if l.endswith(fim_da_linha):
                    return l


class Serial(Canal):
    """Porta serial do Linux e do macOS, sem bibliotecas."""

    def __init__(self, porta):
        self.fd = os.open(porta, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            a = termios.tcgetattr(self.fd)
            a[0] = a[1] = a[3] = 0
            a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
            a[4] = a[5] = termios.B115200       # nunca 1200: põe o Pico em BOOTSEL
            termios.tcsetattr(self.fd, termios.TCSANOW, a)
            termios.tcflush(self.fd, termios.TCIOFLUSH)
        except BaseException:
            os.close(self.fd)
            raise

    def _escrever(self, b):
        while b:
            if not select.select([], [self.fd], [], 2)[1]:
                raise TimeoutError
            b = b[os.write(self.fd, b):]

    def _ler(self, t):
        if not select.select([self.fd], [], [], t)[0]:
            return b""
        b = os.read(self.fd, 4096)
        if not b:
            raise OSError("a porta fechou")
        return b

    def fechar(self):
        os.close(self.fd)


class SerialWindows(Canal):
    def __init__(self, porta):
        import serial
        self.s = serial.Serial(porta, 115200, timeout=0.02, write_timeout=2)

    def _escrever(self, b):
        self.s.write(b)

    def _ler(self, t):
        self.s.timeout = min(t, 0.02)
        return self.s.read(max(1, self.s.in_waiting))

    def fechar(self):
        self.s.close()


class Rede(Canal):
    """A placa ligada a outro computador, que roda ponte.py. A senha não passa pela rede; os dados
    passam sem cifra: usar só na rede local."""

    def __init__(self, destino, senha):
        maquina, porta = destino.rsplit(":", 1)
        self.s = socket.create_connection((maquina, int(porta)), 5)
        try:
            self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            desafio = b""
            while not desafio.endswith(b"\n"):
                desafio += self._ler(5) or self._cair("a ponte não respondeu")
            self._escrever(prova(senha, desafio.strip()) + b"\n")
            r = b""
            while not r.endswith(b"\n"):
                r += self._ler(5) or self._cair("a ponte não respondeu")
            if r != b"ok\n":
                raise Erro("A ponte recusou: " + r.decode("utf-8", "replace").strip())
        except BaseException:
            self.fechar()
            raise

    def _cair(self, m):
        raise OSError(m)

    def _escrever(self, b):
        self.s.settimeout(2)
        self.s.sendall(b)

    def _ler(self, t):
        self.s.settimeout(t)
        try:
            return self.s.recv(4096) or self._cair("a ponte fechou a conexão")
        except TimeoutError:
            return b""

    def fechar(self):
        self.s.close()


def prova(senha, desafio):
    return hmac.new(senha.encode(), desafio, "sha256").hexdigest().encode()


def achar_porta():
    p = glob.glob(f"/dev/serial/by-id/*{NOME_USB}*") or glob.glob("/dev/cu.usbmodem*")
    if not p and not termios:
        try:
            from serial.tools import list_ports
        except ImportError:
            raise Erro("No Windows é preciso o pyserial: py -m pip install pyserial") from None
        p = [x.device for x in list_ports.comports() if x.vid == 0x2E8A]
    if not p:
        raise Erro("Placa não encontrada na USB. O MSX está ligado, com o firmware depurador, e o cabo conectado?")
    return p[0]


def abrir_canal(porta=None):
    porta = porta or os.environ.get("PVDBG_PORTA") or achar_porta()
    if porta.startswith("tcp:"):
        return Rede(porta[4:], os.environ.get("PVDBG_SENHA", ""))
    return Serial(porta) if termios else SerialWindows(porta)


class Placa(Alvo):
    nome = "placa"

    def __init__(self, abrir=None):
        self.abrir = abrir or abrir_canal
        self.s = None

    def fechar(self):
        if self.s:
            self.s.fechar()
            self.s = None

    def _abrir(self):
        try:
            self.s = self.abrir()
            marca = f"{int.from_bytes(os.urandom(4)):08X}"
            v = self.s.pedir(f"\nV {marca}", fim_da_linha=marca)
            if v != f"+PVDBG 02 {marca}":
                raise Erro(f"A placa respondeu {v!r}: não é o firmware depurador, ou é de outra versão")
        except (OSError, TimeoutError) as e:
            self.fechar()
            raise Erro(f"Sem conversa com a placa: {e or 'não respondeu'}") from None
        except Erro:
            self.fechar()
            raise

    def pedir(self, linha):
        if not self.s:
            self._abrir()
        try:
            r = self.s.pedir(linha)
        except (OSError, TimeoutError):
            # Não repete a ordem: não dá para saber se ela foi cumprida.
            self.fechar()
            raise Erro("A conversa com a placa caiu (reset do MSX ou cabo?). O resultado do último pedido é "
                       "desconhecido; peça o estado de novo.") from None
        if r[:1] != "+":
            raise Erro({"-rodando": "O programa está rodando: só dá para fazer isso parado num breakpoint.",
                        "-cheio": "A placa aceita no máximo 32 breakpoints."}.get(r, f"A placa recusou: {r[1:]}"))
        return r[1:]

    # --- interface comum
    def estado(self):
        e, pc, n, dados, cortes = self.pedir("?").split()
        return {"parado": e == "S", "pc": int(pc, 16) if e == "S" else None, "paradas": int(n, 16),
                "leituras_de_dado_em_breakpoint": int(dados, 16), "sequencias_cortadas": int(cortes, 16)}

    def releituras(self):
        """Bytes que o R800 leu de novo ao continuar: quantos, e o maior intervalo em us."""
        return tuple(int(x, 16) for x in self.pedir("R").split())

    def sons(self):
        """Últimos sons de 1 bit (golpes, vozes) vistos pelo cartucho, do mais antigo ao mais novo; ver ouvido.h."""
        sinal = lambda x: x - (x >> 31 << 32)
        total, r = int(self.pedir("S 0").split()[0], 16), []
        for i in range(max(0, total - 64), total):
            w = [int(x, 16) for x in self.pedir(f"S {i % 64:X}").split()[1:]]
            r.append({"n": i + 1, "ms": w[0], "dura_ms": w[1] / 1000, "inversoes": w[2], "volume": w[3] & 255, "motor": w[3] >> 8,
                      "regs_antes": b"".join(x.to_bytes(4, "little") for x in w[4:7]).hex(" "), "media": sinal(w[7]), "nivel": w[8],
                      "nivel_fm": w[9], "min": sinal(w[10]), "max": sinal(w[11]), "intervalo_us": w[12]})
        return r

    def bancos(self):
        t = self.pedir("K")
        return [int(t[i:i + 4], 16) for i in range(0, 16, 4)]

    def breakpoints(self):
        t = self.pedir("L")
        return [(int(t[i:i + 4], 16), None if t[i + 4:i + 8] == "FFFF" else int(t[i + 4:i + 8], 16))
                for i in range(0, len(t), 8)]

    def por(self, a, banco=None):
        self.pedir(f"B {a:04X} {0xFFFF if banco is None else banco:04X}")

    def tirar(self, a, banco=None):
        self.pedir(f"D {a:04X} {0xFFFF if banco is None else banco:04X}")

    def armar(self):
        """Os breakpoints atuais valem também na próxima partida do MSX (reset), uma vez só."""
        self.pedir("A")

    def registradores(self):
        b = bytes.fromhex(self.pedir("G"))
        v = {n: b[2 + 2 * i] | b[3 + 2 * i] << 8 for i, n in enumerate(ORDEM)}
        x = v.pop("IFF_I")
        return Registradores(v, PC=b[0] << 8 | b[1], I=x >> 8, IFF=x >> 2 & 1)

    def mudar_registradores(self, r):
        # Os outros bits do byte de IFF não importam: vêm de um LD A,I
        v = dict(r, IFF_I=r["I"] << 8 | r["IFF"] << 2)
        self.pedir(f"W {r['PC']:04X} " + b"".join(v[n].to_bytes(2, "little") for n in ORDEM).hex())

    def ler(self, a, n):
        d = b""
        while len(d) < n:
            d += bytes.fromhex(self.pedir(f"M {a + len(d):04X} {min(256, n - len(d)):X}"))
        return d

    def escrever(self, a, dados):
        for i in range(0, len(dados), 256):
            self.pedir(f"m {a + i:04X} {dados[i:i + 256].hex()}")

    def entrada(self, porta, n=1):
        return bytes.fromhex(self.pedir(f"I {porta:04X} {n:X}"))

    def saida(self, porta, dados):
        self.pedir(f"O {porta:04X} {dados.hex()}")

    def vram(self, a, n):
        """MSX2 ou melhor. Muda o endereço de VRAM do VDP: pare fora de uma escrita na tela."""
        self.saida(0x99, bytes([a >> 14, 0x8E, a & 0xFF, a >> 8 & 0x3F]))
        return b"".join(self.entrada(0x98, min(256, n - i)) for i in range(0, n, 256))

    def soltar(self):
        self.pedir("C")
