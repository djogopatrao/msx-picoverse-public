#!/usr/bin/env python3
"""Junta o firmware depurador e uma ROM num UF2. Uso: montar_uf2.py jogo.rom [-o saida.uf2] [--fmpac] [--ascii8] [--sem-psg] [--sem-usb] [--gravar-por-conteudo]"""
import argparse
import struct
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[1]
AREA = 0xBF0000              # DBG_FLASH_OFFSET de yamanooto.c


def montar(fw, rom, nome, bios, fmpac, ascii8=False, sem_psg=False, sem_usb=False, por_nome=True):
    # O mesmo formato da ferramenta oficial: firmware, registro, ROM e BIOS do FM-PAC
    reg = nome.encode("ascii", "replace")[:50].ljust(50, b"\0") + bytes([1 | 0x20 * fmpac | 0x10 * ascii8 | 0x08 * sem_psg | 0x40 * por_nome | 0x80 * sem_usb]) + struct.pack("<II", len(rom), 0)
    img = fw + reg + rom + bios
    n = (len(img) + 255) // 256
    assert n * 256 <= AREA
    # A área do depurador vai apagada: o firmware só grava nela, nunca apaga
    paginas = [(i * 256, img[i * 256:(i + 1) * 256]) for i in range(n)] + [(AREA + i * 256, b"\xFF" * 256) for i in range(256)]
    return b"".join(struct.pack("<8I", 0x0A324655, 0x9E5D5157, 0x2000, 0x10000000 + a, 256, i, len(paginas), 0xE48BFF59)
                    + d.ljust(476, b"\0") + struct.pack("<I", 0x0AB16F30) for i, (a, d) in enumerate(paginas))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("rom", type=Path)
    p.add_argument("-o", type=Path)
    p.add_argument("--fmpac", action="store_true")
    p.add_argument("--ascii8", action="store_true", help="mapper ASCII-8 em vez do Yamanooto")
    p.add_argument("--sem-psg", action="store_true", help="não copia o PSG do MSX para o som do cartucho")
    p.add_argument("--sem-usb", action="store_true", help="não inicia a USB (sem depurador)")
    p.add_argument("--gravar-por-conteudo", action="store_true",
                   help="liga as gravações ao conteúdo da ROM, não ao nome do arquivo; para jogos que gravam dentro da própria ROM")
    a = p.parse_args()
    rom = a.rom.read_bytes()
    if not 8192 <= len(rom) <= 8 << 20:
        p.error("a ROM deve ter de 8 KB a 8 MB")
    fw = (RAIZ / "pico/dist/yamanooto.bin").read_bytes()
    bios = (RAIZ.parent / "yamanooto/fmpac/FMPCCMFC.BIN").read_bytes()
    s = a.o or RAIZ / "out" / (a.rom.stem + "_depurador.uf2")
    s.parent.mkdir(exist_ok=True)
    s.write_bytes(montar(fw, rom, a.rom.stem, bios, a.fmpac, a.ascii8, a.sem_psg, a.sem_usb, not a.gravar_por_conteudo))
    print(f"{s}: ROM de {len(rom)} bytes")


if __name__ == "__main__":
    main()
