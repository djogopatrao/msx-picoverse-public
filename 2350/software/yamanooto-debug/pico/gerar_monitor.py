#!/usr/bin/env python3
"""Monta monitor.s nas duas bases e grava monitor.h. Uso: gerar_monitor.py [pasta do SDCC]; sem ela, usa SDCC_BIN ou o PATH"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

AQUI = Path(__file__).resolve().parent
SDCC = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(os.environ.get("SDCC_BIN") or Path(shutil.which("sdasz80") or "sdasz80").parent)


def montar(base):
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        (t / "m.s").write_text(f"BASE = 0x{base:04X}\n" + (AQUI / "monitor.s").read_text())
        for c in (["sdasz80", "-los", "m.s"], ["sdldz80", "-i", "m.ihx", "m.rel"]):
            r = subprocess.run([str(SDCC / c[0]), *c[1:]], cwd=t, capture_output=True, text=True)
            if r.returncode or "rror" in r.stdout + r.stderr:
                raise SystemExit(r.stdout + r.stderr)
        img, fim = bytearray(0x180), 0
        for l in (t / "m.ihx").read_text().split():
            b = bytes.fromhex(l[1:])
            if b[3] == 0:
                a = (b[1] << 8 | b[2]) - base
                img[a:a + b[0]] = b[4:4 + b[0]]
                if a < 0x170:
                    fim = max(fim, a + b[0])
        assert len(img) == 0x180 and fim <= 0x170, hex(fim)
        assert img[0x17B - 3] == 0 and img[0x17B - 2] == 0xC3, img[0x170:].hex()
        return bytes(img), fim


def main():
    a, fim = montar(0x7C00)
    b, _ = montar(0xBC00)
    di = a.index(0xF3)
    assert a[di + 1:di + 3] == b"\xED\x73" and di == b.index(0xF3)
    s = "// Gerado por gerar_monitor.py a partir de monitor.s: não editar.\n"
    push = a.index(0xF5)
    assert push < di
    s += f"#define MON_PUSH 0x{push:03X}u\n"
    s += f"#define MON_DI   0x{di:03X}u\n#define MON_EI   0x178u\n#define MON_PC   0x17Au\n#define MON_FIM  0x17Bu\n"
    s += "static const uint8_t DBG_TABELA(mon_codigo)[2][0x180] = {\n"
    for img in (a, b):
        s += "{" + ",".join(f"0x{x:02X}" for x in img) + "},\n"
    (AQUI / "monitor.h").write_text(re.sub(r"((?:0x..,){20})", r"\1\n ", s) + "};\n")
    print(f"monitor: {fim} bytes, DI em 0x{di:X}")


main()
