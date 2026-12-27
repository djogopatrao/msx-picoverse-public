// ROM de teste do IRC: entra no Libera com SSL, num canal sorteado, e manda
// mensagens para si mesma, sem som, com SCC e com FM, medindo a volta e o áudio.
// Se a internet cair, mostra a volta à sala. Só precisa do WiFi já configurado.

#include "comum.h"

#define CMD_IRC        12
#define CMD_IRC_ESTADO 13
#define PRONTO         3
#define MENSAGENS      10

static uint8_t st[21];                  // resposta de IRC_ESTADO
static uint8_t pacote[256];
static char nick[8];                    // a ROM não inicializa variáveis: ver principal()
static uint16_t medida[6];
static uint16_t agora_lo, agora_hi, quedas, voltas, falhas;
static uint8_t mostrado, esteve_pronto;
static char marca[13];

static void relogio(void)
{
    P_ESTADO = CMD_RELOGIO;
    agora_lo = P_DADO;
    agora_lo |= (uint16_t)P_DADO << 8;
    agora_hi = P_DADO;
    agora_hi |= (uint16_t)P_DADO << 8;
}

static void medidas(void)
{
    uint8_t i;
    P_ESTADO = CMD_MEDIDAS;
    for (i = 0; i < 5; ++i) st[0] = P_DADO;
    for (i = 0; i < 6; ++i)
    {
        medida[i] = P_DADO;
        medida[i] |= (uint16_t)P_DADO << 8;
    }
}

// Tempo de áudio em % do limite, sem divisão.
static uint16_t porcento(void)
{
    uint16_t um = 0, n = 0, c = medida[1], us = medida[0];
    while (c >= 100) { c -= 100; ++um; }
    if (!um) return 0;
    while (us >= um) { us -= um; ++n; }
    return n;
}

static void mandar(const char *s) { do P_DADO = *s; while (*s++); }     // com o 0
static void mandar_sem(const char *s) { while (*s) P_DADO = *s++; }

static uint8_t estado(void)
{
    static const char *const nomes[] = { "desligado         ", "conectando        ", "entrando no canal ",
                                         "PRONTO            ", "vai tentar de novo", "desistiu          " };
    static const char *const motivos[] = { "-               ", "nome do servidor", "sem conexao     ", "erro de SSL     ",
                                           "certificado     ", "a conexao caiu  ", "sem resposta    ", "servidor recusou",
                                           "expulso         ", "modulo WiFi     ", "parametro       " };
    uint8_t i, n;
    P_ESTADO = CMD_IRC_ESTADO;
    for (i = 0; i < 21; ++i) st[i] = P_DADO;
    n = st[0] | st[1] << 4;
    if (n != mostrado)
    {
        mostrado = n;
        texto(12, 5, st[0] < 6 ? nomes[st[0]] : "?");
        texto(12, 6, st[1] < 11 ? motivos[st[1]] : "?");
        numero(30, 6, st[2] | (uint16_t)st[3] << 8);
        texto(12, 7, (const char *)st + 4);
        if (st[0] == PRONTO) esteve_pronto = 1;
        else if (esteve_pronto) { esteve_pronto = 0; numero(12, 18, ++quedas); }
    }
    return st[0];
}

static void quadros(uint16_t n)
{
    uint16_t t0 = JIFFY;
    while (JIFFY - t0 < n) { }
}

// Espera ficar pronto; mostra os segundos.
static void esperar_pronto(void)
{
    uint16_t s = 0;
    uint8_t q = 0;
    while (estado() != PRONTO)
    {
        quadros(3);
        if (++q == 20 && st[0] != 5) { q = 0; numero(12, 8, ++s); }
    }
}

// Lê os pacotes; 1 se a mensagem voltou.
static uint8_t voltou(void)
{
    uint8_t n, i, k, certo = 0;
    while (P_ESTADO & HA_BYTE)
    {
        n = P_DADO;
        for (i = 0; i < n; ++i) pacote[i] = P_DADO;
        k = n - (sizeof marca - 1);
        if (pacote[0] != 'M' || n < sizeof marca) continue;
        for (i = 0; i < sizeof marca - 1 && pacote[k + i] == (uint8_t)marca[i]; ++i) { }
        if (i == sizeof marca - 1) certo = 1;
    }
    return certo;
}

static void rodada(uint8_t modo, uint8_t y)
{
    uint8_t k, vieram = 0;
    uint16_t lo, hi, ms, maior = 0, t0;
    som(modo + '1');
    quadros(30);                        // passada a troca de som, começa a medir
    medidas();
    for (k = 0; k < MENSAGENS; ++k)
    {
        esperar_pronto();
        if (++marca[sizeof marca - 2] > 'Z') marca[sizeof marca - 2] = 'A';
        relogio();
        lo = agora_lo;
        hi = agora_hi;
        mandar((const char *)st + 4);
        mandar_sem(marca);
        P_ESTADO = CMD_ENVIAR;
        t0 = JIFFY;
        while (JIFFY - t0 < 600)
        {
            if (!voltou()) continue;
            relogio();
            hi = agora_hi - hi - (agora_lo < lo);
            lo = agora_lo - lo;
            ms = (hi << 6) | (lo >> 10);        // em 1,024 ms
            if (ms > maior) maior = ms;
            ++vieram;
            break;
        }
        estado();
        quadros(90);
    }
    medidas();
    numero(7, y, vieram);
    texto(7, y, "  ");
    texto(9, y, vieram == MENSAGENS ? " 10 de 10" : "   de 10 ");
    if (vieram != MENSAGENS) { numero(7, y, vieram); texto(7, y, "  "); texto(12, y, " de 10"); ++falhas; }
    numero(19, y, maior);
    numero(26, y, porcento());
    numero(33, y, medida[2]);
    if (medida[2]) ++falhas;
}

void principal(void)
{
    uint8_t i;
    bios_texto40();
    texto(2, 1, "IRC com SSL - yamanooto-rede");
    i = identificar();
    P_ESTADO = CMD_IRC_ESTADO;
    if (i < 2 || P_DADO == 0xFF) { texto(2, 3, "FIRMWARE COM IRC NAO ENCONTRADO"); return; }
    P_ESTADO = 11;
    i = P_DADO;
    texto(2, 2, "Firmware");
    bios_posicao(11, 2); bios_chput('0' + i); bios_chput('.'); bios_chput('0' + P_DADO);
    texto(2, 5, "Estado:"); texto(2, 6, "Motivo:"); texto(2, 7, "Apelido:"); texto(2, 8, "Segundos:");
    texto(2, 10, "Som  Voltaram     Pior  Audio  Atraso");
    texto(2, 11, "                    ms      %  blocos");
    texto(2, 12, "-"); texto(2, 13, "SCC"); texto(2, 14, "FM");
    texto(2, 16, "Ao conectar, com FM: audio       %");
    texto(2, 18, "Quedas:   00000");
    texto(2, 19, "Voltas:   00000");

    relogio();
    for (i = 0; i < 4; ++i) { nick[3 + i] = 'A' + (agora_lo & 15); agora_lo >>= 4; }
    nick[0] = 'M'; nick[1] = 'S'; nick[2] = 'X'; nick[7] = 0;
    for (i = 0; i < sizeof marca; ++i) marca[i] = "PCH1 TESTE A"[i];
    mostrado = 0xFF;
    quedas = voltas = falhas = 0;
    esteve_pronto = 0;
    som('3');                           // o pior caso, durante a entrada
    quadros(30);
    medidas();
    P_DADO = 3;                         // SSL, conferindo o certificado
    P_DADO = 6697 & 0xFF;
    P_DADO = 6697 >> 8;
    mandar("irc.libera.chat");
    mandar(nick);
    mandar_sem("#pchess-t");
    mandar_sem(nick);
    comando(CMD_IRC);
    esperar_pronto();
    medidas();
    numero(29, 16, porcento());
    if (medida[2]) { ++falhas; texto(2, 17, "ATRASOU O SOM"); }
    for (;;)
    {
        for (i = 0; i < 3; ++i) rodada(i, 12 + i);
        numero(12, 19, ++voltas);
        texto(2, 21, falhas ? "HOUVE FALHA" : "TUDO CERTO ");
    }
}
