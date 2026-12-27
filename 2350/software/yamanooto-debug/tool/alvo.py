"""O que a placa e o openMSX têm em comum."""
import time

from z80dis import desmontar, vale


class Erro(Exception):
    pass


class Registradores(dict):
    def __init__(self, *a, **k):
        super().__init__(*a, **k)

    def texto(self):
        f = self["AF"] & 0xFF
        flags = "".join(c if f & 128 >> i else "-" for i, c in enumerate("SZ5H3PNC"))
        p = [f"{n}={self[n]:04X}" for n in ("PC", "SP", "AF", "BC", "DE", "HL", "IX", "IY", "AF'", "BC'", "DE'", "HL'")]
        return " ".join(p[:8]) + "\n" + " ".join(p[8:]) + f" I={self['I']:02X} IFF={self['IFF']} flags={flags}"


class Alvo:
    """Cada alvo tem estado, bancos, breakpoints, por, tirar, registradores,
    mudar_registradores, ler, escrever, entrada, saida, soltar e fechar."""
    PRIMEIRO, ULTIMO = 0x4000, 0xBFFD       # onde a placa consegue parar

    def pode_parar(self, a):
        return self.PRIMEIRO <= a <= self.ULTIMO and not 0x7FFA <= a < 0x8000

    def esperar(self, segundos, paradas=None):
        fim = time.monotonic() + segundos
        while True:
            e = self.estado()
            if e["parado"] and e["paradas"] != paradas:
                return e
            if time.monotonic() >= fim:
                return e
            time.sleep(0.005)

    def continuar(self, segundos=2.0):
        n = self.estado()["paradas"]
        self.soltar()
        return self.esperar(segundos, n)

    def seguintes(self, por_cima=False):
        """Endereço em que o Z80 estará depois da instrução atual."""
        r = self.registradores()
        pc = r["PC"]
        t, n, tipo, cond, alvo = desmontar(pc, self.ler_volta(pc, 4))
        prox = (pc + n) & 0xFFFF
        if tipo == "djnz":
            d = alvo if (r["BC"] >> 8) != 1 else prox
        elif tipo is None or tipo == "halt" or not vale(cond, r["AF"] & 0xFF):
            d = prox
        elif tipo == "call":
            d = prox if por_cima or not self.pode_parar(alvo) else alvo
        elif tipo == "ret":
            d = int.from_bytes(self.ler_volta(r["SP"], 2), "little")
        else:
            d = r[alvo] if tipo == "jp(rr)" else alvo
        return t, d

    def ler_volta(self, a, n):
        k = min(n, 0x10000 - a)
        return self.ler(a, k) + (self.ler(0, n - k) if n > k else b"")

    def passo(self, por_cima=False, segundos=2.0):
        t, d = self.seguintes(por_cima)
        if not self.pode_parar(d):
            raise Erro(f"{t} vai para {d:04X}h, fora do cartucho, onde não dá para parar. "
                       "Ponha um breakpoint na volta e mande continuar.")
        novo = (d, None) not in self.breakpoints()
        if novo:
            self.por(d)
        try:
            return self.continuar(segundos)
        finally:
            if novo:
                self.tirar(d)

    def listagem(self, a, linhas):
        m = self.ler_volta(a, linhas * 4)
        s, i = [], 0
        for _ in range(linhas):
            t, n, *_ = desmontar(a + i & 0xFFFF, m[i:i + 4])
            s.append(f"{a + i & 0xFFFF:04X}  {m[i:i + n].hex(' '):<12} {t}")
            i += n
        return "\n".join(s)
