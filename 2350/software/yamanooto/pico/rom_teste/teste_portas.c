// ROM de teste das portas de rede do Yamanooto (eco local no Pico).
//
// Repete quatro testes, para sempre, e soma os erros. No turbo R, alterna entre
// o Z80 e o R800 a cada rodada. Teclas: 1 = silêncio, 2 = SCC, 3 = FM.

#include "comum.h"

static uint8_t ida[256], volta[256];
static uint16_t erros[4], rodada, semente, total;
static uint8_t cpu_r800;

static uint8_t aleatorio(void)
{
    semente ^= semente << 7;
    semente ^= semente >> 9;
    semente ^= semente << 8;
    return (uint8_t)semente;
}

static void errar(uint8_t t)
{
    if (erros[t] != 65535) ++erros[t];
    if (total != 65535) ++total;
}

// Manda um byte e confere a volta.
static void eco(uint8_t v, uint8_t t)
{
    if (!esperar(CABE)) { errar(t); return; }
    P_DADO = v;
    P_ESTADO = CMD_ENVIAR;
    if (!esperar(HA_BYTE) || P_DADO != 1 || P_DADO != v) { errar(t); comando(CMD_LIMPAR); }
}

// 0: 4096 bytes, um por vez
static void teste_bytes(void)
{
    uint16_t n = 4096;
    do eco(aleatorio(), 0); while (--n);
}

// 1: 64 pacotes de 255 bytes na velocidade máxima da CPU
static void teste_blocos(void)
{
    uint8_t b, i;
    for (b = 0; b < 64; ++b)
    {
        for (i = 0; i < 255; ++i) ida[i] = aleatorio();
        if (!esperar(CABE)) errar(1);
        bloco_enviar(ida);
        P_ESTADO = CMD_ENVIAR;
        if (!esperar(HA_BYTE)) { errar(1); comando(CMD_LIMPAR); continue; }
        bloco_receber(volta);           // tamanho e dados
        if (volta[0] != 255) errar(1);
        for (i = 0; i < 255; ++i) if (ida[i] != volta[i + 1]) errar(1);
        if (P_ESTADO & (ERRO | HA_BYTE)) { errar(1); comando(CMD_LIMPAR); }
    }
}

// 2: soma da ROM, com um eco entre as leituras
static void teste_rom(void)
{
    const uint8_t *p = (const uint8_t *)0x4000;
    uint16_t soma = 0;
    do
    {
        uint8_t v = *p++;
        soma += v;
        if (!((uint8_t)(uint16_t)p & 7)) eco(v, 2);
    } while (p != (const uint8_t *)FIM_SOMA);
    if (soma != SOMA_ROM) errar(2);
}

// 3: leituras de outros dispositivos entre as nossas (PSG e PPI)
static void teste_vizinhos(void)
{
    uint16_t n = 4096;
    uint8_t slot = PPI_SLOT;
    do
    {
        uint8_t v = aleatorio(), lido;
        __asm__("di");
        PSG_REG = 2;                    // tom do canal B, sem volume
        PSG_ESCR = v;
        P_DADO = v;
        P_ESTADO = CMD_ENVIAR;
        lido = PSG_LER;
        __asm__("ei");
        if (lido != v || PPI_SLOT != slot) errar(3);
        if (!esperar(HA_BYTE) || P_DADO != 1 || P_DADO != v) { errar(3); comando(CMD_LIMPAR); }
    } while (--n);
}

static void mostrar(void)
{
    uint8_t i;
    for (i = 0; i < 4; ++i)
    {
        texto(20, 9 + i, erros[i] ? "ERROS " : "OK    ");
        numero(27, 9 + i, erros[i]);
    }
    numero(27, 14, total);
    texto(2, 16, total ? "*** HA ERROS ***" : "Sem erros.      ");
}

void principal(void)
{
    uint8_t versao, i;

    bios_texto40();
    texto(2, 1, "YAMANOOTO COM REDE: TESTE DAS PORTAS");
    versao = identificar();
    if (!versao)
    {
        texto(2, 4, "Portas 5C/5D: NAO ENCONTRADAS");
        texto(2, 6, "Este firmware nao tem rede.");
        return;
    }
    texto(2, 3, "Portas 5C/5D: encontradas, versao");
    numero(36, 3, versao);
    P_ESTADO = 3;
    texto(2, 4, P_DADO & 1 ? "Sinal do BUSDIR: OK" : "Sinal do BUSDIR: FALHOU");
    comando(CMD_ECO);

    semente = 0xACE1;
    rodada = total = 0;
    cpu_r800 = 0;
    for (i = 0; i < 4; ++i) erros[i] = 0;

    texto(2, 6, "Processador:");
    texto(2, 7, "Rodadas:");
    texto(2, 9, "Byte a byte");
    texto(2, 10, "Blocos rapidos");
    texto(2, 11, "ROM + portas");
    texto(2, 12, "PSG/PPI + portas");
    texto(2, 14, "Total de erros");
    texto(2, 18, "Tempo da rodada:       /60 ou /50 s");
    texto(2, 20, "Som: 1 = nenhum  2 = SCC  3 = FM");

    for (;;)
    {
        uint16_t t0;
        uint8_t k;
        if (VERSAO >= 3)
        {
            bios_cpu(cpu_r800);
            texto(15, 6, cpu_r800 ? "R800" : "Z80 ");
        }
        else
            texto(15, 6, "Z80 ");

        t0 = JIFFY;
        teste_bytes();
        teste_blocos();
        teste_rom();
        teste_vizinhos();
        numero(19, 18, JIFFY - t0);
        numero(15, 7, ++rodada);
        mostrar();
        cpu_r800 ^= 1;

        k = bios_tecla();
        if (k >= '1' && k <= '3') som(k);
    }
}
