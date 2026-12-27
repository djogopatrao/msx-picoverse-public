#!/usr/bin/env python3
"""Roda a ROM teste_blocos num Z80 emulado, com a flash atendida pelo código real de
yamanooto.c, e a religa. Uso: python3 simular_blocos.py [outro yamanooto.c]
Precisa do pacote Python "z80" e das ROMs de montar.py."""
import ctypes
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import simular_rom as sim

FONTE = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "yamanooto.c"
t = FONTE.read_text()


def trecho(ini, fim):
    a = t.index(ini)
    return t[a:t.index(fim, a)]


C = r"""
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#define __not_in_flash_func(x) x
#define __no_inline_not_in_flash_func(x) x
#define PICO_FLASH_SIZE_BYTES (16u * 1024u * 1024u)
#define ROM_NAME_MAX 50
#define YAMA_SAVE_BY_NAME_FLAG 0x40u
static uint8_t placa[PICO_FLASH_SIZE_BYTES] __attribute__((aligned(4))), imagem[8u << 20], rom_dados[32768], rom[64] = "teste_blocos";
#define XIP_BASE ((uintptr_t)placa)
static const uint8_t *rom_base = rom_dados;
static uint32_t active_rom_size = sizeof rom_dados, agora;
static uint32_t time_us_32(void) { return agora; }
""" + re.sub(r"#define YAMA_PSRAM_BASE.*", "", trecho("#define YAMA_FLASH_SIZE ", "// ---")) + r"""
static bool yama_flash_storage_execute(yama_flash_storage_op_t *op, uint32_t ms)
{
    for (size_t i = 0; i < op->length; ++i)
        placa[op->offset + i] = op->erase ? 0xFF : placa[op->offset + i] & op->data[i];
    return true;
}
""" + trecho("static uint32_t yama_hash(", "static bool yama_flash_init(void)") + \
    trecho("static inline bool __not_in_flash_func(yama_flash_page_is_dirty)",
           "static inline bool __not_in_flash_func(yama_scc_register_access)") + r"""
static uint8_t enar, banco[4];
void novo(const uint8_t *r) { memset(placa, 0xFF, sizeof placa); memcpy(rom_dados, r, sizeof rom_dados); }
void ligar(void)
{
    flash_image = imagem; memset(imagem, 0xA5, sizeof imagem); flash_state = YAMA_FLASH_READ;
    memset(flash_dirty_pages, 0, sizeof flash_dirty_pages);
    flash_rom_signature = yama_rom_signature(); yama_save_restore();
    enar = 0; for (int i = 0; i < 4; ++i) banco[i] = i;
}
static uint32_t lugar(int a) { return (uint32_t)banco[(a >> 13) - 2] << 13 | (a & 0x1FFF); }
int ler(int a) { agora += 5; yama_save_service(true); return yama_read_flash(lugar(a)); }
void escrever(int a, int v)
{
    agora += 5;
    if (a == 0x7FFF) enar = v;
    else if (enar & 0x10) yama_flash_write(lugar(a), v);
    else if ((a & 0x1800) == 0x1000) banco[(a >> 13) - 2] = v;
}
"""


def main():
    with tempfile.TemporaryDirectory() as tmp:
        c = Path(tmp) / "f.c"
        c.write_text(C)
        subprocess.run(["gcc", "-shared", "-fPIC", "-O2", "-w", str(c), "-o", f"{tmp}/f.so"], check=True)
        f, lib = ctypes.CDLL(f"{tmp}/f.so"), sim.carregar(tmp)
        f.novo((sim.RAIZ / "rom_teste/out/teste_blocos.rom").read_bytes())
        for esperado in ("nada gravado", "VOLTOU CERTO"):
            f.ligar()
            s = sim.MSX(lib, "teste_blocos", 0)
            lib.diag(0, 1)
            s.m.set_read_callback(lambda a: f.ler(a))
            s.m.set_write_callback(lambda a, v: f.escrever(a, v))
            s.m.mark_addrs(0x4000, 0x8000, s.m.WRITE_MARK)
            s.m.mark_addrs(0x8000, 0x4000, s.m.READ_MARK)   # os dados; o código fica na página 1
            s.rodar(6000, lambda s: s.quadros % 20 == 0 and ("TUDO CERTO" in s.texto() or "Primeiro" in s.texto()))
            tela = s.texto()
            print(tela, "\n")
            if "TUDO CERTO" not in tela or esperado not in tela or "00784" not in tela:
                print("blocos: FALHOU")
                return 1
            for _ in range(6000):       # o diário grava o que faltava 20 ms depois
                f.ler(0x8000)
    print("blocos: tudo certo")
    return 0


if __name__ == "__main__":
    sys.exit(main())
