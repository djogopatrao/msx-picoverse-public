"""Alvo "openmsx": uma instância própria do emulador, com a mesma ROM da placa."""
import html
import os
import re
import select
import subprocess
import time

from alvo import Alvo, Erro, Registradores

PARES = {"PC": "pc", "SP": "sp", "AF": "af", "BC": "bc", "DE": "de", "HL": "hl", "IX": "ix", "IY": "iy",
         "AF'": "af2", "BC'": "bc2", "DE'": "de2", "HL'": "hl2"}


def tcl(s):
    return "".join("\\" + c if c in '\\"{}[]$; ' else c for c in str(s))


class OpenMSX(Alvo):
    nome = "openmsx"

    def __init__(self, rom, tipo="Yamanooto", maquina="C-BIOS_MSX2+", slot=1, oculto=False, extensoes=()):
        self.bps, self.slot, self.resto = {}, slot, ""
        amb = dict(os.environ, **({"SDL_AUDIODRIVER": "dummy", "SDL_VIDEODRIVER": "dummy"} if oculto else {}))
        self.p = subprocess.Popen(["openmsx", "-machine", maquina, "-cart", str(rom), "-romtype", tipo,
                                   *[x for e in extensoes for x in ("-ext", e)],
                                   "-control", "stdio"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL, env=amb)
        try:
            self.p.stdin.write(b"<openmsx-control>\n")
            self.tcl("set renderer none" if oculto else "set renderer SDLGL-PP")
            self.tcl("set ::pvdbg_n 0")
            nomes = [a or b for a, b in re.findall(r"\{([^{}]*)\}|(\S+)", self.tcl("debug list"))]
            nome = os.path.basename(str(rom)) + " romblocks"
            self.blocos = nome if nome in nomes else None
        except BaseException:
            self.fechar()
            raise

    def tcl(self, c, prazo=10.0):
        try:
            self.p.stdin.write(f"<command>{html.escape(c, quote=False)}</command>\n".encode())
            self.p.stdin.flush()
        except (OSError, ValueError):
            raise Erro("O openMSX foi fechado; abra de novo.") from None
        fim = time.monotonic() + prazo
        while True:
            m = re.search(r'<reply result="(ok|nok)">(.*?)</reply>', self.resto, re.S)
            if m:
                self.resto = self.resto[m.end():]
                if m[1] == "nok":
                    raise Erro("openMSX: " + html.unescape(m[2]))
                return html.unescape(m[2])
            if not select.select([self.p.stdout], [], [], max(0, fim - time.monotonic()))[0]:
                raise Erro("O openMSX não respondeu")
            b = os.read(self.p.stdout.fileno(), 65536)
            if not b:
                raise Erro("O openMSX fechou (ROM, máquina ou tipo de ROM inválidos?)")
            self.resto += b.decode("utf-8", "replace")

    def ligar(self):
        self.tcl("set power on")

    def fechar(self):
        self.p.kill()
        self.p.wait()

    def _parado(self):
        if self.tcl("debug breaked") != "1":
            raise Erro("O openMSX está rodando: só dá para fazer isso parado num breakpoint.")

    def estado(self):
        parado = self.tcl("debug breaked") == "1"
        return {"parado": parado, "pc": int(self.tcl("reg pc")) if parado else None,
                "paradas": int(self.tcl("set ::pvdbg_n"))}

    def bancos(self):
        if not self.blocos:
            raise Erro("Este tipo de ROM não mostra os bancos no openMSX")
        return [int(self.tcl(f"debug read {tcl(self.blocos)} {a}")) for a in range(0x4000, 0xC000, 0x2000)]

    def breakpoints(self):
        return list(self.bps)

    def por(self, a, banco=None):
        if (a, banco) in self.bps:
            return
        c = f"[pc_in_slot {self.slot} X]"
        if banco is not None:
            self.bancos()
            c += f" && [debug read {tcl(self.blocos)} {a}] == {banco}"
        self.bps[a, banco] = self.tcl(f"debug set_bp {a} {{{c}}} {{incr ::pvdbg_n; debug break}}")

    def tirar(self, a, banco=None):
        if (a, banco) not in self.bps:
            raise Erro("Esse breakpoint não existe")
        self.tcl(f"debug remove_bp {self.bps.pop((a, banco))}")

    def registradores(self):
        self._parado()
        v = [int(x) for x in self.tcl("list " + " ".join(f"[reg {r}]" for r in [*PARES.values(), "i", "iff"])).split()]
        return Registradores(zip(PARES, v), I=v[-2], IFF=v[-1] & 1)

    def mudar_registradores(self, r):
        self._parado()
        for n, reg in PARES.items():
            self.tcl(f"reg {reg} {r[n]}")

    def ler(self, a, n):
        self._parado()
        return bytes.fromhex(self.tcl(f"binary encode hex [debug read_block memory {a} {n}]"))

    def escrever(self, a, dados):
        self._parado()
        self.tcl(f"debug write_block memory {a} [binary decode hex {dados.hex()}]")

    def entrada(self, porta, n=1):
        self._parado()
        return bytes(int(self.tcl(f"debug read ioports {porta & 0xFF}")) for _ in range(n))

    def saida(self, porta, dados):
        self._parado()
        for b in dados:
            self.tcl(f"debug write ioports {porta & 0xFF} {b}")

    def vram(self, a, n):
        self._parado()
        return bytes.fromhex(self.tcl(f"binary encode hex [debug read_block VRAM {a} {n}]"))

    def soltar(self):
        self._parado()
        self.tcl("debug cont")
