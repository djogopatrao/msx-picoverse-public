// O dbg.h de verdade, com um mapper Konami SCC simples no lugar do Yamanooto.
#include <string.h>
#include <stdint.h>
static uint8_t rom[128 * 1024], bancos[4];
static unsigned agora;
static char ent[4096], sai[4096];
static unsigned ei, en, sn, lento;
#define DBG_BANK(a) bancos[((a) >> 13) - 2]
#define DBG_PEEK(a) rom[DBG_BANK(a) * 8192u + ((a) & 8191u)]
#define DBG_GAME_READ(a) DBG_PEEK(a)
static void troca(uint16_t a, uint8_t v) { if ((a & 0x1800) == 0x1000) bancos[(a >> 13) - 2] = v & 15; }
#define DBG_GAME_WRITE(a, v) troca(a, v)
#define DBG_NOW() agora
static int pega(void) { return ei < en ? (unsigned char)ent[ei++] : -1; }
static _Bool poe(char c) { if (lento++ % 3 == 0) return 0; sai[sn++] = c; return 1; }
#define DBG_GET() pega()
#define DBG_PUT(c) poe(c)
static uint8_t flash[65536];
#define DBG_FLASH(i) (flash + (i) * 256u)
static _Bool grava(uint32_t i, const uint8_t *p) { for (int k = 0; k < 256; ++k) flash[i * 256 + k] &= p[k]; return 1; }
#define DBG_FLASH_PROGRAM(i, p) grava(i, p)
#include "../pico/dbg.h"
static dbg_t d;
void ligar(const uint8_t *r, int n, int frio) {
    memcpy(rom, r, n); memcpy(bancos, "\0\1\2\3", 4);
    if (frio) memset(flash, 0xFF, sizeof flash);
    memset(&d, 0, sizeof d); ei = en = sn = 0; dbg_init(&d); }
int le(int a) { return dbg_read(&d, a); }
void esc(int a, int v) { dbg_write(&d, a, v); }
void servico(int us) { agora += us; dbg_service(&d); if (d.flash_req) dbg_flash_task(&d); }
void envia(const char *s) {
    memmove(ent, ent + ei, en - ei); en -= ei; ei = 0;
    memcpy(ent + en, s, strlen(s)); en += strlen(s); }
int recebe(char *p) { int n = sn; memcpy(p, sai, n); sn = 0; return n; }
void tempo(int us) { agora += us; }
int estado(void) { return d.state; }
int dados(void) { return d.data_hits; }
int cortes(void) { return d.retries; }
