// ROM de teste: o save na flash sobrevive a desligar o MSX? Não usa WiFi nem o PC.
//
// Ao ligar, confere os dois saves deixados pela vez anterior e só depois grava:
//   A (banco 4): regravado a cada partida, com um número que sobe de 1 em 1;
//   B (banco 5): gravado só na primeira partida, e conferido em todas.
// Se achar erro, não grava mais nada, para não apagar a prova.
//
// Há duas versões da ROM, A e B, com o mesmo nome: gravar a B por cima da A não pode
// apagar os saves.
//
// Um reset do MSX não reinicia o Pico, e a cópia na PSRAM continuaria lá. A ROM
// percebe isso (o firmware já fez gravações desde que ligou) e não conta a partida.
#include "comum.h"

#define BANCO_2   (*(volatile uint8_t *)0x9000)
#define SETOR     ((volatile uint8_t *)0x8000)
#define SAVE_B    0x55
#define VAZIO     0xFFFF

// Em inicio.s
extern volatile uint8_t *fl_destino;
extern const uint8_t *fl_origem;
extern uint8_t fl_apagar, fl_falha;
void flash_copiar(void);
void flash_executar(void);

static uint8_t bloco[32], diag[16];

// Erros no save do banco dado; VAZIO se o setor está em branco.
static uint16_t conferir(uint8_t banco)
{
    uint16_t i, ruins = 0, cheios = 0;
    uint8_t n;
    BANCO_2 = banco;
    n = SETOR[0];
    for (i = 0; i < 0x1000; ++i)        // acima disso ficam os registros de banco
    {
        uint8_t v = SETOR[i];
        if (v != 0xFF) ++cheios;
        if (v != (i < 256 ? (uint8_t)((uint8_t)i * 31 + n) : 0xFF)) ++ruins;
    }
    return cheios ? ruins : VAZIO;
}

static uint8_t gravar(uint8_t banco, uint8_t n)
{
    uint8_t parte, i, k = 0;
    BANCO_2 = banco;
    fl_falha = 0;
    fl_apagar = 1;
    fl_destino = SETOR;
    flash_executar();
    fl_apagar = 0;
    fl_origem = bloco;
    for (parte = 0; parte < 8 && !fl_falha; ++parte)
    {
        fl_destino = SETOR + k;
        for (i = 0; i < 32; ++i, ++k) bloco[i] = (uint8_t)(k * 31 + n);
        flash_executar();
    }
    return !fl_falha && !conferir(banco) && SETOR[0] == n;
}

static void mostrar_erros(uint8_t y, const char *nome, uint16_t e)
{
    texto(2, y, nome);
    if (e == VAZIO) texto(10, y, "SUMIU (em branco)");
    else { numero(10, y, e); texto(16, y, "bytes errados"); }
}

void principal(void)
{
    uint16_t a, b;
    uint8_t i, n, feitas;

    bios_texto40();
    texto(2, 1, "YAMANOOTO: O SAVE FICA AO DESLIGAR?");
    texto(2, 2, "ROM versao ");
    bios_chput(*(const char *)0x7F0A);  // A ou B, posto por montar.py
    if (identificar() != 2)
    {
        texto(2, 4, "Firmware de rede: NAO ENCONTRADO");
        return;
    }
    P_ESTADO = 10;                      // ver flash_diag em rede.h
    for (i = 0; i < 16; ++i) diag[i] = P_DADO;
    if (!diag[0])
    {
        texto(2, 4, "PSRAM: FALHOU. Saves nao funcionam.");
        return;
    }
    texto(2, 3, "PSRAM: OK");
    texto(2, 4, "Registros achados ao ligar:");
    numero(30, 4, diag[14] | (uint16_t)diag[15] << 8);
    texto(2, 5, "Limpeza ao ligar (ms):");
    numero(30, 5, diag[12] | (uint16_t)diag[13] << 8);

    feitas = diag[8];                   // gravações desde que o Pico ligou
    if (feitas || diag[9])
    {
        texto(2, 8, "O CARTUCHO NAO FOI DESLIGADO.");
        texto(2, 9, "Reset nao vale para este teste.");
        texto(2, 11, "Desligue o MSX (e tire o cabo USB),");
        texto(2, 12, "espere 10 segundos e ligue de novo.");
        return;
    }

    flash_copiar();
    a = conferir(4);
    n = SETOR[0];
    b = conferir(5);
    if (!b && SETOR[0] != SAVE_B) b = 256;
    if (a == VAZIO && b == VAZIO)
    {
        texto(2, 8, "PRIMEIRA VEZ: nenhum save ainda.");
        n = 0;
        if (!gravar(5, SAVE_B)) goto falhou;
    }
    else if (a || b)
    {
        texto(2, 8, "ERRO: O SAVE NAO VOLTOU INTEIRO");
        mostrar_erros(10, "Save A:", a);
        mostrar_erros(11, "Save B:", b);
        texto(2, 13, "Nada foi regravado. Tire uma foto.");
        return;
    }
    else
    {
        texto(2, 8, "SAVE RECUPERADO, SEM ERROS. Numero:");
        numero(2, 9, n);
    }
    ++n;
    if (!gravar(4, n)) goto falhou;
    texto(2, 12, "Gravado agora o save numero:");
    numero(2, 13, n);
    texto(2, 16, "PODE DESLIGAR.");
    texto(2, 17, "Espere 10 segundos e ligue de novo.");
    return;
falhou:
    texto(2, 12, "ERRO AO GRAVAR. Tire uma foto.");
}
