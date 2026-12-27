// Testa irc.h com o módulo e um servidor de IRC simulados, e relógio virtual.
#include "servidor_irc.h"

// --------------------------------------------------------------------- MSX
static uint8_t estado(void) { return rede_ler(&r, false); }
static void cmd(uint8_t c) { rede_escrever(&r, false, c); }
static void por(const void *p, unsigned n) { for (unsigned i = 0; i < n; ++i) rede_escrever(&r, true, ((const uint8_t *)p)[i]); }
static void livre(void) { for (int i = 0; estado() & REDE_OCUPADO; ++i) { EXIGIR(i < 100); sim_passar(45); } }
static struct { uint8_t estado, motivo; unsigned numero; char nick[18]; } st;
static void consultar(void)
{
    uint8_t v[21];
    cmd(REDE_CMD_IRC_ESTADO);
    for (int i = 0; i < 21; ++i) { EXIGIR(estado() & REDE_HA_BYTE); v[i] = rede_ler(&r, true); }
    st.estado = v[0]; st.motivo = v[1]; st.numero = v[2] + v[3] * 256u; memcpy(st.nick, v + 4, 17);
    EXIGIR(!v[20]);
}
static void entrar(uint8_t op, unsigned porta, const char *srv, const char *nick, const char *canal)
{
    uint8_t p[3] = { op, (uint8_t)porta, (uint8_t)(porta >> 8) };
    por(p, 3); por(srv, strlen(srv) + 1); por(nick, strlen(nick) + 1); por(canal, strlen(canal));
    cmd(REDE_CMD_IRC); livre();
}
static int ate(uint8_t e, uint32_t seg)
{
    for (uint32_t t = 0; t < seg * 100; ++t) { consultar(); if (st.estado == e) return 1; sim_passar(10000); }
    printf("estado %u motivo %u numero %u\n", st.estado, st.motivo, st.numero);
    return 0;
}
static int receber(char *d)             // o pacote, com '|' no lugar dos 0
{
    if (!(estado() & REDE_HA_BYTE)) return 0;
    int n = rede_ler(&r, true);
    for (int i = 0; i < n; ++i) { d[i] = (char)rede_ler(&r, true); if (!d[i]) d[i] = '|'; }
    d[n] = 0;
    return n;
}
static int chega(const char *t)
{
    char d[256];
    for (int i = 0; i < 400; ++i) { if (receber(d)) { if (strcmp(d, t)) printf("veio: %s\n", d); return !strcmp(d, t); } sim_passar(10000); }
    return 0;
}
static void falar(const char *alvo, const char *texto) { por(alvo, strlen(alvo) + 1); por(texto, strlen(texto)); cmd(REDE_CMD_ENVIAR); }
static void zerar(unsigned semente)
{
    sim_zerar(); memset(&s, 0, sizeof s); sim_tcp = tcp; sim_demora = 0; srand(semente);
    cmd(REDE_CMD_IDENTIFICAR); for (int i = 0; i < 4; ++i) rede_ler(&r, true);
}
static void limpar_fila(void) { char d[256]; while (receber(d)) { } }

int main(void)
{
    char d[256], t[700];
    zerar(1); consultar(); EXIGIR(st.estado == REDE_IRC_DESLIGADO && !(estado() & REDE_HA_BYTE));
    for (unsigned semente = 1; semente <= 30; ++semente)
    {
        // Entrada, opções, conversa e saída
        zerar(semente);
        entrar(3, 6697, "irc.exemplo.org", "MSX1234", "#pchess-sala");
        EXIGIR(ate(REDE_IRC_PRONTO, 20)); EXIGIR(estado() & REDE_PAR);
        EXIGIR(!strcmp(st.nick, "MSX1234") && !strcmp(s.nome, "irc.exemplo.org") && !strcmp(s.dns_nome, s.nome));
        EXIGIR(s.opcoes == 12 && s.porta == 6697 && !strcmp(s.canal, "#pchess-sala") && s.aberturas == 1);
        falar("", "PCH1 ROOM HELLO"); sim_passar(300000);
        EXIGIR(!strcmp(s.ultima, "#pchess-sala :PCH1 ROOM HELLO"));
        falar("outro", "oi\r\nQUIT :x"); sim_passar(300000);
        EXIGIR(!strcmp(s.ultima, "outro :oi  QUIT :x") && s.viva);
        falar("ninguem", "a"); EXIGIR(chega("Xninguem"));
        falar("a b", "c"); falar("so-destino", ""); sim_passar(300000); EXIGIR(r.erros_envio == 2 && s.viva);
        diz(":outro!u@h JOIN #pchess-sala"); EXIGIR(chega("Eoutro"));
        diz(":outro!u@h PRIVMSG #pchess-sala :PCH1 ROOM HERE"); EXIGIR(chega("Moutro|#pchess-sala|PCH1 ROOM HERE"));
        diz(":outro!u@h PRIVMSG MSX1234 :com : e  espacos "); EXIGIR(chega("Moutro|MSX1234|com : e  espacos "));
        diz(":outro!u@h NICK :novo"); EXIGIR(chega("Noutro|novo"));
        diz(":novo!u@h PART #pchess-sala"); EXIGIR(chega("Snovo"));
        diz(":novo!u@h QUIT :Ping timeout: 250 seconds"); EXIGIR(chega("Qnovo|Ping timeout: 250 seconds"));
        diz(":novo!u@h QUIT :Quit"); EXIGIR(chega("Qnovo|Quit"));
        diz(":op!u@h KICK #pchess-sala chato :fora"); EXIGIR(chega("Schato"));
        diz("PING :abc123"); diz(":srv NOTICE MSX1234 :aviso"); diz(""); diz(":"); diz(":x"); diz(":x!y"); diz("lixo"); diz(":x PRIVMSG"); 
        sim_passar(500000); EXIGIR(s.pongs == 1 && s.viva); limpar_fila();
        memset(t, 'a', 600); t[600] = 0; diz(":outro!u@h PRIVMSG MSX1234 :%s", t);   // comprida demais
        sim_passar(500000); EXIGIR(receber(d) == 255 && !strncmp(d, "Moutro|MSX1234|aaa", 18));
        // Rajada com o MSX parado: nada se perde, o servidor é que espera
        for (int i = 0; i < 150; ++i) diz(":outro!u@h PRIVMSG MSX1234 :numero %d de uma rajada comprida", i);
        sim_passar(3000000);
        for (int i = 0; i < 150; ++i) { sprintf(t, "Moutro|MSX1234|numero %d de uma rajada comprida", i); EXIGIR(chega(t)); }
        EXIGIR(r.perdas == 0);
        // Texto do tamanho máximo, ida e volta
        memset(t, 'z', 230); t[230] = 0; falar("MSX1234", t); sim_passar(400000);
        EXIGIR(strlen(s.ultima) == 239); EXIGIR(receber(d) && !strcmp(strrchr(d, '|') + 1, t));
        // LIMPAR não derruba
        falar("outro", "x"); cmd(REDE_CMD_LIMPAR); livre(); sim_passar(300000); EXIGIR(ate(REDE_IRC_PRONTO, 1) && s.aberturas == 1);
        cmd(REDE_CMD_DESCONECTAR); livre(); consultar(); EXIGIR(st.estado == REDE_IRC_DESLIGADO && !(estado() & REDE_PAR));
        sim_passar(1500000); EXIGIR(s.quits == 1 && !s.aberta);

        // Apelido em uso na primeira vez: outro parecido
        strcpy(s.preso, "MSX1234"); s.preso_ate = sim_agora + 100000000u;
        entrar(0, 6667, "irc.exemplo.org", "MSX1234", "#a"); EXIGIR(ate(REDE_IRC_PRONTO, 20));
        EXIGIR(s.opcoes == 0 && s.nome[0] == 0 && strcmp(st.nick, "MSX1234") && !strncmp(st.nick, "MSX1234", 7) && !strcmp(st.nick, s.nick));
        // Queda: volta sozinho, com o mesmo apelido, quando o servidor o soltar
        char meu[32]; strcpy(meu, st.nick);
        derrubar(25); EXIGIR(ate(REDE_IRC_ESPERA, 5) && st.motivo == REDE_IRC_M_CAIU && !(estado() & REDE_PAR));
        falar("outro", "guardada"); EXIGIR(!strstr(s.ultima, "guardada"));
        EXIGIR(ate(REDE_IRC_PRONTO, 60) && !strcmp(st.nick, meu) && !st.motivo); sim_passar(300000);
        EXIGIR(!strcmp(s.ultima, "outro :guardada"));
        // Apelido preso por mais tempo que o limite de entrada
        derrubar(200); EXIGIR(ate(REDE_IRC_ESPERA, 5)); EXIGIR(ate(REDE_IRC_PRONTO, 400) && !strcmp(st.nick, meu));
        // Servidor calado: PING; sem resposta, reconecta
        unsigned ab = s.aberturas; sim_passar(100000000); EXIGIR(s.pings == 1); sim_passar(100000000); EXIGIR(s.aberturas == ab);
        s.sem_pong = 1; EXIGIR(ate(REDE_IRC_ESPERA, 200)); s.sem_pong = 0; EXIGIR(ate(REDE_IRC_PRONTO, 30));
        // ERROR do servidor; WiFi caído
        diz("ERROR :Closing Link"); EXIGIR(ate(REDE_IRC_ESPERA, 5)); EXIGIR(ate(REDE_IRC_PRONTO, 30));
        derrubar(0); sim.estado_wifi = 1; EXIGIR(ate(REDE_IRC_ESPERA, 5)); sim_passar(60000000); consultar(); EXIGIR(st.estado != REDE_IRC_PRONTO);
        sim.estado_wifi = 5; EXIGIR(ate(REDE_IRC_PRONTO, 90)); limpar_fila();
        // Expulso
        diz(":op!u@h KICK #a %s :fora", st.nick); EXIGIR(ate(REDE_IRC_ERRO, 3) && st.motivo == REDE_IRC_M_EXPULSO);
        sim_passar(2000000); EXIGIR(!s.aberta);

        // Recusas: não insiste
        s.recusa = 477; entrar(1, 6697, "s", "n", "#c"); EXIGIR(ate(REDE_IRC_ERRO, 20) && st.motivo == REDE_IRC_M_RECUSA && st.numero == 477 && s.opcoes == 4);
        s.recusa = 465; entrar(1, 6697, "s", "n", "#c"); EXIGIR(ate(REDE_IRC_ERRO, 20) && st.numero == 465); s.recusa = 0;
        // Certificado de outro servidor: desiste e nunca tenta sem SSL
        s.abrir_erro = 4; s.abrir_motivo = 11; ab = s.aberturas;
        entrar(3, 6697, "s", "n", "#c"); EXIGIR(ate(REDE_IRC_ERRO, 20) && st.motivo == REDE_IRC_M_CERTIFICADO && st.numero == 11);
        sim_passar(100000000); EXIGIR(s.aberturas == ab + 1);
        s.abrir_motivo = 19; entrar(3, 6697, "s", "n", "#c"); EXIGIR(ate(REDE_IRC_ESPERA, 20) && st.motivo == REDE_IRC_M_SSL);
        for (int i = 0; i < 100; ++i) { sim_passar(1000000); EXIGIR(s.opcoes == 12); }
        s.abrir_motivo = 0; EXIGIR(ate(REDE_IRC_ESPERA, 90)); s.abrir_erro = 0; EXIGIR(ate(REDE_IRC_PRONTO, 90));
        // DNS; módulo mudo ao abrir (pode ter aberto)
        s.dns_falha = 1; entrar(1, 6697, "s", "n", "#c"); EXIGIR(ate(REDE_IRC_ESPERA, 20) && st.motivo == REDE_IRC_M_DNS); s.dns_falha = 0; EXIGIR(ate(REDE_IRC_PRONTO, 20));
        s.mudo_no_abrir = 1; entrar(1, 6697, "s", "n", "#c"); EXIGIR(ate(REDE_IRC_ESPERA, 90) && st.motivo == REDE_IRC_M_MODULO);
        s.mudo_no_abrir = 0; EXIGIR(ate(REDE_IRC_PRONTO, 30));
        // Parâmetros inválidos
        static const struct { uint8_t op; unsigned porta; const char *a, *b, *c; } ruins[] = {
            { 2, 1, "s", "n", "#c" }, { 4, 1, "s", "n", "#c" }, { 0, 0, "s", "n", "#c" }, { 0, 1, "", "n", "#c" }, { 0, 1, "s", "", "#c" }, { 0, 1, "s", "n", "" },
            { 0, 1, "s", "a b", "#c" }, { 0, 1, "s", "n\r\nQUIT", "#c" }, { 0, 1, "s", "12345678901234567", "#c" }, { 0, 1, "s", "n", "#a,#b" } };
        ab = s.aberturas;
        for (unsigned i = 0; i < sizeof ruins / sizeof *ruins; ++i)
        { entrar(ruins[i].op, ruins[i].porta, ruins[i].a, ruins[i].b, ruins[i].c); consultar(); EXIGIR(st.estado == REDE_IRC_ERRO && st.motivo == REDE_IRC_M_PARAMETRO); }
        por("\1", 1); cmd(REDE_CMD_IRC); livre(); consultar(); EXIGIR(st.motivo == REDE_IRC_M_PARAMETRO);
        cmd(REDE_CMD_IRC); EXIGIR(estado() & REDE_ERRO); sim_passar(3000000); EXIGIR(s.aberturas == ab);

        // IRC, UDP e IRC, trocando em qualquer instante
        for (int k = 0; k < 40; ++k)
        {
            entrar(1, 6697, "s", "n", "#c"); sim_passar((uint32_t)rand() % 4000000);
            uint8_t udp[8]; memcpy(udp, SIM_PC, 6); udp[6] = udp[7] = 0x5C; por(udp, 8); cmd(REDE_CMD_CONECTAR); livre();
            sim_passar((uint32_t)rand() % 3000000);
        }
        for (uint32_t w = 0; !(estado() & REDE_PAR); ++w) { EXIGIR(w < 100); sim_passar(100000); }
        EXIGIR(!s.aberta); limpar_fila(); por("Eco", 3); cmd(REDE_CMD_ENVIAR); EXIGIR(chega("Eco"));

        // Módulo que às vezes emudece ou manda lixo: linhas inteiras, em ordem, e se recupera
        entrar(1, 6697, "s", "n", "#c"); EXIGIR(ate(REDE_IRC_PRONTO, 90)); limpar_fila();
        sim.mudo_1_em = 400; sim.lixo_1_em = 400; int ultimo = -1, vieram = 0;
        for (int i = 0; i < 1500; ++i)
        {
            if (i < 1200) diz(":outro!u@h PRIVMSG n :numero %d fim", i);
            sim_passar(100000);
            while (receber(d)) if (!strncmp(d, "Moutro|", 7)) { int v; char f[8]; EXIGIR(sscanf(d, "Moutro|n|numero %d %7s", &v, f) == 2 && !strcmp(f, "fim") && v > ultimo); ultimo = v; ++vieram; }
        }
        EXIGIR(vieram > 600); sim.mudo_1_em = sim.lixo_1_em = 0; EXIGIR(ate(REDE_IRC_PRONTO, 90));
        falar("n", "pode se perder"); sim_passar(1000000); limpar_fila();     // depois de uma falha, a linha seguinte é descartada
        falar("n", "ainda vivo"); EXIGIR(chega("Mn|n|ainda vivo"));
    }
    printf("irc.h: tudo certo\n");
    return 0;
}
