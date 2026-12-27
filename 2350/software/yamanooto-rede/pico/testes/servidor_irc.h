// Servidor de IRC simulado, atrás do módulo de modulo_sim.h.
#include <stdarg.h>
#include <stdio.h>
#include "modulo_sim.h"

#define EXIGIR(c) do { if (!(c)) { printf("FALHOU linha %d: %s\n", __LINE__, #c); exit(1); } } while (0)

// ---------------------------------------------------------------- servidor
static struct {
    int aberta, viva;                       // no módulo; no servidor
    char fila[20000]; unsigned n;           // servidor -> módulo
    char entrada[1024]; unsigned entrada_n;
    char nick[32], canal[64]; int user, entrou;
    char preso[32]; uint32_t preso_ate;     // apelido da conexão que caiu
    int dns_falha, abrir_erro, abrir_motivo, mudo_no_abrir, recusa, sem_pong, corta_envio;
    unsigned aberturas, dns, fechamentos, quits, pongs, pings, mensagens, pedidos_nick;
    uint8_t opcoes; unsigned porta; char nome[80], dns_nome[80];
    char ultima[600];                       // último PRIVMSG recebido, inteiro
} s;

static void diz(const char *fmt, ...)
{
    char l[700]; va_list a;
    va_start(a, fmt); int n = vsnprintf(l, sizeof l - 2, fmt, a); va_end(a);
    if (!s.viva) return;
    if (s.n + (unsigned)n + 2 > sizeof s.fila) abort();
    memcpy(s.fila + s.n, l, (unsigned)n); s.n += (unsigned)n;
    memcpy(s.fila + s.n, "\r\n", 2); s.n += 2;
}
static void registrar(void)
{
    if (!s.nick[0] || !s.user) return;
    if (s.recusa == 465) { diz(":srv 465 %s :You are banned", s.nick); return; }
    diz(":srv 001 %s :Welcome", s.nick);
    diz(":srv 005 %s A=1 B=2 :are supported by this server", s.nick);
    diz(":srv 422 %s :MOTD File is missing", s.nick);
}
static void srv_linha(char *l)
{
    if (!strncmp(l, "NICK ", 5))
    {
        ++s.pedidos_nick;
        EXIGIR(strlen(l + 5) <= 16);
        if (s.preso[0] && !strcmp(l + 5, s.preso) && (int32_t)(s.preso_ate - sim_agora) > 0)
        { diz(":srv 433 * %s :Nickname is already in use.", l + 5); return; }
        strcpy(s.nick, l + 5); registrar();
    }
    else if (!strncmp(l, "USER ", 5)) { s.user = 1; registrar(); }
    else if (!strncmp(l, "JOIN ", 5))
    {
        if (s.recusa == 477) { diz(":srv 477 %s %s :Cannot join channel (+r)", s.nick, l + 5); return; }
        strcpy(s.canal, l + 5); s.entrou = 1;
        diz(":%s!~msx@casa JOIN %s", s.nick, s.canal);
        diz(":srv 353 %s = %s :%s @outro", s.nick, s.canal, s.nick);
        diz(":srv 366 %s %s :End of /NAMES list.", s.nick, s.canal);
    }
    else if (!strncmp(l, "PONG ", 5)) { EXIGIR(!strcmp(l + 5, ":abc123")); ++s.pongs; }
    else if (!strncmp(l, "PING ", 5)) { ++s.pings; if (!s.sem_pong) diz(":srv PONG srv %s", l + 5); }
    else if (!strncmp(l, "QUIT ", 5)) { ++s.quits; s.viva = 0; }
    else if (!strncmp(l, "PRIVMSG ", 8))
    {
        EXIGIR(s.entrou);
        ++s.mensagens; strcpy(s.ultima, l + 8);
        char *p = strchr(l + 8, ' '); EXIGIR(p && p[1] == ':'); *p = 0;
        if (!strcmp(l + 8, s.nick)) diz(":%s!~msx@casa PRIVMSG %s %s", s.nick, s.nick, p + 1);
        else if (!strcmp(l + 8, "ninguem")) diz(":srv 401 %s ninguem :No such nick/channel", s.nick);
    }
    else { printf("linha inesperada: %s\n", l); exit(1); }
}
static int tcp(uint8_t f, const uint8_t *p, unsigned tam)
{
    uint8_t v[300] = { 0 };
    if (f == 6)
    {
        ++s.dns; memcpy(s.dns_nome, p, tam); s.dns_nome[tam] = 0; sim_demora = 40000;
        v[0] = 192; v[2] = 2; v[3] = 7;
        if (s.dns_falha || sim.estado_wifi != 5) sim_responder(f, 8, 0, 0); else sim_responder(f, 0, v, 4);
    }
    else if (f == 13)
    {
        ++s.aberturas; s.opcoes = p[10]; s.porta = p[4] + p[5] * 256u;
        EXIGIR(p[0] == 192 && p[3] == 7 && p[6] == 255 && p[7] == 255 && !(p[10] & 2));
        EXIGIR(tam == 11 || (p[tam - 1] == 0 && (p[10] & 4)));
        strcpy(s.nome, tam > 11 ? (const char *)p + 11 : "");
        if (s.mudo_no_abrir) { sim.tx_fim += 0; s.aberta = 1; return 1; }
        sim_demora = p[10] & 4 ? 1800000 : 170000;
        if (s.aberta) sim_responder(f, 9, 0, 0);            // um SSL só por vez
        else if (s.abrir_erro) { v[0] = (uint8_t)s.abrir_motivo; sim_responder(f, (uint8_t)s.abrir_erro, v, s.abrir_motivo ? 1 : 0); }
        else
        {
            s.aberta = s.viva = 1; s.n = s.entrada_n = 0; s.nick[0] = 0; s.user = s.entrou = 0;
            diz(":srv NOTICE * :*** Checking Ident");
            v[0] = 1; sim_responder(f, 0, v, 1);
        }
    }
    else if (f == 14) { EXIGIR(tam == 1 && p[0] == 0); ++s.fechamentos; s.aberta = s.viva = 0; s.n = 0; sim_responder(f, 0, 0, 0); }
    else if (!s.aberta) sim_responder(f, 11, 0, 0);
    else if (f == 16) { EXIGIR(p[0] == 1); v[0] = 1; v[1] = s.viva || s.n ? 4 : 7; sim_responder(f, 0, v, 16); }
    else if (f == 17)
    {
        EXIGIR(p[0] == 1 && p[1] == 1);
        if (!s.viva) { sim_responder(f, 12, 0, 0); return 1; }
        for (unsigned i = 2; i < tam; ++i)
        {
            if (p[i] != '\n') { EXIGIR(p[i] && s.entrada_n < 600); s.entrada[s.entrada_n++] = (char)p[i]; continue; }
            EXIGIR(s.entrada[s.entrada_n - 1] == '\r' && i == tam - 1);    // um comando por pedido
            s.entrada[s.entrada_n - 1] = 0; s.entrada_n = 0;
            srv_linha(s.entrada);
        }
        sim_responder(f, 0, 0, 0);
    }
    else if (f == 18)
    {
        unsigned max = p[1] + p[2] * 256u, n = s.n > max ? max : s.n;
        EXIGIR(tam == 3 && max == 256);
        if (n > 1 && rand() % 3 == 0) n = 1 + (unsigned)rand() % n;       // pedaços quaisquer
        memcpy(v + 2, s.fila, n); s.n -= n; memmove(s.fila, s.fila + n, s.n);
        sim_responder(f, 0, v, n ? n + 2 : 0);
    }
    else return 0;
    return 1;
}
static void derrubar(int prender)       // a internet caiu; o servidor ainda segura o apelido
{
    s.viva = 0; s.n = 0;
    if (prender) { strcpy(s.preso, s.nick); s.preso_ate = sim_agora + (uint32_t)prender * 1000000u; }
}
