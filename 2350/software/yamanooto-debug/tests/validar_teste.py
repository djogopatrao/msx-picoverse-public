#!/usr/bin/env python3
"""Ensaia o pacote de validação, numa cópia, contra a placa simulada: direto, pela ponte de rede, com reset e
com defeitos plantados. Uso: validar_teste.py [cenário]"""
import atexit
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import z80
from mcp_completo import PlacaFalsa
from msx_sim import MSX
from preparar_validacao import RAIZ, rom_de_validacao


class Placa2(PlacaFalsa):
    pedido = False

    def run(self):
        x, andar = self.x, self.x.andar
        def com_reset(n, taxa):
            if self.pedido:                     # reset: Pico e Z80 reiniciam, a RAM do Pico fica
                self.pedido = False
                x.lib.ligar(self.rom, len(self.rom), False)
                m = x.m
                m.pc, m.sp, m.iff1, m.iff2, m.halted = x.sim["init"], 0xF000, 0, 0, False
            andar(n, taxa)
        x.andar = com_reset
        super().run()


def rodar(cenario):
    rom, sim = rom_de_validacao()
    with tempfile.TemporaryDirectory() as t:
        shutil.copytree(RAIZ / "out/validacao", Path(t) / "validacao")
        d, x = Path(t) / "validacao", MSX(rom, sim, t)
        if cenario == "defeito":                # um bit errado em cada 1000 bytes escritos na memória
            le, n = x.lib.le, [0]
            def ruim(a):
                dado = x.lib.estado() == 7 and a & 0x3F00 == 0x3E00    # o que o monitor copia para a RAM
                n[0] += dado
                return le(a) ^ (dado and n[0] % 1000 == 0)
            x.lib.le = ruim
            x.m.set_read_callback(ruim)
        p = Placa2(x)
        p.rom = rom
        p.start()
        amb, ponte, serial = dict(os.environ), None, ["--serial", p.porta]
        if cenario == "ponte":
            ponte = subprocess.Popen([sys.executable, str(d / "ponte.py"), "--porta", "0", "--serial", p.porta],
                                     stdout=subprocess.PIPE, text=True)
            atexit.register(ponte.kill)
            ponte.stdout.readline()
            porta, senha = re.search(r"PVDBG_PORTA=tcp:\S+:(\d+) PVDBG_SENHA=(\w+)", ponte.stdout.readline()).groups()
            serial = []
            amb.update(PVDBG_PORTA=f"tcp:127.0.0.1:{porta}", PVDBG_SENHA="errada")
            r = subprocess.run([sys.executable, str(d / "validar.py"), "--sem-reset", "--saida", f"{t}/r"], env=amb,
                               capture_output=True, text=True, timeout=30)
            assert "a senha está errada" in r.stdout and r.returncode == 1, r.stdout + r.stderr
            amb["PVDBG_SENHA"] = senha
        try:
            q = subprocess.Popen([sys.executable, "-u", str(d / "validar.py"), "--saida", f"{t}/r", *serial,
                                  *([] if cenario == "reset" else ["--sem-reset"])], env=amb, stdout=subprocess.PIPE,
                                 stderr=subprocess.STDOUT, text=True)
            s = ""
            for l in q.stdout:
                s += l
                if "APERTE O RESET" in l:
                    time.sleep(0.5)
                    p.pedido = True
            q.wait()
        finally:
            p.fim = True
            if ponte:
                ponte.kill()
        print(f"--- {cenario}\n{s}", flush=True)
        if cenario == "defeito":
            assert q.returncode == 1 and "FALHOU" in s
        else:
            assert q.returncode == 0 and "TUDO CERTO" in s
        assert cenario != "reset" or "parou no INIT" in s


if __name__ == "__main__":
    if len(sys.argv) > 1:
        rodar(sys.argv[1])
    else:
        ps = {c: subprocess.Popen([sys.executable, __file__, c]) for c in ("reset", "ponte", "defeito")}
        ruins = [c for c, p in ps.items() if p.wait()]
        print(f"FALHOU {ruins}" if ruins else "validação ensaiada: tudo certo")
        sys.exit(bool(ruins))
