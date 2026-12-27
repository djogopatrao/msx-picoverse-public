"""MSX de brinquedo: Z80 emulado com o cartucho ligado ao dbg.h compilado."""
import ctypes
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import z80

AQUI = Path(__file__).resolve().parent
sys.path.insert(0, str(AQUI.parent / "tool"))
SDCC = Path(os.environ.get("SDCC_BIN") or Path(shutil.which("sdasz80") or "sdasz80").parent)


def montar_jogo():
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        (t / "j.s").write_text((AQUI / "jogo.s").read_text())
        for c in (["sdasz80", "-los", "j.s"], ["sdldz80", "-im", "j.ihx", "j.rel"]):
            r = subprocess.run([str(SDCC / c[0]), *c[1:]], cwd=t, capture_output=True, text=True)
            assert r.returncode == 0 and "rror" not in r.stdout + r.stderr, r.stdout + r.stderr
        m = bytearray(b"\xFF" * 0x10000)
        for l in (t / "j.ihx").read_text().split():
            b = bytes.fromhex(l[1:])
            if b[3] == 0:
                m[(b[1] << 8 | b[2]):(b[1] << 8 | b[2]) + b[0]] = b[4:4 + b[0]]
        sim = {n: int(a, 16) for a, n in re.findall(r"\b([0-9A-F]{8})  (\w+)", (t / "j.map").read_text())}
    rom = bytearray(b"\xFF" * 0x20000)
    rom[0:0x4000] = m[0x4000:0x8000]
    for b, soma in ((4, 0x4141), (5, 0x0907)):
        rom[b * 0x2000 + 0x1000:b * 0x2000 + 0x1100] = m[0x9000:0x9100]
        i = rom.index(b"\x01\x41\x41", b * 0x2000)
        rom[i + 1:i + 3] = soma.to_bytes(2, "little")
    # Dados reconhecíveis sob a janela do monitor
    rom[0x3C00:0x3F00] = bytes((i * 7 + 3) & 0xFF for i in range(0x300))
    return bytes(rom), sim


class MSX:
    def __init__(self, rom, sim, pasta, semente=0, frio=True):
        so = Path(pasta) / "ponte.so"
        if not so.exists():
            subprocess.run(["gcc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Wno-unused-function",
                            "-Wno-return-type", str(AQUI / "ponte.c"), "-o", str(so)], check=True)
        self.lib = ctypes.CDLL(str(so))
        self.lib.ligar(rom, len(rom), frio)
        self.sorte = random.Random(semente)
        self.sim, self.portas = sim, {}
        self.traco, self.ints = None, 0
        self.dobra, self.ultimo, self.dobradas = 0.0, 0, 0     # R800: chance de reler o 1º byte depois de um salto
        m = self.m = z80.Z80Machine()
        # "BIOS": a interrupção guarda tudo e chama a rotina do cartucho
        m.set_memory_block(0x38, bytes.fromhex("f5c5d5e5cd") + sim["isr"].to_bytes(2, "little")
                           + bytes.fromhex("e1d1c1f1fbc9"))
        m.mark_addrs(0x4000, 0x8000, m.READ_MARK)
        m.mark_addrs(0x4000, 0x8000, m.WRITE_MARK)
        m.set_read_callback(self.le)
        m.set_write_callback(lambda a, v: self.lib.esc(a, v))
        m.set_input_callback(lambda p: self.portas.get(p & 0xFF, 0xFF))
        m.set_output_callback(lambda p, v: self.portas.__setitem__(p & 0xFF, v))
        m.pc, m.sp, m.i = sim["init"], 0xF000, 0

    def le(self, a):
        v = self.lib.le(a)
        # O byte de ordem do monitor fica de fora: é dado, e o R800 não o relê
        if self.dobra and a != self.ultimo + 1 and a & 0x3FFF != 0x3D80 and self.sorte.random() < self.dobra:
            self.lib.tempo(self.sorte.randint(1, 9))      # o intervalo real não é conhecido
            v = self.lib.le(a)
            self.dobradas += 1
        self.ultimo = a
        if self.traco is not None:
            self.traco.append((a, v))
        return v

    def andar(self, instrucoes=1, taxa=0.0):
        m = self.m
        for _ in range(instrucoes):
            m.ticks_to_stop = 1
            m.run()
            self.lib.servico(3)
            if taxa and m.iff1 and self.sorte.random() < taxa and not m.int_disabled:
                self.ints += bool(m.on_handle_active_int())

    def acabou(self):
        return self.m.halted


class Direto:
    """Canal sem USB: enquanto espera a resposta, o Z80 anda."""

    def __init__(self, msx, taxa=0.0):
        self.x, self.taxa, self.b = msx, taxa, ctypes.create_string_buffer(8192)

    def pedir(self, linha, prazo=None, fim_da_linha=""):
        self.x.lib.envia((linha + "\n").encode())
        r = b""
        for _ in range(200000):
            self.x.andar(1, self.taxa)
            n = self.x.lib.recebe(self.b)
            r += self.b.raw[:n]
            if r.endswith(b"\n"):
                return r.decode().strip()
        raise TimeoutError

    def fechar(self):
        pass
