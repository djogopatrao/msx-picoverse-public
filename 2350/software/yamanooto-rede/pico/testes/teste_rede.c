// Filas de rede.h com os dois lados em threads de verdade, no modo de eco local.
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include "modulo_sim.h"

#define EXIGIR(c) do { if (!(c)) { printf("FALHOU linha %d: %s\n", __LINE__, #c); exit(1); } } while (0)
static volatile int fim;
static void *nucleo1(void *a) { (void)a; while (!fim) { rede_servico(&r, &e); sched_yield(); } return NULL; }

int main(void)
{
    sim_zerar();
    r.envio.entrada = r.envio.saida = r.recepcao.entrada = r.recepcao.saida = 0xFFFFF000u;
    pthread_t t; pthread_create(&t, NULL, nucleo1, NULL);
    rede_escrever(&r, false, REDE_CMD_ECO);
    while (rede_ler(&r, false) & REDE_OCUPADO) sched_yield();
    unsigned env = 0, rec = 0, bytes = 0;
    while (rec < 60000)
    {
        uint8_t st = rede_ler(&r, false);
        EXIGIR(!(st & (REDE_ERRO | 0xC0)));
        unsigned n = 1 + env * 37 % 255;
        if (env < 60000 && rede_ocupacao(&r.envio) + n + 1 <= REDE_FILA)
        {
            for (unsigned i = 0; i < n; ++i) rede_escrever(&r, true, (uint8_t)(env + i * 5));
            rede_escrever(&r, false, REDE_CMD_ENVIAR); ++env;
        }
        if (st & REDE_HA_BYTE)
        {
            n = rede_ler(&r, true); EXIGIR(n == 1 + rec * 37 % 255);
            for (unsigned i = 0; i < n; ++i) EXIGIR(rede_ler(&r, true) == (uint8_t)(rec + i * 5));
            bytes += n; ++rec;
            if (rec % 15000 == 0)
            {
                rede_escrever(&r, false, REDE_CMD_LIMPAR);
                while (rede_ler(&r, false) & REDE_OCUPADO) sched_yield();
                env = rec;
            }
        }
        else sched_yield();
    }
    fim = 1; pthread_join(t, NULL);
    printf("filas: tudo certo (%u pacotes, %u bytes)\n", rec, bytes);
    return 0;
}
