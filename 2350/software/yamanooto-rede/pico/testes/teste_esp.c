// Testa rede.h e esp.h juntos, com o módulo simulado e relógio virtual.
#include <stdio.h>
#include "modulo_sim.h"

#define EXIGIR(c) do { if (!(c)) { printf("FALHOU linha %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static uint8_t estado(void) { return rede_ler(&r, false); }
static void cmd(uint8_t c) { rede_escrever(&r, false, c); }
static void por(const void *p, unsigned n) { for (unsigned i = 0; i < n; ++i) rede_escrever(&r, true, ((const uint8_t *)p)[i]); }
static int esperar(uint8_t bits, uint32_t us)
{
    for (uint32_t t = 0; t <= us; t += 45) { if ((estado() & bits) == bits) return 1; sim_passar(45); }
    return 0;
}
static void livre(void) { for (int i = 0; estado() & REDE_OCUPADO; ++i) { EXIGIR(i < 100); sim_passar(45); } }
static unsigned receber(uint8_t *d)
{
    if (!(estado() & REDE_HA_BYTE)) return 0;
    unsigned n = rede_ler(&r, true);
    for (unsigned i = 0; i < n; ++i) d[i] = rede_ler(&r, true);
    return n;
}
static void conectar(const uint8_t *ip_porta)
{
    uint8_t p[8] = { 0, 0, 0, 0, 0, 0, 0x5C, 0x5C };
    memcpy(p, ip_porta, 6); por(p, 8); cmd(REDE_CMD_CONECTAR); livre();
}
static const uint8_t TODOS[6] = { 255, 255, 255, 255, 0x5C, 0x5C };

// Envia pacotes de tamanhos variados e devolve quantos voltaram; o conteúdo dos
// que voltam tem de estar sempre certo e em ordem.
static unsigned trocar(unsigned total, unsigned max)
{
    uint8_t d[256]; unsigned voltaram = 0, ultimo = 0;
    for (unsigned i = 1; i <= total + 20; ++i)
    {
        if (i <= total)
        {
            unsigned n = 5 + rand() % (max - 4);
            d[0] = 'E'; d[1] = (uint8_t)i; d[2] = (uint8_t)(i >> 8); d[3] = (uint8_t)n;
            for (unsigned k = 4; k < n; ++k) d[k] = (uint8_t)(i * 31 + k * 7);
            por(d, n); cmd(REDE_CMD_ENVIAR);
        }
        for (int t = 0; t < 16667 / 90; ++t)
        {
            sim_passar(90);
            unsigned n = receber(d);
            if (!n) continue;
            unsigned s = d[1] + d[2] * 256u;
            EXIGIR(d[0] == 'E' && n == d[3] && s > ultimo && s <= i);
            for (unsigned k = 4; k < n; ++k) EXIGIR(d[k] == (uint8_t)(s * 31 + k * 7));
            ultimo = s; ++voltaram;
        }
    }
    return voltaram;
}

int main(void)
{
    uint8_t d[256];
    sim_zerar();
    // Sem uso da rede pelo MSX, o módulo não é tocado: jogos comuns não mudam.
    sim_passar(3000000);
    for (int i = 0; i < 256; ++i) EXIGIR(!sim.pedidos[i]);

    cmd(REDE_CMD_IDENTIFICAR);
    EXIGIR(estado() & REDE_HA_BYTE);
    EXIGIR(rede_ler(&r, true) == 'P' && rede_ler(&r, true) == 'V' && rede_ler(&r, true) == 'N' && rede_ler(&r, true) == REDE_VERSAO);
    EXIGIR(!(estado() & REDE_HA_BYTE));
    EXIGIR(esperar(REDE_WIFI, 1500000));
    EXIGIR(!(estado() & REDE_PAR));

    // Eco local, limites do pacote e pacote sem dados
    cmd(REDE_CMD_ECO); livre();
    EXIGIR(estado() & REDE_PAR);
    for (int i = 0; i < 256; ++i) d[i] = (uint8_t)(i * 3);
    por(d, 255); EXIGIR(!(estado() & REDE_CABE_BYTE));
    cmd(REDE_CMD_ENVIAR); EXIGIR(esperar(REDE_HA_BYTE, 1000));
    EXIGIR(receber(d) == 255);
    for (int i = 0; i < 255; ++i) EXIGIR(d[i] == (uint8_t)(i * 3));
    por(d, 255); por(d, 1); EXIGIR(estado() & REDE_ERRO);
    cmd(REDE_CMD_ENVIAR); EXIGIR(estado() & REDE_ERRO); sim_passar(2000); EXIGIR(!receber(d));
    cmd(REDE_CMD_ENVIAR); EXIGIR(estado() & REDE_ERRO);
    EXIGIR(rede_ler(&r, true) == 0xFF && (estado() & REDE_ERRO));
    cmd(0x77); EXIGIR(estado() & REDE_ERRO);
    por(d, 7); cmd(REDE_CMD_CONECTAR); EXIGIR(estado() & REDE_ERRO);

    // Fila de envio cheia: o que não coube é descartado inteiro
    cmd(REDE_CMD_LIMPAR); livre();
    unsigned postos = 0;
    for (int i = 0; i < 8; ++i) { d[0] = (uint8_t)i; por(d, 200); cmd(REDE_CMD_ENVIAR); if (!(estado() & REDE_ERRO)) ++postos; }
    EXIGIR(postos == 5);
    sim_passar(20000);
    for (unsigned i = 0; i < postos; ++i) { EXIGIR(esperar(REDE_HA_BYTE, 5000)); EXIGIR(receber(d) == 200 && d[0] == i); }
    EXIGIR(trocar(500, 255) == 500);

    // Rede: por difusão, com quem responder
    conectar(TODOS); EXIGIR(!(estado() & REDE_PAR));
    EXIGIR(esperar(REDE_PAR, 1500000)); EXIGIR(sim.porta_local == 0x5C5C);
    por("Q", 1); cmd(REDE_CMD_ENVIAR); EXIGIR(esperar(REDE_HA_BYTE, 20000));
    EXIGIR(receber(d) == 1 && d[0] == 'A');
    cmd(REDE_CMD_MEDIDAS);
    EXIGIR(rede_ler(&r, true) == 5 && rede_ler(&r, true) == 192 && rede_ler(&r, true) == 0);
    for (int i = 0; i < 14; ++i) rede_ler(&r, true);
    EXIGIR(!(estado() & REDE_ERRO));
    EXIGIR(trocar(1000, 255) == 1000);
    // O relógio mede a ida e volta: 4 ms da rede mais o custo do módulo
    uint32_t t0 = sim_agora; por("E1234567", 8); cmd(REDE_CMD_ENVIAR); EXIGIR(esperar(REDE_HA_BYTE, 20000));
    uint32_t rtt = sim_agora - t0; EXIGIR(receber(d) == 8 && rtt > 4000 && rtt < 6000);
    // Pacote de estranhos é ignorado
    const uint8_t outro[6] = { 192, 0, 2, 99, 1, 2 };
    sim_chegar(outro, (const uint8_t *)"x", 1, sim_agora); sim_passar(20000); EXIGIR(!receber(d));
    // Grande demais: perda avisada, sem lixo na fila
    uint8_t g[300] = { 1 }; sim_chegar(SIM_PC, g, 256, sim_agora); sim_passar(20000);
    EXIGIR((estado() & (REDE_ERRO | REDE_HA_BYTE)) == REDE_ERRO);
    // MSX que não lê: os novos se perdem, os guardados continuam certos
    for (int i = 0; i < 8; ++i) { g[0] = (uint8_t)i; sim_chegar(SIM_PC, g, 200, sim_agora); }
    sim_passar(100000); EXIGIR(r.perdas == 4);
    for (int i = 0; i < 5; ++i) EXIGIR(receber(d) == 200 && d[0] == i);
    EXIGIR(!receber(d));

    // Rajada: a latência do que já chegou não depende da fila de envio
    EXIGIR(r.falhas_modulo == 0);

    // Perda na rede, módulo mudo e módulo com lixo: recupera sozinho
    sim.perder_1_em = 10; unsigned v = trocar(1000, 60); EXIGIR(v > 850 && v < 950); sim.perder_1_em = 0;
    sim.mudo_1_em = 3000; trocar(3000, 60); EXIGIR(r.falhas_modulo > 0); sim.mudo_1_em = 0;
    sim.lixo_1_em = 3000; trocar(3000, 60); sim.lixo_1_em = 0;
    sim_passar(3000000); while (receber(d)) { }
    EXIGIR(estado() & REDE_PAR); EXIGIR(trocar(500, 60) == 500);

    // Queda e volta do WiFi
    sim.estado_wifi = 1; trocar(60, 20); sim_passar(4000000); EXIGIR(!(estado() & REDE_WIFI));
    sim.estado_wifi = 5; EXIGIR(esperar(REDE_WIFI, 2000000)); EXIGIR(trocar(300, 20) == 300);
    // Módulo reiniciado: a conexão some e volta
    sim.aberta = 0; sim_passar(3000000); EXIGIR(estado() & REDE_PAR); EXIGIR(trocar(300, 20) == 300);

    // LIMPAR e CONECTAR a qualquer momento: nada antigo aparece depois
    for (int i = 0; i < 2000; ++i)
    {
        por("velho", 5); cmd(REDE_CMD_ENVIAR); sim_passar(rand() % 700);
        if (i & 1) { cmd(REDE_CMD_LIMPAR); livre(); }
        else { conectar(SIM_PC); EXIGIR(esperar(REDE_PAR, 1200000)); EXIGIR(!(estado() & REDE_HA_BYTE)); }
    }
    sim_passar(100000); while (receber(d)) { }
    EXIGIR(trocar(300, 255) == 300);
    // CONECTAR ao par errado não recebe nada
    conectar(outro); EXIGIR(esperar(REDE_PAR, 1200000)); por("E", 1); cmd(REDE_CMD_ENVIAR); sim_passar(100000); EXIGIR(!receber(d));
    cmd(REDE_CMD_DESCONECTAR); livre(); sim_passar(1000000); EXIGIR(!(estado() & REDE_PAR)); EXIGIR(!sim.aberta);
    printf("rede.h + esp.h: tudo certo (ida e volta simulada %u us com 4000 us de rede)\n", rtt);
    return 0;
}
