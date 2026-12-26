#!/usr/bin/env python3
"""Testa no PC o código de flash do firmware, extraído de yamanooto.c: comandos de
apagar, gravar byte e gravar bloco, com todos os valores de dado, e a volta dos dados
a partir do diário. Só para o código da v1.20
e derivados dela com o mesmo diário. Uso: python3 teste_flash_oficial.py yamanooto.c"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

FONTE = Path(sys.argv[1])
t = FONTE.read_text()


def trecho(ini, fim):
    a = t.index(ini)
    return t[a:t.index(fim, a)]


partes = [
    trecho("#define YAMA_FLASH_SIZE ", "// ---"),
    trecho("static uint32_t yama_rom_signature(void)", "static bool yama_flash_init(void)"),
    trecho("static inline bool __not_in_flash_func(yama_flash_page_is_dirty)", "static inline uint8_t __not_in_flash_func(yama_read_flash)"),
    trecho("static inline bool __not_in_flash_func(yama_flash_unlock_1)", "static inline bool __not_in_flash_func(yama_scc_register_access)"),
]
partes[0] = re.sub(r"#define YAMA_PSRAM_BASE.*", "", partes[0])
C = """
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define __not_in_flash_func(x) x
#define __no_inline_not_in_flash_func(x) x
#define PICO_FLASH_SIZE_BYTES (16u * 1024u * 1024u)
static uint8_t placa[PICO_FLASH_SIZE_BYTES], imagem[8u << 20], rom_dados[32768];
#define XIP_BASE ((uintptr_t)placa)
static const uint8_t *rom_base = rom_dados;
static uint32_t active_rom_size = sizeof rom_dados;
%s
static bool yama_flash_storage_execute(yama_flash_storage_op_t *op, uint32_t ms)
{
    (void)ms;
    if (op->erase) memset(placa + op->offset, 0xFF, op->length);
    else for (size_t i = 0; i < op->length; ++i) placa[op->offset + i] &= op->data[i];
    return true;
}
%s
static void destravar(void) { yama_flash_write(0xAAA, 0xAA); yama_flash_write(0x555, 0x55); }
static int ruins;
static void conferir(const char *o, uint32_t a, uint8_t quer)
{
    if (imagem[a] != quer && ruins++ < 5) printf("  %%s: em %%05X, gravado %%02X, lido %%02X\\n", o, a, quer, imagem[a]);
}
int main(void)
{
    flash_image = imagem;
    memset(placa, 0xFF, sizeof placa);
    memset(imagem, 0xFF, sizeof imagem);
    for (int salvo = 0; salvo < 256; ++salvo)
    {
        destravar(); yama_flash_write(0xAAA, 0x80); destravar(); yama_flash_write(0x8000, 0x30);
        for (uint32_t i = 0; i < 0x2000; i += 1021) conferir("apagar", 0x8000 + i, 0xFF);
        for (uint32_t p = 0; p < 256; p += 32)
        {
            destravar(); yama_flash_write(0x8000 + p, 0x25); yama_flash_write(0x8000 + p, 31);
            for (uint32_t i = p; i < p + 32; ++i) yama_flash_write(0x8000 + i, (uint8_t)(i * 31 + salvo));
            yama_flash_write(0x8000 + p + 31, 0x29);
        }
        for (uint32_t i = 0; i < 256; ++i) conferir("bloco", 0x8000 + i, (uint8_t)(i * 31 + salvo));
        destravar(); yama_flash_write(0xAAA, 0xA0); yama_flash_write(0x8100 + salvo, (uint8_t)salvo);
        conferir("byte", 0x8100 + salvo, (uint8_t)salvo);
        yama_flash_write(0x8000, 0xF0);
        // F0 no meio de uma sequência de comando continua cancelando.
        destravar(); yama_flash_write(0x8000, 0xF0); yama_flash_write(0xAAA, 0xA0); yama_flash_write(0x8200, 0);
        conferir("cancelar", 0x8200, 0xFF);
    }
    // Religar: o diário tem de devolver o mesmo conteúdo.
    static uint8_t antes[0x2000]; memcpy(antes, imagem + 0x8000, sizeof antes);
    memset(imagem, 0xFF, sizeof imagem); flash_rom_signature = 0; yama_save_restore();
    if (memcmp(antes, imagem + 0x8000, sizeof antes)) { puts("  diario: conteudo diferente"); ++ruins; }
    printf(ruins ? "flash: FALHOU em %%d pontos\\n" : "flash: tudo certo\\n", ruins);
    return ruins != 0;
}
""" % (partes[0], "\n".join(partes[1:]))
with tempfile.TemporaryDirectory() as d:
    (Path(d) / "f.c").write_text(C)
    subprocess.run(["gcc", "-O1", "-g", "-w", "-fsanitize=address,undefined", f"{d}/f.c", "-o", f"{d}/f"], check=True)
    sys.exit(subprocess.run([f"{d}/f"], timeout=50).returncode)
