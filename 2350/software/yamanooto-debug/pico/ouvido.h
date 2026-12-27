// Registro dos sons de 1 bit (volume do canal A mudado com o tom desligado): o que chegou do MSX e o que o cartucho
// tocou. Só o núcleo 1 usa. O pedido S do depurador lê.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#define OUVIDO_N 64u
#define OUVIDO_FIM_US 60000u         // silêncio que separa dois sons
enum { OUV_INI_MS, OUV_DUR_US, OUV_INVERSOES, OUV_ESTADO, OUV_R0_3, OUV_R4_7, OUV_R8_11, OUV_MEDIA, OUV_NIVEL, OUV_FM, OUV_MIN, OUV_MAX,
       OUV_INTERVALO_US, OUV_PALAVRAS };
typedef struct {
    uint32_t ev[OUVIDO_N][OUV_PALAVRAS], total;
    uint8_t r[16], reg;
    bool tocando;
    uint32_t t0, tn, inv, n, nn;
    float soma, quad, fm, soma_n, quad_n, fm_n;
    int32_t min, max;
} ouvido_t;

static inline void ouvido_escrita(ouvido_t *o, uint32_t t, uint8_t porta, uint8_t v, uint32_t motor)
{
    if (!(porta & 1u)) { o->reg = v & 15u; return; }
    bool inv = o->reg == 8u && v != o->r[8] && (o->r[7] & 9u) == 9u;
    uint32_t *e = o->ev[o->total % OUVIDO_N];
    if (inv && !o->tocando)
    {
        o->tocando = true; o->t0 = t; o->inv = o->n = 0u;
        o->soma = o->quad = o->fm = 0.0f; o->min = 32767; o->max = -32768;
        for (uint32_t i = 0; i < 3u; ++i)
            e[OUV_R0_3 + i] = o->r[i * 4u] | (uint32_t)o->r[i * 4u + 1u] << 8 | (uint32_t)o->r[i * 4u + 2u] << 16 | (uint32_t)o->r[i * 4u + 3u] << 24;
        e[OUV_ESTADO] = motor << 8;
        e[OUV_INTERVALO_US] = 0u;
    }
    if (inv)
    {
        ++o->inv; o->tn = t;
        if ((v & 31u) > (e[OUV_ESTADO] & 255u)) e[OUV_ESTADO] = (e[OUV_ESTADO] & ~255u) | (v & 31u);
        o->nn = o->n; o->soma_n = o->soma; o->quad_n = o->quad; o->fm_n = o->fm;
    }
    o->r[o->reg] = v;
}
// Cada amostra que sai do cartucho; fm: a parte que não é do PSG
static inline void ouvido_amostra(ouvido_t *o, int32_t s, int32_t fm)
{
    if (!o->tocando) return;
    o->soma += (float)s; o->quad += (float)s * (float)s; o->fm += (float)fm * (float)fm; ++o->n;
    if (s < o->min) o->min = s;
    if (s > o->max) o->max = s;
}
// No começo de cada bloco: intervalo desde o anterior, e fecha o som que acabou
static inline void ouvido_bloco(ouvido_t *o, uint32_t t, uint32_t intervalo)
{
    if (!o->tocando) return;
    uint32_t *e = o->ev[o->total % OUVIDO_N];
    if (intervalo > e[OUV_INTERVALO_US]) e[OUV_INTERVALO_US] = intervalo;
    if ((int32_t)(t - o->tn) < (int32_t)OUVIDO_FIM_US) return;
    float n = o->nn ? (float)o->nn : 1.0f, m = o->soma_n / n, q = o->quad_n / n - m * m;
    e[OUV_INI_MS] = o->t0 / 1000u; e[OUV_DUR_US] = o->tn - o->t0; e[OUV_INVERSOES] = o->inv;
    e[OUV_MEDIA] = (uint32_t)(int32_t)m; e[OUV_NIVEL] = (uint32_t)sqrtf(q > 0.0f ? q : 0.0f); e[OUV_FM] = (uint32_t)sqrtf(o->fm_n / n);
    e[OUV_MIN] = (uint32_t)o->min; e[OUV_MAX] = (uint32_t)o->max;
    o->tocando = false; ++o->total;
}
