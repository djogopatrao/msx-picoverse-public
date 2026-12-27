// Diário das gravações (pico/gravacoes.h) com uma flash simulada. gcc -Wall -fsanitize=address,undefined -o /tmp/g tests/gravacoes.c && /tmp/g
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MB (1024u * 1024u)
#define PICO_FLASH_SIZE_BYTES (16u * MB)
#define ROM_NAME_MAX 50
#define PICO_OK 0
#define __not_in_flash_func(f) f
#define __no_inline_not_in_flash_func(f) f
static uint8_t chip[16 * MB], psram[8 * MB], jogo[4 * MB], rom[64];
#define XIP_BASE ((uintptr_t)chip)
static uint32_t active_rom_size = sizeof jogo, agora, falhar;
static const uint8_t *rom_base = jogo;
static uint32_t time_us_32(void) { return agora; }
static void flash_range_erase(uint32_t o, size_t n) { memset(chip + o, 0xFF, n); }
static void flash_range_program(uint32_t o, const uint8_t *d, size_t n) { for (size_t i = 0; i < n; i++) chip[o + i] &= d[i]; }
static int flash_safe_execute(void (*f)(void *), void *p, uint32_t ms) { (void)ms; if (falhar) return -1; f(p); return PICO_OK; }
#include "../pico/gravacoes.h"
static inline void yama_flash_page_set_dirty(uint32_t p) { flash_dirty_pages[p / 8u] |= (uint8_t)(1u << (p & 7u)); }
static void yama_flash_mark_dirty_range(uint32_t a, uint32_t n) { for (uint32_t p = a / 256u; p < (a + n) / 256u; p++) yama_flash_page_set_dirty(p); }

static void ligar(const char *nome, int build, bool por_nome)
{
    memset(rom, 0, sizeof rom); strcpy((char *)rom, nome);
    for (uint32_t i = 0; i < sizeof jogo; i += 4096) jogo[i] = (uint8_t)build;
    memset(psram, 0xAA, sizeof psram); memset(flash_dirty_pages, 0, sizeof flash_dirty_pages);
    flash_image = psram; save_by_name = por_nome; flash_rom_signature = yama_rom_signature();
    yama_save_restore();
}
static uint8_t le(uint32_t a) { return flash_dirty_pages[a / 2048u] >> (a / 256u & 7u) & 1u ? psram[a] : a < active_rom_size ? jogo[a] : 0xFF; }
static void grava(uint32_t a, uint8_t v)
{
    uint32_t p = a & ~255u;
    if (!(flash_dirty_pages[p / 2048u] >> (p / 256u & 7u) & 1u))
        for (uint32_t i = 0; i < 256; i++) psram[p + i] = p + i < active_rom_size ? jogo[p + i] : 0xFF;
    yama_flash_page_set_dirty(p / 256u); psram[a] &= v; yama_save_page_changed(p);
}
static void espera(void) { agora += YAMA_SAVE_WAIT_IDLE_US; yama_save_service(false); }
static int erros;
#define CONFERE(c, t) do { bool ok = (c); printf("%s %s\n", ok ? "ok    " : "FALHOU", t); erros += !ok; } while (0)

int main(void)
{
    const uint32_t S = 0x7F0000u, C = 0x100000u;        // área livre; dentro da ROM
    memset(chip, 0xFF, sizeof chip);
    ligar("jogo", 1, true); grava(S, 0x12); grava(S + 1, 0x34); grava(C, 0x00); espera();
    ligar("jogo", 1, true); CONFERE(le(S) == 0x12 && le(S + 1) == 0x34, "volta ao religar");
    ligar("jogo", 2, true); CONFERE(le(S) == 0x12 && le(S + 1) == 0x34, "volta num build novo");
    CONFERE(le(C) == 2, "não cobre o código do build novo");
    ligar("outro", 3, true); CONFERE(le(S) == 0xFF, "outro jogo não vê a gravação"); grava(S, 0x56); espera();
    ligar("jogo", 4, true); CONFERE(le(S) == 0x12, "o primeiro jogo continua com a dele");
    ligar("outro", 5, true); CONFERE(le(S) == 0x56, "e o segundo também");
    ligar("jogo", 6, true);
    for (int i = 0; i < 9000; i++) grava(0x600000u + (i % 600) * 256u, (uint8_t)~(1u << i % 8)), espera();
    ligar("jogo", 7, true); CONFERE(le(S) == 0x12 && le(0x600000u) != 0xFF, "9000 gravações: o diário troca de metade e nada se perde");
    grava(S + 2, 0x77); espera(); yama_save_append(YAMA_SAVE_TYPE_ERASE, S);
    memset(psram + S, 0xFF, 0x10000); grava(S + 3, 0x11); espera();
    ligar("jogo", 8, true); CONFERE(le(S) == 0xFF && le(S + 3) == 0x11, "setor apagado e regravado");
    uint32_t p = save_record_cursor; grava(S + 4, 0x22); espera();
    chip[YAMA_SAVE_STORAGE_OFFSET + save_half * YAMA_SAVE_HALF_SIZE + p * 512u + 300u] ^= 1u;
    ligar("jogo", 9, true); CONFERE(le(S + 3) == 0x11 && le(S + 4) == 0xFF, "registro estragado é ignorado, o resto fica");
    memset(chip, 0xFF, sizeof chip);
    ligar("jogo", 1, false); grava(C, 0x00); espera();
    ligar("jogo", 1, false); CONFERE(le(C) == 0, "por conteúdo: grava dentro da ROM");
    ligar("jogo", 2, false); CONFERE(le(C) == 2, "por conteúdo: build novo começa limpo");
    puts(erros ? "FALHOU" : "certo");
    return erros != 0;
}
