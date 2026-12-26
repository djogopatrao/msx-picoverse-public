#!/usr/bin/env python3
"""Executa gravar_parte() da ROM teste_gravar no openMSX, que emula a flash do
Yamanooto de forma independente. As portas de rede não existem ali, então a
rotina é chamada direto. Uso: python3 gravar_openmsx.py [máquina ...]"""
import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

O = Path(__file__).resolve().parents[2] / "rom_teste/out"
SYM, MAPA = (O / "teste_gravar.sym").read_text(), (O / "teste_gravar.map").read_text()


def rel(n):
    return int(re.search(r"^\s*(?:\w+\s+)?" + n + r"\s+([0-9A-F]{4,8})\s+\w+", SYM, re.M | re.I).group(1), 16)


FIM_ASM = int(re.search(r"([0-9A-F]{8})\s+_fl_fim\s", MAPA).group(1), 16)    # onde começam os dados do C
COPIAR = int(re.search(r"([0-9A-F]{8})\s+_flash_copiar\s", MAPA).group(1), 16)
COD = int(re.search(r"([0-9A-F]{8})\s+_principal\s", MAPA).group(1), 16) - rel("_principal")
V = {n: rel("_" + n) + FIM_ASM for n in ("parte", "salvo", "gravados", "flash_erros")}
TCL = f"""set renderer none
set throttle off
proc w {{a v}} {{ debug write memory $a $v }}
proc r {{a}} {{ debug read memory $a }}
set k 0
set problemas 0
set espera 0
proc passo {{}} {{
  global k problemas espera
  # Espera a rotina voltar; pode-se cair dentro de uma interrupção.
  if {{$k > 0 && [reg pc] != 0xE900}} {{
    if {{[incr espera] < 2000}} {{ after time 0.0013 passo; return }}
    incr problemas
  }}
  set espera 0
  if {{$k == 11}} {{
    set f [open $::env(SAIDA) w]
    puts $f "[r {V['gravados']}] [r {V['flash_erros']}] $problemas [r 0x8000] [r 0x80FF] [r 0x8100]"
    close $f
    exit
  }}
  if {{$k == 0}} {{ w {V['salvo']} 77; w {V['gravados']} 0; w {V['flash_erros']} 0; w 0xE900 0x18; w 0xE901 0xFE }}
  w {V['parte']} [expr {{$k ? $k - 1 : 0}}]; w 0xE8FE 0x00; w 0xE8FF 0xE9; reg sp 0xE8FE
  reg pc [expr {{$k ? {rel('_gravar_parte') + COD} : {COPIAR}}}]
  incr k
  after time 3 passo
}}
proc comecar {{}} {{
  # Só começa com a ROM parada no laço final, fora de uma interrupção.
  if {{[reg pc] >= 0x4010 && [reg pc] < 0x4080}} {{ passo }} else {{ after time 0.001 comecar }}
}}
after time 25 comecar
"""


def main():
    # Uma máquina por processo, todas ao mesmo tempo.
    ok, ps = True, []
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / "t.tcl").write_text(TCL)
        # Pasta de usuário própria: o openMSX guarda a flash em disco e, na vez
        # seguinte, rodaria a versão antiga da ROM.
        for m in sys.argv[1:] or ["Philips_VG_8020", "Philips_NMS_8250", "Panasonic_FS-A1ST"]:
            casa = Path(d) / f"casa_{m}"
            (casa / "share").mkdir(parents=True)
            for x in (Path.home() / ".openMSX/share").iterdir():
                if x.name != "settings.xml":        # o openMSX o regrava ao sair
                    (casa / "share" / x.name).symlink_to(x)
            ps.append((m, subprocess.Popen(
                ["openmsx", "-machine", m, "-cart", str(O / "teste_gravar.rom"), "-romtype", "Yamanooto",
                 "-script", f"{d}/t.tcl"], env={**os.environ, "SAIDA": f"{d}/{m}", "OPENMSX_HOME": str(casa)},
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)))
        fim = time.monotonic() + 50
        for m, p in ps:
            try:
                p.wait(max(0.1, fim - time.monotonic()))
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
            s = Path(d) / m
            v = s.read_text().split() if s.exists() else ["sem resposta"]
            certo = v == ["1", "0", "0", "77", str((255 * 31 + 77) & 255), "255"]
            print(m, "gravação certa" if certo else f"FALHOU {v}")
            ok &= certo
    return not ok


if __name__ == "__main__":
    sys.exit(main())
