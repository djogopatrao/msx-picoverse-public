#!/usr/bin/env python3
"""Testa no PC o código de flash do firmware, extraído de yamanooto.c: comandos de
apagar, gravar byte e gravar bloco com todos os valores de dado, e o diário das
gravações: quantos registros gasta, volta depois de desligar, queda de energia em
qualquer ponto, diário cheio, troca de versão da ROM e dois jogos no mesmo cartucho.

Uso: python3 teste_flash.py. O teste do código da v1.20 é o teste_flash_oficial.py."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

t = (Path(__file__).resolve().parents[1] / "yamanooto.c").read_text()


def trecho(ini, fim):
    a = t.index(ini)
    return t[a:t.index(fim, a)]


partes = [
    trecho("#define YAMA_FLASH_SIZE ", "// ---"),
    trecho("static uint32_t yama_hash(", "static bool yama_flash_init(void)"),
    trecho("static inline bool __not_in_flash_func(yama_flash_page_is_dirty)", "static inline uint8_t __not_in_flash_func(yama_read_flash)"),
    trecho("static inline bool __not_in_flash_func(yama_flash_unlock_1)", "static inline bool __not_in_flash_func(yama_scc_register_access)"),
]
partes[0] = re.sub(r"#define YAMA_PSRAM_BASE.*", "", partes[0])
C = r"""
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define __not_in_flash_func(x) x
#define __no_inline_not_in_flash_func(x) x
#define PICO_FLASH_SIZE_BYTES (16u * 1024u * 1024u)
#define ROM_NAME_MAX 50
#define YAMA_SAVE_BY_NAME_FLAG 0x40u
static uint8_t placa[PICO_FLASH_SIZE_BYTES] __attribute__((aligned(4))), imagem[8u << 20], rom_dados[32768], rom[64];
#define XIP_BASE ((uintptr_t)placa)
static const uint8_t *rom_base = rom_dados;
static uint32_t active_rom_size = sizeof rom_dados;
static uint32_t agora;
static uint32_t time_us_32(void) { return agora; }
@A@
static long bateria = -1;               // bytes até faltar energia; -1 = nunca
static jmp_buf queda;
static unsigned registros, apagamentos;
static bool yama_flash_storage_execute(yama_flash_storage_op_t *op, uint32_t ms)
{
    (void)ms;
    for (size_t i = 0; i < op->length; ++i)
    {
        if (bateria == 0) longjmp(queda, 1);
        if (bateria > 0) --bateria;
        if (op->erase) placa[op->offset + i] = 0xFF;
        else placa[op->offset + i] &= op->data[i];
    }
    if (op->erase) ++apagamentos; else ++registros;
    return true;
}
@B@
static int ruins;
#define CONFERIR(c, ...) do { if (!(c) && ruins++ < 12) { printf("  linha %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static void destravar(void) { yama_flash_write(0xAAA, 0xAA); yama_flash_write(0x555, 0x55); }
static void byte(uint32_t a, uint8_t v) { destravar(); yama_flash_write(0xAAA, 0xA0); yama_flash_write(a, v); agora += 60; yama_save_service(true); }
static void apagar(uint32_t a) { destravar(); yama_flash_write(0xAAA, 0x80); destravar(); yama_flash_write(a, 0x30); }
static void parar(void) { agora += YAMA_SAVE_WAIT_READ_US; yama_save_service(true); }
static uint8_t ler(uint32_t a)
{
    return yama_flash_page_is_dirty(a / 256u) ? imagem[a] : a < active_rom_size ? rom_dados[a] : 0xFF;
}
static void ligar(void)
{
    flash_image = imagem; memset(imagem, 0xA5, sizeof imagem);      // PSRAM com lixo
    memset(flash_dirty_pages, 0, sizeof flash_dirty_pages); flash_state = YAMA_FLASH_READ;
    save_by_name = (rom[ROM_NAME_MAX] & YAMA_SAVE_BY_NAME_FLAG) != 0;
    flash_rom_signature = yama_rom_signature(); yama_save_restore();
}
static void jogo(const char *nome, uint8_t versao, bool por_nome)
{
    memset(rom, 0, sizeof rom); strcpy((char *)rom, nome); rom[ROM_NAME_MAX] = por_nome ? 0x41 : 1;
    for (uint32_t i = 0; i < sizeof rom_dados; ++i) rom_dados[i] = (uint8_t)(i * 7 + versao);
}
// Save como o do jogo: 500 bytes, um por vez, e no fim o byte que o confirma.
#define AREA 0x7E0000u
static void salvar(uint32_t n)
{
    uint32_t a = AREA + (n % 256u) * 512u;
    for (uint32_t i = 2; i < 500; ++i) byte(a + i, (uint8_t)(i * 13 + n));
    byte(a, 0);
    parar();
}
static bool inteiro(uint32_t n)
{
    uint32_t a = AREA + (n % 256u) * 512u;
    for (uint32_t i = 2; i < 500; ++i) if (ler(a + i) != (uint8_t)(i * 13 + n)) return false;
    return true;
}

static void comandos(void)
{
    jogo("A", 0, false); ligar();
    for (int salvo = 0; salvo < 256; ++salvo)
    {
        apagar(0x8000);
        for (uint32_t i = 0; i < 0x2000; i += 1021) CONFERIR(ler(0x8000 + i) == 0xFF, "apagar");
        for (uint32_t p = 0; p < 256; p += 32)
        {
            destravar(); yama_flash_write(0x8000 + p, 0x25); yama_flash_write(0x8000 + p, 31);
            for (uint32_t i = p; i < p + 32; ++i) yama_flash_write(0x8000 + i, (uint8_t)(i * 31 + salvo));
            yama_flash_write(0x8000 + p + 31, 0x29);
        }
        for (uint32_t i = 0; i < 256; ++i) CONFERIR(ler(0x8000 + i) == (uint8_t)(i * 31 + salvo), "bloco %u save %d", i, salvo);
        // Blocos menores que 32, em qualquer posição (a v1.20 os gravava no lugar errado).
        {
            uint32_t ini = (uint32_t)salvo % 32u, n = 1u + (uint32_t)salvo / 8u % (32u - ini), a = 0x8400 + (uint32_t)salvo % 64u * 32u;
            destravar(); yama_flash_write(a + ini, 0x25); yama_flash_write(a + ini, (uint8_t)(n - 1u));
            for (uint32_t i = 0; i < n; ++i) yama_flash_write(a + ini + i, (uint8_t)(i * 5 + salvo) & 0x7F);
            yama_flash_write(a + ini + n - 1u, 0x29);
            for (uint32_t i = 0; i < 32; ++i)
                CONFERIR(ler(a + i) == (i < ini || i >= ini + n ? 0xFF : ((uint8_t)((i - ini) * 5 + salvo) & 0x7F)), "bloco parcial %u+%u, byte %u", ini, n, i);
        }
        byte(0x8100 + salvo, (uint8_t)salvo);
        CONFERIR(ler(0x8100 + salvo) == salvo, "byte %d", salvo);
        destravar(); yama_flash_write(0x8000, 0xF0); yama_flash_write(0xAAA, 0xA0); yama_flash_write(0x8200, 0);
        CONFERIR(ler(0x8200) == 0xFF, "cancelar");
    }
    parar();
    static uint8_t antes[0x2000]; memcpy(antes, imagem + 0x8000, sizeof antes);
    ligar(); CONFERIR(!memcmp(antes, imagem + 0x8000, sizeof antes), "o diario nao devolveu os comandos");
}

static void contas(void)
{
    memset(placa, 0xFF, sizeof placa); jogo("toejam", 1, true); ligar();
    registros = 0; salvar(3);
    CONFERIR(registros == 3, "save gastou %u registros", registros);
    printf("  save de 499 bytes, um por vez: %u registros\n", registros);
    // Sem leituras do cartucho, grava sozinho, mais tarde.
    byte(AREA + 0x1000, 1); registros = 0;
    agora += YAMA_SAVE_WAIT_IDLE_US - 100; yama_save_service(false); CONFERIR(registros == 0, "gravou cedo");
    agora += 200; yama_save_service(false); CONFERIR(registros == 1, "nao gravou sozinho");
    // O relógio de 32 bits dá a volta.
    agora = 0xFFFFFFF0u; byte(AREA + 0x1100, 2); registros = 0; yama_save_service(true); CONFERIR(!registros, "volta do relogio");
    parar(); CONFERIR(registros == 1, "volta do relogio 2");
}

static void versoes(void)
{
    memset(placa, 0xFF, sizeof placa);
    jogo("toejam", 1, true); ligar(); salvar(1); byte(0x100, 0); parar(); ligar();
    CONFERIR(inteiro(1), "save sumiu");
    CONFERIR(ler(0x100) == rom_dados[0x100], "por nome, a area da ROM nao pode voltar");
    jogo("toejam", 2, true); ligar(); CONFERIR(inteiro(1) && ler(5) == rom_dados[5], "versao nova perdeu o save");
    // Dois jogos: cada um com a sua metade.
    jogo("outro", 9, true); ligar(); CONFERIR(!inteiro(1), "save de outro jogo"); salvar(7);
    jogo("toejam", 3, true); ligar(); CONFERIR(inteiro(1) && !inteiro(7), "o outro jogo apagou o save"); salvar(2);
    jogo("outro", 9, true); ligar(); CONFERIR(inteiro(7), "save do outro sumiu");
    // Um terceiro toma a metade mais antiga.
    jogo("tres", 1, true); ligar(); salvar(4);
    jogo("outro", 9, true); ligar(); CONFERIR(inteiro(7), "o terceiro apagou a metade mais nova");
    // Sem a marca, vale o conteúdo da ROM, como na v1.20.
    memset(placa, 0xFF, sizeof placa);
    jogo("x", 1, false); ligar(); salvar(1); ligar(); CONFERIR(inteiro(1), "por conteudo");
    jogo("x", 2, false); ligar(); CONFERIR(!inteiro(1), "por conteudo, outra ROM");
    // Diário da v1.20 ou lixo: ignora e recomeça.
    memset(placa + YAMA_SAVE_STORAGE_OFFSET, 0x5A, YAMA_SAVE_STORAGE_SIZE); ligar(); salvar(6); ligar(); CONFERIR(inteiro(6), "depois de lixo");
}

// Corta a energia depois de "n" bytes gravados ou apagados, a partir de um estado.
// "cheio": o jogo já está rodando, com o diário no fim (religar o limparia antes).
static uint8_t base[YAMA_SAVE_STORAGE_SIZE], base_imagem[sizeof imagem], base_sujas[sizeof flash_dirty_pages];
static void quedas(const char *nome, unsigned cortes, long alcance, bool na_partida, uint32_t ja)
{
    unsigned completos = 0;
    const uint32_t cursor = save_record_cursor, metade = save_half, geracao = save_generation;
    const bool cheio = cursor >= YAMA_SAVE_RECORDS - 1u;
    memcpy(base_imagem, imagem, sizeof imagem); memcpy(base_sujas, flash_dirty_pages, sizeof base_sujas);
    for (unsigned k = 0; k < cortes; ++k)
    {
        memcpy(placa + YAMA_SAVE_STORAGE_OFFSET, base, sizeof base);
        // Numa limpeza, metade dos cortes fica nos últimos 20 mil bytes, onde estão as gravações.
        long largura = alcance > 20000 ? 20000 : alcance, corte;
        if (alcance > 20000 && k % 2) corte = (long)((unsigned long long)(alcance - largura) * k / cortes);
        else corte = alcance - largura + (long)((unsigned long long)largura * k / cortes) + (long)(k * 37u % 97u);
        volatile bool completo = false;
        bateria = -1;
        if (cheio)
        {
            memcpy(imagem, base_imagem, sizeof imagem); memcpy(flash_dirty_pages, base_sujas, sizeof base_sujas);
            save_record_cursor = cursor; save_half = metade; save_generation = geracao; save_pending_page = YAMA_SAVE_NONE;
        }
        else if (!na_partida) ligar();
        bateria = corte;
        if (!setjmp(queda)) { if (na_partida) ligar(); salvar(200); completo = true; }
        bateria = -1; ligar();
        CONFERIR(inteiro(ja), "%s, corte em %ld: save antigo perdido", nome, corte);
        // O novo: ou está inteiro, ou não está confirmado.
        bool confirmado = ler(AREA + 200u * 512u) == 0;
        CONFERIR(!confirmado || inteiro(200), "%s, corte em %ld: save confirmado e estragado", nome, corte);
        CONFERIR(!completo || (confirmado && inteiro(200)), "%s: save completo sumiu", nome);
        completos += completo;
        salvar(100); ligar();
        CONFERIR(inteiro(100) && inteiro(ja), "%s, corte em %ld: nao grava mais", nome, corte);
    }
    CONFERIR(completos && completos < cortes, "%s: cortes fora da faixa (%u de %u)", nome, completos, cortes);
    printf("  %s: %u cortes de energia, %u depois do fim\n", nome, cortes, completos);
}

static void energia(int parte)
{
    memset(placa, 0xFF, sizeof placa); jogo("toejam", 1, true); ligar(); salvar(1);
    if (parte == 0)
    {
        memcpy(base, placa + YAMA_SAVE_STORAGE_OFFSET, sizeof base);
        quedas("durante um save", 400, 1700, false, 1);
        return;
    }
    // Diário quase cheio, com a outra metade suja: o save abre espaço.
    memset(placa + YAMA_SAVE_STORAGE_OFFSET + YAMA_SAVE_HALF_SIZE, 0x5A, YAMA_SAVE_HALF_SIZE);
    uint32_t limite = parte == 1 ? YAMA_SAVE_RECORDS - 1u : YAMA_SAVE_RECORDS / 4u * 3u + 5u;
    while (save_record_cursor < limite) { byte(AREA + 0x1F000u + save_record_cursor % 4096u, 0x55); parar(); }
    memcpy(base, placa + YAMA_SAVE_STORAGE_OFFSET, sizeof base);
    quedas(parte == 1 ? "diario cheio no meio do jogo" : "limpeza ao ligar", 120, YAMA_SAVE_HALF_SIZE + 16000, parte == 2, 1);
}

static void longo(void)
{
    // Muitos saves, com o setor apagado a cada volta, religando às vezes.
    memset(placa, 0xFF, sizeof placa); jogo("toejam", 1, true); ligar(); apagamentos = 0;
    for (uint32_t n = 0; n < 6000; ++n)
    {
        if (n % 128u == 0) apagar(AREA + (n % 256u) * 512u);
        salvar(n);
        if (n % 701u == 700u) { ligar(); CONFERIR(inteiro(n) && inteiro(n - n % 128u), "uso longo, save %u", n); }
    }
    ligar(); CONFERIR(inteiro(5999), "uso longo");
    CONFERIR(apagamentos >= 3, "o diario nao girou");
    printf("  6000 saves: %u limpezas do diario\n", apagamentos);
}

int main(int argc, char **argv)
{
    memset(placa, 0xFF, sizeof placa);
    int k = atoi(argv[1]);
    if (k == 0) { comandos(); contas(); versoes(); }
    else if (k == 1) longo();
    else energia(k - 2);
    return ruins != 0;
}
"""
C = C.replace("@A@", partes[0]).replace("@B@", "\n".join(partes[1:]))
with tempfile.TemporaryDirectory() as d:
    (Path(d) / "f.c").write_text(C)
    subprocess.run(["gcc", "-O2", "-g", "-w", "-fsanitize=undefined", "-fno-sanitize-recover=all", f"{d}/f.c", "-o", f"{d}/f"], check=True)
    ps = [subprocess.Popen([f"{d}/f", str(k)]) for k in range(5)]
    falhas = [k for k, p in enumerate(ps) if p.wait()]
    print(f"flash: FALHOU {falhas}" if falhas else "flash: tudo certo")
    sys.exit(bool(falhas))
