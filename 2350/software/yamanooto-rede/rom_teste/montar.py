#!/usr/bin/env python3
"""Compila as ROMs de teste e monta os UF2 com o firmware de rede.

Uso: python3 montar.py --sdcc PASTA [--pc IP]
Gera em rom_teste/out/ teste_portas, teste_rede, teste_gravar, teste_religar, teste_blocos e teste_irc, em .rom e .uf2. --pc é o IP do
computador que roda eco_pc.py; sem ele, a ROM só procura na rede local.
"""
import argparse
import ipaddress
import struct
import subprocess
from pathlib import Path

AQUI = Path(__file__).resolve().parent
RAIZ = AQUI.parent
FIRMWARE = RAIZ / "pico/dist/yamanooto.bin"
FMPAC = RAIZ.parent / "yamanooto/fmpac/FMPCCMFC.BIN"
PORTA = 23644


def compilar(nome: str, sdcc: Path, out: Path, pc: str) -> tuple[bytes, int]:
    def rodar(*cmd: object) -> None:
        r = subprocess.run([str(c) for c in cmd], cwd=out, capture_output=True, text=True)
        # O SDCC do MSXgl não traz a biblioteca z80, que não usamos.
        msg = "\n".join(x for x in (r.stdout + r.stderr).splitlines() if x.strip() and "library 'z80'" not in x)
        if msg:
            print(msg)
        if r.returncode or "Undefined" in msg:
            raise SystemExit(f"falha ao compilar {nome}")

    rodar(sdcc / "sdasz80", "-o", "inicio.rel", AQUI / "inicio.s")
    rodar(sdcc / "sdcc", "-mz80", "--opt-code-speed", "-c", AQUI / f"{nome}.c", "-o", f"{nome}.rel")
    rodar(sdcc / "sdcc", "-mz80", "--no-std-crt0", "--code-loc", "0x4010", "--data-loc", "0xE000",
          "inicio.rel", f"{nome}.rel", "-o", f"{nome}.ihx")
    rom = bytearray(b"\xFF" * 0x8000)           # 32 KB a partir de 0x4000
    fim = 0
    for linha in (out / f"{nome}.ihx").read_text().split():
        r = bytes.fromhex(linha[1:])
        if r[3] == 0:
            a = (r[1] << 8 | r[2]) - 0x4000
            assert 0 <= a and a + r[0] <= 0x3F00, "código fora da área prevista"
            rom[a:a + r[0]] = r[4:4 + r[0]]
            fim = max(fim, a + r[0])
    # Preenche o resto com um padrão, para a soma da ROM valer alguma coisa.
    for a in range(fim, 0x3F00):
        rom[a] = (a * 73 ^ a >> 5) & 0xFF
    rom[0x3F00:0x3F02] = (sum(rom[:0x3F00]) & 0xFFFF).to_bytes(2, "little")
    rom[0x3F02:0x3F0A] = ipaddress.IPv4Address(pc).packed + PORTA.to_bytes(2, "little") * 2
    (out / f"{nome}.rom").write_bytes(rom)
    return bytes(rom), fim


def uf2(fw: bytes, rom: bytes, nome: str, por_nome: bool) -> bytes:
    """Monta como a ferramenta yamanooto.exe: firmware, registro, ROM e BIOS do FM-PAC."""
    # Tipo 1; com o bit 0x40, as gravações ficam ligadas ao nome (YAMA_SAVE_BY_NAME_FLAG).
    registro = nome.encode().ljust(50, b"\0") + bytes([0x41 if por_nome else 1]) + struct.pack("<II", len(rom), 0)
    dados = fw + registro + rom + FMPAC.read_bytes()
    n = (len(dados) + 255) // 256
    return b"".join(
        struct.pack("<8I", 0x0A324655, 0x9E5D5157, 0x2000, 0x10000000 + i * 256, 256, i, n, 0xE48BFF59)
        + dados[i * 256:i * 256 + 256].ljust(476, b"\0") + struct.pack("<I", 0x0AB16F30)
        for i in range(n))


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--pc", default="255.255.255.255")
    p.add_argument("--sdcc", type=Path, required=True, help="pasta com sdcc e sdasz80")
    a = p.parse_args()
    out = AQUI / "out"
    out.mkdir(exist_ok=True)
    fw = FIRMWARE.read_bytes()
    for nome in ("teste_portas", "teste_rede", "teste_gravar", "teste_religar", "teste_blocos", "teste_irc"):
        rom, fim = compilar(nome, a.sdcc, out, a.pc)
        if nome == "teste_religar":
            # Mesmo nome e conteúdo diferente, com as gravações ligadas ao nome.
            for versao in "AB":
                r = rom[:0x3F0A] + versao.encode() + rom[0x3F0B:]
                (out / f"{nome}_{versao}.uf2").write_bytes(uf2(fw, r, nome, True))
            (out / f"{nome}.uf2").unlink(missing_ok=True)
        else:
            (out / f"{nome}.uf2").write_bytes(uf2(fw, rom, nome, False))
        print(f"{nome}: {fim} bytes de código; firmware: {len(fw)} bytes")


if __name__ == "__main__":
    main()
