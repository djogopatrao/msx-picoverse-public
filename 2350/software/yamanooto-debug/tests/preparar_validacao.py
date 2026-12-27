#!/usr/bin/env python3
"""Monta a pasta out/validacao, usada pelo computador perto do MSX: UF2, programas e resultados esperados."""
import json
import sys
from pathlib import Path

from msx_sim import montar_jogo
from simular import NOMES, REGS, Ref

RAIZ = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(RAIZ / "tool"))
from montar_uf2 import montar               # noqa: E402

LEIA = """VALIDAÇÃO DO DEPURADOR NO MSX REAL

CABO: um cabo USB de dados comum serve: o diodo D1 da placa impede que a USB alimente o MSX.
Ligue o MSX primeiro e o USB depois; ao terminar, tire o USB antes de desligar o MSX. Deixe o computador ligado
enquanto o cabo estiver conectado. Para GRAVAR, cartucho FORA do MSX.

1. Grave validacao.uf2: cartucho fora do MSX, segure BOOTSEL, ligue o USB e copie o arquivo.
2. Tire o USB. Com o MSX desligado, ponha o cartucho. Ligue o MSX e depois conecte o USB. A tela fica parada: é normal.
3. Neste computador, nesta pasta:
     Linux/macOS:  python3 validar.py
     Windows:      py -m pip install pyserial    e depois    py validar.py
   Se der "Permission denied" no Linux: sudo usermod -aG dialout $USER, e entre de novo na sessão.
4. Quando ele pedir, aperte o reset do MSX. Leva poucos minutos.
5. Traga o arquivo resultado_*.txt.

Para o Claude usar a placa de outra máquina da rede local: python3 ponte.py, e siga o que ele mostrar.
Para voltar ao normal, grave o UF2 de costume.
"""


def rom_de_validacao():
    rom, sim = montar_jogo()
    rom = bytearray(rom)
    i = sim["fim"] - 0x4000
    assert rom[i:i + 3] == b"\xF3\x76\xC3"
    rom[i + 1] = 0                          # NOP: recomeça em vez de parar
    return bytes(rom), sim


def esperado(sim):
    def regs(r):
        return dict(zip(NOMES, (getattr(r.m, k) for k in REGS)), IFF=int(r.m.iff2))

    pontos = {}
    for n in ("p1", "p2", "pd1", "pd3", "pd4", "sub1", "banco"):
        r, pontos[n] = Ref(), []
        for _ in range(8):
            r.ate(sim[n])
            pontos[n].append(regs(r))
    r, passos = Ref(), []
    r.ate(sim["p1"])
    for _ in range(300):
        r.instrucao()
        passos.append(regs(r))
    r = Ref()
    r.ate(sim["fim"])
    return {"simbolos": sim, "pontos": pontos, "passos": passos,
            "fim": [(a, bytes(r.m.memory[a:a + n]).hex()) for a, n in ((0xC000, 4), (0xC200, 16))]}


def main():
    rom, sim = rom_de_validacao()
    d = RAIZ / "out/validacao"
    d.mkdir(parents=True, exist_ok=True)
    fw = (RAIZ / "pico/dist/yamanooto.bin").read_bytes()
    bios = (RAIZ.parent / "yamanooto/fmpac/FMPCCMFC.BIN").read_bytes()
    (d / "validacao.uf2").write_bytes(montar(fw, rom, "validacao", bios, False))
    (d / "validacao.rom").write_bytes(rom)
    (d / "esperado.json").write_text(json.dumps(esperado(sim)))
    (d / "LEIA.txt").write_text(LEIA, encoding="utf-8")
    for f in ("alvo.py", "placa.py", "z80dis.py", "validar.py", "ponte.py"):
        (d / f).write_bytes((RAIZ / "tool" / f).read_bytes())
    print(d)


if __name__ == "__main__":
    main()
