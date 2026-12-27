// irc.h - cliente de IRC no núcleo 1, com SSL feito pelo módulo WiFi.
//
// O Pico resolve o nome, conecta, entra no servidor e no canal, responde ao PING e
// reconecta. O MSX só vê mensagens, nas mesmas filas de pacotes do UDP. Incluído
// por esp.h; como ele, nunca espera e faz pouco por passo. O formato dos pacotes
// está em README.md.

#ifndef IRC_H
#define IRC_H

#ifndef REDE_TEXTO
#define REDE_TEXTO                  // no Pico, põe as constantes na RAM
#endif

#define IRC_F_DNS      6u
#define IRC_F_ABRIR    13u
#define IRC_F_FECHAR   14u
#define IRC_F_ESTADO   16u
#define IRC_F_ENVIAR   17u
#define IRC_F_RECEBER  18u

#define IRC_LEITURA    256u         // bytes pedidos ao módulo por vez
#define IRC_FOLGA      640u         // espaço na fila para o que uma leitura pode render
#define IRC_LINHA      512u

#define IRC_VAZIO_US     10000u     // intervalo entre perguntas sem dados
#define IRC_CONFERIR_US  2000000u   // a conexão ainda existe?
#define IRC_ENTRAR_US    60000000u  // para entrar no canal
#define IRC_PING_US      90000000u  // servidor calado
#define IRC_PERDIDO_US   150000000u
#define IRC_APELIDO_US   10000000u  // apelido preso à conexão que caiu
#define IRC_SAIDA_US     200000u    // entre o QUIT e o fechamento

enum { IRC_PARADO, IRC_ESPERA, IRC_NOME, IRC_CONEXAO, IRC_VIVO };

// Comandos do próprio cliente a enviar
#define IRC_C_PONG     0x01u
#define IRC_C_NICK     0x02u
#define IRC_C_USER     0x04u
#define IRC_C_JOIN     0x08u
#define IRC_C_PING     0x10u

typedef struct {
    uint8_t fase, conexao, valor;
    uint8_t enviar;                 // IRC_C_*
    uint8_t tentativas;
    bool ssl, conferir;
    bool ja_entrou;
    bool fechar, despedir;          // fechar as conexões TCP; antes, QUIT
    bool saindo;                    // QUIT enviado
    bool perguntei;
    bool linha_ruim;                // perdeu um pedaço: pula até a próxima
    uint16_t porta, linha_n;
    uint32_t t_fase, t_vazio, t_conferir, t_ouvi, t_apelido;
    uint8_t ip[4];
    char servidor[64], canal[51], apelido[17], pong[64];
    char linha[IRC_LINHA + 1u];
} irc_t;

static const uint8_t irc_esperas[5] REDE_TEXTO = { 5, 10, 20, 40, 60 };    // segundos
static const char irc_t_nick[] REDE_TEXTO = "NICK ";
static const char irc_t_user[] REDE_TEXTO = "USER msx 0 * :MSX";
static const char irc_t_join[] REDE_TEXTO = "JOIN ";
static const char irc_t_ping[] REDE_TEXTO = "PING :msx";
static const char irc_t_pong[] REDE_TEXTO = "PONG ";
static const char irc_t_quit[] REDE_TEXTO = "QUIT :Quit";
static const char irc_t_privmsg[] REDE_TEXTO = "PRIVMSG ";
static const char irc_t_part[] REDE_TEXTO = "PART";
static const char irc_t_kick[] REDE_TEXTO = "KICK";
static const char irc_t_error[] REDE_TEXTO = "ERROR";

static inline void REDE_NA_RAM(irc_copiar)(char *d, const char *o, uint32_t tam)
{
    while (tam > 1u && *o)
    {
        *d++ = *o++;
        --tam;
    }
    *d = 0;
}

// true se a palavra é o comando; na tabela, ele pode ter algo depois do espaço.
static inline bool REDE_NA_RAM(irc_comando)(const char *t, const char *comando)
{
    while (*t && *t == *comando)
    {
        ++t;
        ++comando;
    }
    return !*t && (!*comando || *comando == ' ');
}

static inline char REDE_NA_RAM(irc_dobrar)(char c)
{
    if (c >= 'A' && c <= ']')
        return (char)(c + 32);      // no IRC, [ \ ] são { | } maiúsculos
    return c == '^' ? '~' : c;
}

static inline bool REDE_NA_RAM(irc_igual)(const char *a, const char *b)
{
    while (*a && irc_dobrar(*a) == irc_dobrar(*b))
    {
        ++a;
        ++b;
    }
    return irc_dobrar(*a) == irc_dobrar(*b);
}

// Termina a palavra no espaço; devolve o que vem depois.
static inline char *REDE_NA_RAM(irc_cortar)(char *p)
{
    while (*p && *p != ' ')
        ++p;
    if (*p)
        *p++ = 0;
    return p;
}

static inline void REDE_NA_RAM(irc_avisar)(rede_t *r, uint8_t estado, uint8_t motivo, uint32_t numero)
{
    r->irc_motivo = motivo;
    r->irc_numero = (uint16_t)numero;
    r->par_pronto = estado == REDE_IRC_PRONTO;
    REDE_BARREIRA();
    r->irc_estado = estado;
}

static inline void REDE_NA_RAM(irc_mostrar_apelido)(rede_t *r, const irc_t *i)
{
    for (uint32_t k = 0; k < sizeof i->apelido; ++k)
        r->irc_apelido[k] = (uint8_t)i->apelido[k];
}

// Fecha a conexão e marca nova tentativa, cada vez mais espaçada.
static inline void REDE_NA_RAM(irc_repetir)(rede_t *r, irc_t *i, uint8_t motivo, uint32_t numero)
{
    i->fase = IRC_ESPERA;
    i->t_fase = REDE_AGORA();
    i->fechar = true;
    irc_avisar(r, REDE_IRC_ESPERA, motivo, numero);
}

static inline void REDE_NA_RAM(irc_desistir)(rede_t *r, irc_t *i, uint8_t motivo, uint32_t numero)
{
    i->fase = IRC_PARADO;
    i->fechar = true;
    irc_avisar(r, REDE_IRC_ERRO, motivo, numero);
}

// Entrega um evento ao MSX: tipo e até 3 textos, com 0 entre eles.
static inline void REDE_NA_RAM(irc_evento)(rede_t *r, char tipo, const char *a, const char *b, const char *c)
{
    if (REDE_FILA - rede_ocupacao(&r->recepcao) < REDE_PACOTE_MAX + 1u)
    {
        ++r->perdas;
        return;
    }
    uint32_t e = r->recepcao.entrada + 1u, n = 0u;
    const char *t[3] = { a, b, c };
    *rede_lugar(&r->recepcao, e + n++) = (uint8_t)tipo;
    for (int k = 0; k < 3 && t[k]; ++k)
    {
        if (k && n < REDE_PACOTE_MAX)
            *rede_lugar(&r->recepcao, e + n++) = 0u;
        for (const char *p = t[k]; *p && n < REDE_PACOTE_MAX; ++p)
            *rede_lugar(&r->recepcao, e + n++) = (uint8_t)*p;
    }
    rede_publicar(&r->recepcao, n);
}

// ---------------------------------------------------------- linhas do servidor
static inline void REDE_NA_RAM(irc_numerico)(rede_t *r, irc_t *i, uint32_t num, char *resto)
{
    uint32_t t = REDE_AGORA();
    bool entrando = r->irc_estado == REDE_IRC_ENTRANDO;
    if (num == 1u)
    {
        irc_cortar(resto);          // o servidor confirma o apelido
        irc_copiar(i->apelido, resto, sizeof i->apelido);
        irc_mostrar_apelido(r, i);
        i->enviar |= IRC_C_JOIN;
    }
    else if (num == 401u)
    {
        char *quem = irc_cortar(resto);
        irc_cortar(quem);
        irc_evento(r, REDE_IRC_AUSENTE, quem, 0, 0);
    }
    else if (entrando && (num == 433u || num == 436u || num == 437u))
    {
        i->t_apelido = t;
        if (i->ja_entrou)
            return;                 // o par nos conhece por ele: espera ficar livre
        uint32_t n = 0u;
        while (i->apelido[n] && n < 13u)
            ++n;
        for (uint32_t k = n > 3u && n == 13u ? 10u : n, v = t; k < n + 3u; ++k, v /= 10u)
        {
            i->apelido[k] = (char)('0' + v % 10u);
            i->apelido[k + 1u] = 0;
        }
        i->enviar |= IRC_C_NICK;
        i->t_apelido = 0u;
    }
    else if (entrando && num >= 400u && num < 500u && num != 422u)
        irc_desistir(r, i, REDE_IRC_M_RECUSA, num);     // 422: sem mensagem do dia
}

static inline void REDE_NA_RAM(irc_linha)(rede_t *r, irc_t *i)
{
    char *l = i->linha;
    if (l[0] != ':')
    {
        char *dados = irc_cortar(l);
        if (irc_comando(l, irc_t_error))
            irc_repetir(r, i, REDE_IRC_M_CAIU, 0u);
        if (!irc_comando(l, irc_t_ping))
            return;
        irc_copiar(i->pong, dados, sizeof i->pong);
        i->enviar |= IRC_C_PONG;
        return;
    }
    ++l;
    char *cmd = irc_cortar(l), *resto = irc_cortar(cmd);
    for (char *p = l; *p; ++p)
        if (*p == '!')
        {
            *p = 0;
            break;
        }
    if (cmd[0] >= '0' && cmd[0] <= '9')
    {
        uint32_t num = 0u;
        for (char *p = cmd; *p >= '0' && *p <= '9' && num < 1000u; ++p)
            num = num * 10u + (uint32_t)(*p - '0');
        irc_numerico(r, i, num, resto);
        return;
    }
    bool eu = irc_igual(l, i->apelido);
    char *texto = irc_cortar(resto);
    if (*resto == ':')
        ++resto;                    // JOIN, NICK e QUIT podem vir assim
    if (*texto == ':')
        ++texto;
    if (irc_comando(cmd, irc_t_privmsg))
    {
        if (r->irc_estado == REDE_IRC_PRONTO)
            irc_evento(r, REDE_IRC_MENSAGEM, l, resto, texto);
    }
    else if (irc_comando(cmd, irc_t_join))
    {
        if (!eu)
            irc_evento(r, REDE_IRC_ENTROU, l, 0, 0);
        else if (irc_igual(resto, i->canal))
        {
            i->ja_entrou = true;
            i->tentativas = 0u;
            irc_avisar(r, REDE_IRC_PRONTO, 0u, 0u);
        }
    }
    else if (irc_comando(cmd, irc_t_part) && !eu)
        irc_evento(r, REDE_IRC_SAIU, l, 0, 0);
    else if (irc_comando(cmd, irc_t_quit))
    {
        // O motivo inclui a primeira palavra, separada acima.
        if (*texto)
            for (char *p = resto; ; ++p)
                if (!*p)
                {
                    *p = ' ';
                    break;
                }
        irc_evento(r, REDE_IRC_CAIU, l, resto, 0);
    }
    else if (irc_comando(cmd, irc_t_kick))
    {
        irc_cortar(texto);
        if (irc_igual(texto, i->apelido))
            irc_desistir(r, i, REDE_IRC_M_EXPULSO, 0u);
        else
            irc_evento(r, REDE_IRC_SAIU, texto, 0, 0);
    }
    else if (irc_comando(cmd, irc_t_nick))
    {
        if (eu)
        {
            irc_copiar(i->apelido, resto, sizeof i->apelido);
            irc_mostrar_apelido(r, i);
        }
        else
            irc_evento(r, REDE_IRC_APELIDO, l, resto, 0);
    }
}

static inline void REDE_NA_RAM(irc_byte)(rede_t *r, irc_t *i, uint8_t b)
{
    if (i->fase != IRC_VIVO)
        return;                     // a conexão já foi dada por perdida
    if (b == '\n')
    {
        i->linha[i->linha_n] = 0;
        i->linha_n = 0u;
        if (!i->linha_ruim)
            irc_linha(r, i);
        i->linha_ruim = false;
    }
    else if (b != 0u && b != '\r' && i->linha_n < IRC_LINHA)
        i->linha[i->linha_n++] = (char)b;
}

// ------------------------------------------------------------------- pedidos
// Parâmetros do MSX: opções (1), porta (2, byte baixo primeiro), e servidor,
// apelido e canal, com 0 entre eles.
static inline void REDE_NA_RAM(irc_iniciar)(rede_t *r, irc_t *i)
{
    char *campo[3] = { i->servidor, i->apelido, i->canal };
    const uint32_t tam[3] = { sizeof i->servidor, sizeof i->apelido, sizeof i->canal };
    uint32_t c = 0u, k = 0u;
    bool certo = r->irc_param_n > 3u && (r->irc_param[0] & 0xFCu) == 0u;
    i->ssl = (r->irc_param[0] & REDE_IRC_SSL) != 0u;
    i->conferir = (r->irc_param[0] & REDE_IRC_CONFERIR) != 0u;
    i->porta = (uint16_t)(r->irc_param[1] | (r->irc_param[2] << 8));
    for (uint32_t p = 3u; certo && p <= r->irc_param_n; ++p)
    {
        uint8_t b = p < r->irc_param_n ? r->irc_param[p] : 0u;
        if (b == 0u)
        {
            certo = k != 0u;        // campo vazio
            campo[c][k] = 0;
            k = 0u;
            if (++c == 3u)
            {
                certo = certo && p + 1u >= r->irc_param_n;
                break;
            }
        }
        else if (b <= ' ' || b == ',' || k + 1u >= tam[c])
            certo = false;
        else
            campo[c][k++] = (char)b;
    }
    i->ja_entrou = false;
    i->tentativas = 0u;
    if (!certo || c != 3u || (i->conferir && !i->ssl) || i->porta == 0u)
    {
        i->fase = IRC_PARADO;
        irc_avisar(r, REDE_IRC_ERRO, REDE_IRC_M_PARAMETRO, 0u);
        return;
    }
    i->fase = IRC_NOME;
    irc_mostrar_apelido(r, i);
    irc_avisar(r, REDE_IRC_CONECTANDO, 0u, 0u);
}

static inline uint32_t REDE_NA_RAM(irc_limite)(uint8_t funcao)
{
    if (funcao == IRC_F_ABRIR)
        return 60000000u;           // o módulo se cala enquanto negocia o SSL
    if (funcao == IRC_F_DNS)
        return 30000000u;
    return funcao == IRC_F_ENVIAR || funcao == IRC_F_FECHAR ? 10000000u : ESP_LIMITE_US;
}

// O módulo não respondeu, ou respondeu errado.
static inline void REDE_NA_RAM(irc_falhar)(rede_t *r, irc_t *i, uint8_t funcao, bool descartar)
{
    if (funcao == IRC_F_RECEBER)
        i->linha_ruim = true;       // a leitura já saiu do módulo
    else if (funcao == IRC_F_ENVIAR)
        ++r->erros_envio;
    else if ((funcao == IRC_F_DNS || funcao == IRC_F_ABRIR) && !descartar)
        irc_repetir(r, i, REDE_IRC_M_MODULO, 0u);
    if (funcao == IRC_F_ABRIR)
        i->fechar = true;
}

static inline void REDE_NA_RAM(irc_concluir)(rede_t *r, irc_t *i, uint8_t funcao, uint8_t erro, uint32_t n, bool descartar)
{
    uint32_t t = REDE_AGORA();
    if (funcao == IRC_F_FECHAR)
    {
        i->fechar = i->saindo = i->despedir = false;
        return;
    }
    if (descartar)
    {
        if (funcao == IRC_F_ABRIR)
            i->fechar = true;       // pode ter aberto
        return;
    }
    if (i->saindo)
        return;
    switch (funcao)
    {
    case IRC_F_DNS:
        if (erro == 0u && n == 4u)
            i->fase = IRC_CONEXAO;
        else
            irc_repetir(r, i, REDE_IRC_M_DNS, erro);
        break;
    case IRC_F_ABRIR:
        if (erro == 0u && n == 1u)
        {
            i->conexao = i->valor;
            i->fase = IRC_VIVO;
            i->t_fase = i->t_ouvi = i->t_conferir = t;
            i->t_vazio = t - IRC_VAZIO_US;
            i->t_apelido = 0u;
            i->linha_n = 0u;
            i->linha_ruim = i->perguntei = false;
            i->enviar = IRC_C_NICK | IRC_C_USER;
            irc_avisar(r, REDE_IRC_ENTRANDO, r->irc_motivo, r->irc_numero);
        }
        else if (n == 1u && i->ssl && i->valor >= 10u)
        {
            // 10 e 11: certificado inválido ou de outro servidor. 19: outro erro de
            // SSL, que inclui certificado sem autoridade conhecida.
            if (i->valor < 19u)
                irc_desistir(r, i, REDE_IRC_M_CERTIFICADO, i->valor);
            else
                irc_repetir(r, i, REDE_IRC_M_SSL, i->valor);
        }
        else
            irc_repetir(r, i, REDE_IRC_M_CONEXAO, erro);
        break;
    case IRC_F_ENVIAR:
        if (erro != 0u)
        {
            ++r->erros_envio;
            irc_repetir(r, i, REDE_IRC_M_CAIU, erro);
        }
        break;
    case IRC_F_ESTADO:
        i->t_conferir = t;
        if ((erro != 0u || i->valor != 4u) && i->fase == IRC_VIVO)
            irc_repetir(r, i, REDE_IRC_M_CAIU, erro);
        break;
    case IRC_F_RECEBER:
        if (i->fase != IRC_VIVO)
            break;                  // uma linha encerrou a conexão
        if (erro != 0u)
            irc_repetir(r, i, REDE_IRC_M_CAIU, erro);
        else if (n > 2u)
        {
            i->t_ouvi = t;
            i->perguntei = false;
        }
        else
            i->t_vazio = t;
        break;
    }
}

static inline uint32_t REDE_NA_RAM(irc_por)(uint8_t *tx, uint32_t n, const char *t)
{
    while (*t)
        tx[n++] = (uint8_t)*t++;
    return n;
}

// Monta um comando do próprio cliente; devolve o tamanho dos dados do pedido.
static inline uint32_t REDE_NA_RAM(irc_montar)(irc_t *i, uint8_t *d)
{
    const char *a, *b = "";
    uint8_t c = i->enviar & (uint8_t)-i->enviar;        // um por vez, nesta ordem
    if (i->despedir) { a = irc_t_quit; c = 0u; }
    else if (c == IRC_C_PONG) { a = irc_t_pong; b = i->pong; }
    else if (c == IRC_C_NICK) { a = irc_t_nick; b = i->apelido; }
    else if (c == IRC_C_USER) a = irc_t_user;
    else if (c == IRC_C_JOIN) { a = irc_t_join; b = i->canal; }
    else a = irc_t_ping;
    i->enviar &= (uint8_t)~c;
    d[0] = i->conexao;
    d[1] = 1u;                      // enviar logo
    uint32_t n = irc_por(d, irc_por(d, 2u, a), b);
    d[n++] = '\r';
    d[n++] = '\n';
    return n;
}

#endif // IRC_H
