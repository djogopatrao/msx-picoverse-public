// Fila das escritas no PSG com a hora em que chegaram. O som sai em blocos, calculados de uma vez; sem a hora, as
// escritas que chegam entre dois blocos caem todas na mesma amostra e o som de 1 bit (golpes, vozes) embaralha.
// O som do PSG sai um bloco atrasado: assim toda escrita de uma amostra já chegou quando ela é calculada.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define PSG_FILA_N 1024u
typedef struct { uint32_t t; uint8_t porta, valor; } psg_escrita_t;
typedef struct {
    psg_escrita_t w[PSG_FILA_N];
    uint32_t ini, fim;
    uint32_t v, frac;          // hora da amostra atual: µs e fração de 1/65536
} psg_fila_t;

static inline bool psg_fila_cheia(const psg_fila_t *f) { return f->fim - f->ini >= PSG_FILA_N; }
static inline void psg_fila_poe(psg_fila_t *f, uint32_t t, uint8_t porta, uint8_t valor)
{
    psg_escrita_t *e = &f->w[f->fim++ % PSG_FILA_N];
    e->t = t; e->porta = porta; e->valor = valor;
}
// Escrita que já vale para a amostra atual, ou NULL
static inline const psg_escrita_t *psg_fila_tira(psg_fila_t *f)
{
    if (f->ini == f->fim || (int32_t)(f->w[f->ini % PSG_FILA_N].t - f->v) > 0) return 0;
    return &f->w[f->ini++ % PSG_FILA_N];
}
static inline void psg_fila_anda(psg_fila_t *f, uint32_t taxa)
{
    f->frac += (uint32_t)((1000000ull << 16) / taxa);
    f->v += f->frac >> 16; f->frac &= 0xFFFFu;
}
// No começo de cada bloco: segue o relógio do som, devagar, e acerta de uma vez se passou de meio bloco
static inline void psg_fila_bloco(psg_fila_t *f, uint32_t agora, uint32_t bloco_us)
{
    int32_t erro = (int32_t)(agora - bloco_us - f->v);
    f->v += (erro > (int32_t)bloco_us / 2 || erro < -(int32_t)bloco_us / 2) ? erro : erro / 32;
}
