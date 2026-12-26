// ROM de teste: gravação na flash em blocos de qualquer tamanho e posição. Não usa WiFi.
//
// O chip aceita de 1 a 32 bytes por bloco (comando 0x25), em qualquer lugar de um trecho
// alinhado em 32. Até o yamanooto-rede 1.0 e a v1.20 oficial, um bloco que não começasse no
// início do trecho ia para o lugar errado.
//   Etapas 1 a 5: as 528 combinações de posição e tamanho, uma por trecho;
//   Etapa 6: cada trecho em dois pedaços, o segundo antes do primeiro.
// A última etapa fica gravada e é conferida quando o MSX é ligado de novo.
#include "comum.h"

#define BANCO_2   (*(volatile uint8_t *)0x9000)
#define SETOR     ((volatile uint8_t *)0x8000)
#define TRECHOS   128                   // 4 KB: acima ficam os registros de banco

static uint8_t bloco[32], bl_falha, bl_apagar, bl_tam;
static uint8_t *bl_destino;
static uint8_t bl_ram[112];
static uint8_t pos, tam;                // combinação da vez
static uint16_t erros;
static uint8_t erro_pos, erro_tam;

// Copiada para a RAM; só saltos relativos. Apaga o setor, ou grava bl_tam bytes de bloco.
static void rotina(void) __naked
{
    __asm
        ld   a, #0x10
        ld   (0x7FFF), a
        ld   a, #0xAA
        ld   (0x4AAA), a
        ld   a, #0x55
        ld   (0x4555), a
        ld   de, (_bl_destino)
        ld   a, (_bl_apagar)
        or   a, a
        jr   nz, 00001$
        ld   a, #0x25
        ld   (de), a
        ld   a, (_bl_tam)
        ld   c, a
        ld   b, #0
        dec  a
        ld   (de), a
        ld   hl, #_bloco
        ldir
        dec  hl
        dec  de
        ld   b, (hl)
        ld   c, #0x29
        jr   00002$
    00001$:
        ld   a, #0x80
        ld   (0x4AAA), a
        ld   a, #0xAA
        ld   (0x4AAA), a
        ld   a, #0x55
        ld   (0x4555), a
        ld   bc, #0xFF30
    00002$:
        ld   a, c
        ld   (de), a
        ld   c, #8
        ld   hl, #0
    00003$:
        ld   a, (de)
        cp   a, b
        jr   z, 00004$
        dec  hl
        ld   a, h
        or   a, l
        jr   nz, 00003$
        dec  c
        jr   nz, 00003$
        ld   a, #1
        ld   (_bl_falha), a
    00004$:
        ld   a, #0xAA
        ld   (0x4AAA), a
        ld   a, #0x55
        ld   (0x4555), a
        ld   a, #0xF0
        ld   (0x4AAA), a
        xor  a, a
        ld   (0x7FFF), a
        ret
    __endasm;
}

static void executar(void) { ((void (*)(void))(uint16_t)bl_ram)(); }

static void apagar(void)
{
    bl_apagar = 1;
    bl_destino = (uint8_t *)0x8000;
    executar();
    bl_apagar = 0;
}

// Só valores abaixo de 0x80: um byte que não foi gravado (0xFF) sempre aparece.
static uint8_t valor(uint8_t trecho, uint8_t i) { return (uint8_t)(trecho * 7 + i * 5 + 3) & 0x7F; }

// Grava "n" bytes do trecho, a partir da posição "p".
static void gravar(uint8_t trecho, uint8_t p, uint8_t n)
{
    uint8_t i;
    for (i = 0; i < n; ++i) bloco[i] = valor(trecho, p + i);
    bl_destino = (uint8_t *)0x8000 + ((uint16_t)trecho << 5) + p;
    bl_tam = n;
    bl_falha = 0;
    executar();
    if (bl_falha) { ++erros; erro_pos = p; erro_tam = n; }
}

// Confere um trecho com "n" bytes gravados a partir de "p", e o resto em 0xFF.
static void conferir(uint8_t trecho, uint8_t p, uint8_t n)
{
    volatile uint8_t *s = SETOR + ((uint16_t)trecho << 5);
    uint8_t i, ruim = 0;
    for (i = 0; i < 32; ++i)
        if (s[i] != ((i >= p && i < (uint8_t)(p + n)) ? valor(trecho, i) : 0xFF)) ruim = 1;
    if (ruim)
    {
        if (!erros) { erro_pos = p; erro_tam = n; }
        ++erros;
    }
}

static void seguinte(void)
{
    if (++tam > (uint8_t)(32 - pos)) { tam = 1; ++pos; }
}

void principal(void)
{
    uint8_t etapa, t, i, feitas, p0, t0;
    uint16_t total = 0, faltam;

    bios_texto40();
    texto(2, 1, "YAMANOOTO: BLOCOS DE 1 A 32 BYTES");
    if (identificar() != 2)
    {
        texto(2, 3, "Firmware de rede: NAO ENCONTRADO");
        return;
    }
    P_ESTADO = 11;
    texto(2, 2, "Firmware");
    t = P_DADO;
    i = P_DADO;
    numero(11, 2, t);
    texto(16, 2, ".");
    numero(17, 2, i);
    P_ESTADO = 10;                      // ver flash_diag em rede.h
    t = P_DADO;
    for (i = 1; i < 8; ++i) P_DADO;
    feitas = P_DADO;                    // gravações desde que o Pico ligou
    for (i = 9; i < 16; ++i) P_DADO;
    if (!t)
    {
        texto(2, 4, "PSRAM: FALHOU. Saves nao funcionam.");
        return;
    }
    for (i = 0; i < sizeof(bl_ram); ++i) bl_ram[i] = ((const uint8_t *)rotina)[i];

    BANCO_2 = 4;
    erros = 0;
    faltam = 0;
    for (total = 0; total < 0x1000; ++total) if (SETOR[total] != 0xFF) ++faltam;
    for (t = 0; t < TRECHOS; ++t) conferir(t, 0, 32);
    texto(2, 4, "Da vez anterior:");
    if (!faltam) texto(19, 4, "nada gravado");
    else if (erros) texto(19, 4, "ERRO");
    else texto(19, 4, feitas ? "certo (so reset)" : "VOLTOU CERTO");

    pos = 0;
    tam = 1;
    total = 0;
    erros = 0;
    for (etapa = 1; etapa <= 6; ++etapa)
    {
        texto(2, 6, "Etapa");
        numero(8, 6, etapa);
        texto(14, 6, "de 6");
        apagar();
        p0 = pos;
        t0 = tam;
        for (t = 0; t < TRECHOS; ++t)
        {
            if (etapa == 6)
            {
                i = (t & 31) ? (t & 31) : 16;
                gravar(t, i, 32 - i);
                if (!bl_falha) gravar(t, 0, i);
                total += 2;
            }
            else if (pos < 32)
            {
                gravar(t, pos, tam);
                ++total;
                seguinte();
            }
            if (bl_falha) goto fim;     // cada recusa leva uns 7 s
        }
        // Confere no fim da etapa: um bloco também não pode estragar os vizinhos.
        pos = p0;
        tam = t0;
        for (t = 0; t < TRECHOS; ++t)
        {
            if (etapa == 6) conferir(t, 0, 32);
            else if (pos < 32) { conferir(t, pos, tam); seguinte(); }
            else conferir(t, 0, 0);
        }
        texto(2, 8, "Blocos gravados:");
        numero(19, 8, total);
        texto(2, 9, "Trechos errados:");
        numero(19, 9, erros);
    }
fim:
    if (erros)
    {
        texto(2, 11, "ERRO. Primeiro: posicao");
        numero(26, 11, erro_pos);
        texto(2, 12, "tamanho");
        numero(26, 12, erro_tam);
        if (bl_falha) texto(2, 13, "O bloco nao foi gravado.");
        texto(2, 15, "Tire uma foto.");
        return;
    }
    texto(2, 11, "TUDO CERTO.");
    texto(2, 13, "Desligue, espere 10 segundos e ligue:");
    texto(2, 14, "deve aparecer VOLTOU CERTO no alto.");
}
