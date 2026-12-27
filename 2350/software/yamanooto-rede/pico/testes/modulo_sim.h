// Módulo ESP8266 simulado (firmware UNAPI v1.4) com relógio virtual, e um "PC"
// que devolve os pacotes. Permite plantar falhas.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint32_t sim_agora;
#define REDE_AGORA() sim_agora

#define SIM_BYTE_NS 11636u
static struct {
    uint8_t rx[4096]; uint32_t rx_t[4096]; unsigned rx_e, rx_s;     // módulo -> Pico
    uint32_t tx_fim;                    // a transmissão do Pico acaba aqui
    int estado_wifi;                    // 5 = tem IP
    int aberta; unsigned porta_local;
    struct { uint8_t ip_porta[6]; uint8_t d[300]; unsigned n; uint32_t t; } pac[64];
    unsigned pac_n;
    unsigned latencia_us, perder_1_em;  // rede
    unsigned mudo_1_em, lixo_1_em;      // falhas do módulo
    int pc_vivo;
    unsigned pedidos[256], enviados;
    uint8_t ultimo_envio[300]; unsigned ultimo_envio_n;
} sim;
// Conexões TCP: quem testa o IRC atende os pedidos 6 e 13 a 18; false = desconhecido.
static int (*sim_tcp)(uint8_t f, const uint8_t *p, unsigned tam);
static uint32_t sim_demora;             // tempo a mais antes da próxima resposta
static const uint8_t SIM_PC[6] = { 192, 0, 2, 16, 0x5C, 0x5C };

static void sim_por(uint8_t b, uint32_t t)
{
    if (sim.rx_e - sim.rx_s >= 4096) abort();
    sim.rx[sim.rx_e & 4095] = b; sim.rx_t[sim.rx_e++ & 4095] = t;
}
static void sim_responder(uint8_t f, uint8_t erro, const uint8_t *d, unsigned n)
{
    uint8_t c[4] = { f, erro, (uint8_t)(n >> 8), (uint8_t)n };
    uint32_t t = sim.tx_fim + 60 + sim_demora;
    sim_demora = 0;
    if (sim.mudo_1_em && rand() % sim.mudo_1_em == 0) return;
    if (sim.lixo_1_em && rand() % sim.lixo_1_em == 0) c[0] ^= 0x40;
    for (unsigned i = 0; i < n + 4; ++i)
        sim_por(i < 4 ? c[i] : d[i - 4], t + (i + 1) * SIM_BYTE_NS / 1000);
}
static void sim_chegar(const uint8_t *origem, const uint8_t *d, unsigned n, uint32_t t)
{
    if (!sim.aberta || sim.pac_n >= 64) return;
    memcpy(sim.pac[sim.pac_n].ip_porta, origem, 6);
    memcpy(sim.pac[sim.pac_n].d, d, n);
    sim.pac[sim.pac_n].n = n; sim.pac[sim.pac_n++].t = t;
}
static void sim_enviar(const uint8_t *p, uint32_t n)
{
    static uint8_t todos[4] = { 255, 255, 255, 255 };
    uint8_t f = p[0], r[300];
    sim.tx_fim = sim_agora + n * SIM_BYTE_NS / 1000;
    ++sim.pedidos[f];
    if (f == 'g')
    {
        if (n != 1) abort();
        r[0] = (uint8_t)sim.estado_wifi; memcpy(r + 1, "rede", 5);
        sim_responder(f, 0, r, 6);
        return;
    }
    unsigned tam = p[1] * 256u + p[2];
    if (n != tam + 3) abort();
    p += 3;
    if (f == 8)
    {
        if (tam != 3 || p[2] != 1) abort();
        if (sim.estado_wifi != 5) sim_responder(f, 2, 0, 0);
        else if (sim.aberta) sim_responder(f, 10, 0, 0);
        else { sim.aberta = 1; sim.pac_n = 0; sim.porta_local = p[0] + p[1] * 256u; r[0] = 1; sim_responder(f, 0, r, 1); }
    }
    else if (f == 9) { sim.aberta = 0; sim.pac_n = 0; sim_responder(f, 0, 0, 0); }
    else if (f == 11)
    {
        if (tam < 8) sim_responder(f, 4, 0, 0);
        else if (!sim.aberta) sim_responder(f, 2, 0, 0);
        else if (sim.estado_wifi != 5) sim_responder(f, 11, 0, 0);
        else
        {
            int ao_pc = !memcmp(p + 5, SIM_PC + 4, 2) && (!memcmp(p + 1, SIM_PC, 4) || !memcmp(p + 1, todos, 4));
            ++sim.enviados;
            sim.ultimo_envio_n = tam - 7; memcpy(sim.ultimo_envio, p + 7, tam - 7);
            if (ao_pc && sim.pc_vivo && !(sim.perder_1_em && rand() % sim.perder_1_em == 0))
            {
                uint32_t t = sim.tx_fim + sim.latencia_us;
                if (tam == 8 && p[7] == 'Q') sim_chegar(SIM_PC, (const uint8_t *)"A", 1, t);
                else if (p[7] == 'R') sim_chegar(SIM_PC, p + 7, tam - 7 < 3 ? tam - 7 : 3, t);
                else sim_chegar(SIM_PC, p + 7, tam - 7, t);
            }
            sim_responder(f, 0, 0, 0);
        }
    }
    else if (f == 12)
    {
        unsigned max = p[1] + p[2] * 256u;
        if (!sim.aberta) sim_responder(f, 11, 0, 0);
        else if (!sim.pac_n || (int32_t)(sim_agora - sim.pac[0].t) < 0) sim_responder(f, 3, 0, 0);
        else
        {
            unsigned k = sim.pac[0].n > max ? max : sim.pac[0].n;
            memcpy(r, sim.pac[0].ip_porta, 6); memcpy(r + 6, sim.pac[0].d, k);
            sim_responder(f, 0, r, k + 6);
            memmove(&sim.pac[0], &sim.pac[1], --sim.pac_n * sizeof sim.pac[0]);
        }
    }
    else if (!sim_tcp || !sim_tcp(f, p, tam)) abort();
}
static int sim_enviando(void) { return (int32_t)(sim.tx_fim - sim_agora) > 0; }
static int sim_ler(uint8_t *b)
{
    if (sim.rx_s == sim.rx_e || (int32_t)(sim_agora - sim.rx_t[sim.rx_s & 4095]) < 0) return 0;
    *b = sim.rx[sim.rx_s++ & 4095];
    return 1;
}
#define ESP_HW_ENVIAR(p, n) sim_enviar(p, n)
#define ESP_HW_ENVIANDO()   sim_enviando()
#define ESP_HW_LER(b)       sim_ler(b)
#include "../esp.h"

static rede_t r;
static esp_t e;
static void sim_zerar(void)
{
    memset(&r, 0, sizeof r); memset(&e, 0, sizeof e); memset(&sim, 0, sizeof sim);
    sim_agora = 0xFFFFFFFFu - 3000000u;     // o relógio dá a volta durante o teste
    sim.tx_fim = sim_agora;
    sim.estado_wifi = 5; sim.latencia_us = 4000; sim.pc_vivo = 1;
    r.diagnostico = 1;
    srand(1);
}
// Avança o relógio com o núcleo 1 a cada 45 us.
static void sim_passar(uint32_t us)
{
    static uint32_t resto;
    for (resto += us; resto >= 45; resto -= 45) { sim_agora += 45; rede_servico(&r, &e); }
}
