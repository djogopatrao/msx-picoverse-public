// O cliente de IRC do firmware (rede.h, esp.h e irc.h) com o servidor de verdade.
//
// No Pico: só na RAM, cartucho no USB e fora do MSX, com o módulo WiFi real; mede o
// tempo de cada passo do núcleo 1. No PC (-DNO_PC): módulo simulado por irc_real.py.
// Usa um canal e um apelido sorteados e fala só consigo mesmo.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef NO_PC
#include <poll.h>
#include <time.h>
#include <unistd.h>
static uint32_t agora(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000000ull + t.tv_nsec / 1000);
}
#define REDE_AGORA() agora()
static void hw_enviar(const uint8_t *p, uint32_t n) { if (write(1, p, n) != (ssize_t)n) exit(2); }
static bool hw_ler(uint8_t *b)
{
    struct pollfd f = { 0, POLLIN, 0 };
    if (poll(&f, 1, 0) <= 0) return false;
    if (read(0, b, 1) != 1) exit(3);
    return true;
}
#define ESP_HW_ENVIAR(p, n) hw_enviar(p, n)
#define ESP_HW_ENVIANDO()   false
#define ESP_HW_LER(b)       hw_ler(b)
#define MOSTRAR(...) fprintf(stderr, __VA_ARGS__)
static uint32_t ciclos(void) { return 0; }
#else
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "hardware/structs/systick.h"
#define REDE_NA_RAM(nome) __not_in_flash_func(nome)
#define REDE_BARREIRA() __dmb()
#define REDE_AGORA() (timer_hw->timerawl)
static uint8_t anel[1024] __attribute__((aligned(1024)));
static uint32_t anel_i;
static int dma_rx, dma_tx;
static inline void hw_enviar(const uint8_t *p, uint32_t n)
{
    dma_hw->ch[dma_tx].read_addr = (uintptr_t)p;
    dma_hw->ch[dma_tx].al1_transfer_count_trig = n;
}
static inline bool hw_ler(uint8_t *b)
{
    uint32_t fim = dma_hw->ch[dma_rx].write_addr - (uintptr_t)anel;
    if (((fim ^ anel_i) & 1023u) == 0u) return false;
    *b = *(volatile uint8_t *)&anel[anel_i++ & 1023u];
    return true;
}
#define ESP_HW_ENVIAR(p, n) hw_enviar(p, n)
#define ESP_HW_ENVIANDO()   dma_channel_is_busy((uint)dma_tx)
#define ESP_HW_LER(b)       hw_ler(b)
#define MOSTRAR(...) printf(__VA_ARGS__)
static uint32_t ciclos(void) { return systick_hw->cvr; }
#endif
#include "../../esp.h"

#define FW_MHZ 210u                        // o relógio do Yamanooto
static rede_t r;
static esp_t e;

#ifndef NO_PC
static void iniciar(void)
{
    set_sys_clock_khz(FW_MHZ * 1000u, true);
    stdio_init_all();
    uart_init(uart1, 859372);
    gpio_set_function(38, GPIO_FUNC_UART_AUX);
    gpio_set_function(39, GPIO_FUNC_UART_AUX);
    gpio_pull_up(39);
    dma_rx = dma_claim_unused_channel(true);
    dma_channel_config c = dma_channel_get_default_config((uint)dma_rx);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, true);
    channel_config_set_ring(&c, true, 10);
    channel_config_set_dreq(&c, uart_get_dreq(uart1, false));
    dma_channel_configure((uint)dma_rx, &c, anel, &uart_get_hw(uart1)->dr, dma_encode_endless_transfer_count(), true);
    dma_tx = dma_claim_unused_channel(true);
    c = dma_channel_get_default_config((uint)dma_tx);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    channel_config_set_dreq(&c, uart_get_dreq(uart1, true));
    dma_channel_configure((uint)dma_tx, &c, &uart_get_hw(uart1)->dr, e.tx, 0u, false);
    systick_hw->rvr = 0xFFFFFF;
    systick_hw->csr = 5;
    while (!stdio_usb_connected()) sleep_ms(50);
    sleep_ms(300);
}
#endif

static char relatorio[5000];
static size_t relatorio_n;
static void relatar(const char *fmt, ...)
{
    static char l[300];
    va_list a;
    va_start(a, fmt);
    int n = vsnprintf(l, sizeof l, fmt, a);
    va_end(a);
    MOSTRAR("%s\n", l);
    if (relatorio_n + (size_t)n + 2 < sizeof relatorio)
        relatorio_n += (size_t)snprintf(relatorio + relatorio_n, sizeof relatorio - relatorio_n, "%s\n", l);
}

// Tempo dos passos: maior, e quantos passaram de 5 e de 10 us.
static uint32_t pior, passos, acima5, acima10;
static void rodar(uint32_t us)
{
    uint32_t t0 = REDE_AGORA();
    do
    {
        uint32_t c = ciclos();
        rede_servico(&r, &e);
        c = (c - ciclos()) & 0xFFFFFF;
        ++passos;
        if (c > pior) pior = c;
        acima5 += c > 5u * FW_MHZ;
        acima10 += c > 10u * FW_MHZ;
#ifdef NO_PC
        usleep(100);
#else
        busy_wait_us(180);                  // como no firmware: a cada 4 amostras
#endif
    } while (REDE_AGORA() - t0 < us);
}

static void cmd(uint8_t c) { rede_escrever(&r, false, c); }
static void por(const void *p, unsigned n) { for (unsigned i = 0; i < n; ++i) rede_escrever(&r, true, ((const uint8_t *)p)[i]); }
static uint8_t st[21];
static uint8_t estado(void)
{
    cmd(REDE_CMD_IRC_ESTADO);
    for (int i = 0; i < 21; ++i) st[i] = rede_ler(&r, true);
    return st[0];
}
static void entrar(uint8_t op, unsigned porta, const char *srv, const char *nick, const char *canal)
{
    uint8_t p[3] = { op, (uint8_t)porta, (uint8_t)(porta >> 8) };
    por(p, 3); por(srv, strlen(srv) + 1); por(nick, strlen(nick) + 1); por(canal, strlen(canal));
    cmd(REDE_CMD_IRC);
    while (rede_ler(&r, false) & REDE_OCUPADO) rodar(1);
}
static void sair(void)
{
    cmd(REDE_CMD_DESCONECTAR);
    while (rede_ler(&r, false) & REDE_OCUPADO) rodar(1);
    rodar(1500000);
}
// Espera o estado mudar para um dos que encerram; mostra o caminho.
static uint8_t esperar(uint32_t seg)
{
    uint8_t antes = 0xFF, n = 0;
    static const char *const nomes[] = { "desligado", "conectando", "entrando", "pronto", "vai tentar de novo", "desistiu" };
    uint32_t t0 = REDE_AGORA();
    while (REDE_AGORA() - t0 < seg * 1000000u)
    {
        rodar(5000);
        n = estado();
        if (n != antes)
            relatar("  %5u ms: %s, motivo %u, numero %u", (unsigned)((REDE_AGORA() - t0) / 1000), nomes[n], st[1], st[2] + st[3] * 256u);
        antes = n;
        if (n >= REDE_IRC_PRONTO) break;
    }
    return n;
}

#define MENSAGENS 15
static bool conversar(void)
{
    char nick[18], texto[60];
    unsigned vieram = 0, soma = 0, maior = 0;
    memcpy(nick, st + 4, 17);
    for (unsigned k = 0; k < MENSAGENS; ++k)
    {
        int n = snprintf(texto, sizeof texto, "PCH1 teste %u", k);
        uint32_t t0 = REDE_AGORA();
        por(nick, strlen(nick) + 1); por(texto, (unsigned)n); cmd(REDE_CMD_ENVIAR);
        while (REDE_AGORA() - t0 < 10000000u)
        {
            rodar(1000);
            if (!(rede_ler(&r, false) & REDE_HA_BYTE)) continue;
            char d[256];
            unsigned m = rede_ler(&r, true);
            for (unsigned i = 0; i < m; ++i) d[i] = (char)rede_ler(&r, true);
            d[m] = 0;
            if (d[0] != 'M' || m < (unsigned)n || strcmp(d + m - n, texto)) continue;
            unsigned ms = (REDE_AGORA() - t0) / 1000;
            ++vieram; soma += ms;
            if (ms > maior) maior = ms;
            break;
        }
        rodar(1500000);
    }
    relatar("  mensagens que voltaram: %u de %u; media %u ms, maior %u ms", vieram, MENSAGENS, vieram ? soma / vieram : 0, maior);
    return vieram == MENSAGENS;
}

int main(void)
{
#ifndef NO_PC
    iniciar();
#endif
    char nick[17], canal[30];
    unsigned bons = 0;
    relatar("=== IRC do firmware, com servidor de verdade ===");
    cmd(REDE_CMD_IDENTIFICAR);
    for (int i = 0; i < 4; ++i) rede_ler(&r, true);
    rodar(3000000);
    uint32_t v = REDE_AGORA();
    snprintf(nick, sizeof nick, "tst%05u", (unsigned)(v / 7 % 100000));
    snprintf(canal, sizeof canal, "#pchess-tst%05u", (unsigned)(v / 11 % 100000));

    // Certificados errados: tem de recusar conferindo, e abrir sem conferir.
    static const char *const ruins[] = { "wrong.host.badssl.com", "expired.badssl.com", "self-signed.badssl.com" };
    for (int i = 0; i < 3; ++i)
    {
        relatar("%s, conferindo: tem de recusar", ruins[i]);
        entrar(3, 443, ruins[i], nick, canal);
        uint8_t n = esperar(70);
        bool ok = (st[1] == REDE_IRC_M_SSL || st[1] == REDE_IRC_M_CERTIFICADO) && n >= REDE_IRC_ESPERA;
        relatar("  %s", ok ? "OK, recusou" : "FALHA");
        bons += ok;
        sair();
    }
    relatar("O mesmo servidor, sem conferir: tem de abrir (nao e IRC, depois cai)");
    entrar(1, 443, ruins[0], nick, canal);
    uint8_t n = 0;
    for (int i = 0; i < 6000 && (n = estado()) == REDE_IRC_CONECTANDO; ++i) rodar(5000);
    bool ok = n == REDE_IRC_ENTRANDO;
    relatar("  %s", ok ? "OK, abriu" : "FALHA");
    bons += ok;
    sair();

    relatar("irc.libera.chat, com SSL e conferindo o certificado");
    entrar(3, 6697, "irc.libera.chat", nick, canal);
    ok = esperar(70) == REDE_IRC_PRONTO && conversar();
    relatar("  %s", ok ? "OK" : "FALHA");
    bons += ok;
    sair();
    relatar("Entrar de novo, logo depois de sair");
    entrar(3, 6697, "irc.libera.chat", nick, canal);
    ok = esperar(70) == REDE_IRC_PRONTO;
    relatar("  %s", ok ? "OK" : "FALHA");
    bons += ok;
    sair();
    relatar("Falhas do modulo %u, erros de envio %u, perdas %u", (unsigned)r.falhas_modulo, (unsigned)r.erros_envio, (unsigned)r.perdas);
#ifndef NO_PC
    relatar("Passos do nucleo 1: %u; maior %u,%02u us; acima de 5 us: %u; de 10 us: %u", (unsigned)passos,
            (unsigned)(pior / FW_MHZ), (unsigned)(pior % FW_MHZ * 100 / FW_MHZ), (unsigned)acima5, (unsigned)acima10);
#endif
    relatar("RESULTADO: %u de 6", bons);
    relatar("=== FIM ===");
#ifndef NO_PC
    for (;;)
    {
        sleep_ms(10000);
        printf("\n(repetindo o relatorio)\n%.*s", (int)relatorio_n, relatorio);
    }
#endif
    return bons != 6;
}
