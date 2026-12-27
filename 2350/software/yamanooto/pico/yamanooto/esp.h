// esp.h - cliente do módulo WiFi (ESP8266 com firmware UNAPI), no núcleo 1.
//
// Máquina de estados que nunca espera: esp_passo() é chamada entre amostras de
// áudio e faz pouco a cada vez. O módulo atende um pedido por vez e não avisa
// quando chega um pacote, então o cliente pergunta o tempo todo.
//
// Quem inclui define o acesso à serial:
//   ESP_HW_ENVIAR(p, n)  começa a transmitir n bytes, sem esperar
//   ESP_HW_ENVIANDO()    true enquanto a transmissão anterior não acabou
//   ESP_HW_LER(&b)       tira um byte recebido; false se não há

#ifndef ESP_H
#define ESP_H

#include "rede.h"

#define ESP_F_ESTADO   'g'
#define ESP_F_ABRIR    8u
#define ESP_F_FECHAR   9u
#define ESP_F_ENVIAR   11u
#define ESP_F_RECEBER  12u

#define ESP_E_SEM_REDE    2u        // no envio, quer dizer conexão fechada
#define ESP_E_SEM_CONEXAO 11u       // no envio, quer dizer sem WiFi

#define ESP_LIMITE_US     1000000u  // espera máxima por uma resposta
#define ESP_CALMA_US      300000u   // silêncio para ressincronizar
#define ESP_VAZIO_US      500u      // intervalo entre perguntas sem pacote
#define ESP_ESTADO_US     3000000u  // conferência do WiFi com a conexão aberta
#define ESP_TENTATIVA_US  500000u   // conferência do WiFi e nova tentativa

enum { ESP_CALANDO, ESP_OCIOSO, ESP_PREPARANDO, ESP_ESPERANDO };

#include "irc.h"

typedef struct {
    uint8_t fase, funcao, ultima;
    bool iniciado;
    bool fechar;                    // fechar tudo antes de continuar
    bool aberta;
    bool descartar;                 // ignorar o resultado do pedido em andamento
    uint8_t conexao;
    uint8_t cab[4], origem[6];
    uint32_t lidos, prep_i, prep_n;
    bool prep_texto;                // IRC: já passou do destino
    uint32_t t_pedido, t_byte, t_vazio, t_estado, t_abrir;
    irc_t irc;
    uint8_t tx[3 + 2 + 8 + REDE_PACOTE_MAX + 3];       // o maior é o PRIVMSG
} esp_t;

static inline void REDE_NA_RAM(esp_pedir)(esp_t *e, uint8_t funcao, uint32_t n)
{
    e->tx[0] = funcao;
    e->tx[1] = (uint8_t)(n >> 8);
    e->tx[2] = (uint8_t)n;
    e->funcao = e->ultima = funcao;
    e->lidos = 0u;
    e->descartar = false;
    e->t_pedido = REDE_AGORA();
    e->fase = ESP_ESPERANDO;
    REDE_BARREIRA();                // o pedido inteiro na RAM antes do DMA
    ESP_HW_ENVIAR(e->tx, funcao == ESP_F_ESTADO ? 1u : n + 3u);
}

static inline void REDE_NA_RAM(esp_falhar)(rede_t *r, esp_t *e)
{
    ++r->falhas_modulo;
    if (e->funcao == ESP_F_ABRIR || e->funcao == ESP_F_FECHAR)
        e->fechar = true;           // não se sabe se o pedido foi atendido
    else if (e->funcao == ESP_F_ENVIAR)
        ++r->erros_envio;
    else if (e->funcao == ESP_F_ESTADO)
        r->wifi = false;
    else if (e->funcao != ESP_F_RECEBER)
        irc_falhar(r, &e->irc, e->funcao, e->descartar);
    e->t_byte = REDE_AGORA();
    e->fase = ESP_CALANDO;
}

static inline void REDE_NA_RAM(esp_reabrir)(rede_t *r, esp_t *e)
{
    e->aberta = false;
    e->fechar = true;
    r->par_pronto = false;
}

// Pacote completo: confere a origem e entrega ao MSX.
static inline void REDE_NA_RAM(esp_entregar)(rede_t *r, esp_t *e, uint32_t n)
{
    if (n <= 6u || e->descartar)
        return;
    n -= 6u;
    bool procurando = (r->par[0] & r->par[1] & r->par[2] & r->par[3]) == 0xFFu;
    bool do_par = true;
    for (int i = 0; i < 6; ++i)
        do_par = do_par && e->origem[i] == r->par[i];
    if (!do_par && !procurando)
        return;
    if (n > REDE_PACOTE_MAX || REDE_FILA - rede_ocupacao(&r->recepcao) < n + 1u)
    {
        ++r->perdas;
        return;
    }
    if (procurando)
        for (int i = 0; i < 6; ++i)
        {
            r->par[i] = e->origem[i];
            if (i < 4)
                r->par_ip[i] = e->origem[i];
        }
    rede_publicar(&r->recepcao, n);
}

static inline void REDE_NA_RAM(esp_concluir)(rede_t *r, esp_t *e, uint32_t n)
{
    uint8_t erro = e->cab[1];
    uint32_t t = REDE_AGORA();
    e->fase = ESP_OCIOSO;
    switch (e->funcao)
    {
    case ESP_F_ESTADO:
        r->wifi = erro == 0u && r->wifi_estado == 5u;
        e->t_estado = t;
        break;
    case ESP_F_FECHAR:
        // Um pedido novo durante o fechamento exige fechar de novo.
        if (!e->descartar)
            e->fechar = false;
        e->aberta = false;
        break;
    case ESP_F_ABRIR:
        e->t_abrir = t;
        if (!e->descartar && erro == 0u && n == 1u)
        {
            e->aberta = true;
            r->par_pronto = true;
            e->t_vazio = t - ESP_VAZIO_US;
        }
        else
            e->fechar = true;
        break;
    case ESP_F_ENVIAR:
        if (erro == 0u)
            break;
        ++r->erros_envio;
        if (erro == ESP_E_SEM_CONEXAO)
        {
            r->wifi = false;
            e->t_estado = t - ESP_TENTATIVA_US;
        }
        else if (erro == ESP_E_SEM_REDE)
            esp_reabrir(r, e);
        break;
    case ESP_F_RECEBER:
        if (erro == 0u)
            esp_entregar(r, e, n);
        else
        {
            e->t_vazio = t;
            if (erro == ESP_E_SEM_CONEXAO && !e->descartar)
                esp_reabrir(r, e);
        }
        break;
    default:
        irc_concluir(r, &e->irc, e->funcao, erro, n, e->descartar);
        break;
    }
}

static inline void REDE_NA_RAM(esp_receber)(rede_t *r, esp_t *e)
{
    uint8_t b;
    for (uint32_t k = 0; k < REDE_POR_PASSO && ESP_HW_LER(&b); ++k)
    {
        uint32_t i = e->lidos++;
        if (i < 4u)
        {
            e->cab[i] = b;
            if (i == 0u && b != e->funcao)
            {
                esp_falhar(r, e);
                return;
            }
        }
        else
        {
            i -= 4u;
            if (e->funcao == ESP_F_ESTADO && i == 0u)
                r->wifi_estado = b;
            else if (e->funcao == ESP_F_ABRIR && i == 0u)
                e->conexao = b;
            else if (e->funcao == IRC_F_RECEBER)
            {
                if (i >= 2u && !e->descartar)       // 2 bytes de contagem antes
                    irc_byte(r, &e->irc, b);
            }
            else if (e->funcao == IRC_F_DNS && i < 4u)
                e->irc.ip[i] = b;
            else if ((e->funcao == IRC_F_ABRIR && i == 0u) || (e->funcao == IRC_F_ESTADO && i == 1u))
                e->irc.valor = b;
            else if (e->funcao == ESP_F_RECEBER)
            {
                // Os dados vão direto para a fila, ainda sem publicar.
                if (i < 6u)
                    e->origem[i] = b;
                else if (i - 6u < REDE_PACOTE_MAX &&
                         rede_ocupacao(&r->recepcao) + (i - 6u) + 2u <= REDE_FILA)
                    *rede_lugar(&r->recepcao, r->recepcao.entrada + 1u + (i - 6u)) = b;
            }
        }
        if (e->lidos >= 4u)
        {
            uint32_t n = ((uint32_t)e->cab[2] << 8) | e->cab[3];
            if (n > 6u + 256u)
            {
                esp_falhar(r, e);
                return;
            }
            if (e->lidos == n + 4u)
            {
                esp_concluir(r, e, n);
                return;
            }
        }
    }
    if (REDE_AGORA() - e->t_pedido > irc_limite(e->funcao))
        esp_falhar(r, e);
}

// Próximo pedido do IRC.
static inline void REDE_NA_RAM(esp_decidir_irc)(rede_t *r, esp_t *e)
{
    irc_t *i = &e->irc;
    uint8_t *d = &e->tx[3];
    uint32_t t = REDE_AGORA();
    if (i->fase == IRC_ESPERA)
    {
        if (t - i->t_fase < irc_esperas[i->tentativas] * 1000000u)
            return;
        if (i->tentativas < sizeof irc_esperas - 1u)
            ++i->tentativas;
        i->fase = IRC_NOME;
        irc_avisar(r, REDE_IRC_CONECTANDO, r->irc_motivo, r->irc_numero);
    }
    if (i->fase == IRC_NOME)
    {
        if (r->wifi)
            esp_pedir(e, IRC_F_DNS, irc_por(d, 0u, i->servidor));
        return;
    }
    if (i->fase == IRC_CONEXAO)
    {
        for (uint32_t k = 0; k < 4u; ++k)
            d[k] = i->ip[k];
        d[4] = (uint8_t)i->porta;
        d[5] = (uint8_t)(i->porta >> 8);
        d[6] = d[7] = 0xFFu;        // porta local qualquer
        d[8] = d[9] = 0u;
        d[10] = i->ssl ? (i->conferir ? 12u : 4u) : 0u;
        uint32_t n = 11u;
        if (i->ssl)
        {
            n = irc_por(d, n, i->servidor);
            d[n++] = 0u;
        }
        esp_pedir(e, IRC_F_ABRIR, n);
        return;
    }
    if (i->fase != IRC_VIVO)
        return;

    bool pronto = r->irc_estado == REDE_IRC_PRONTO;
    if (!pronto && t - i->t_fase >= IRC_ENTRAR_US)
    {
        irc_repetir(r, i, REDE_IRC_M_SEM_RESPOSTA, 0u);
        return;
    }
    if (t - i->t_ouvi >= IRC_PERDIDO_US)
    {
        irc_repetir(r, i, REDE_IRC_M_CAIU, 0u);
        return;
    }
    if (t - i->t_ouvi >= IRC_PING_US && !i->perguntei)
    {
        i->perguntei = true;
        i->enviar |= IRC_C_PING;
    }
    if (i->t_apelido != 0u && !pronto && t - i->t_apelido >= IRC_APELIDO_US)
    {
        i->t_apelido = 0u;
        i->enviar |= IRC_C_NICK;
    }

    bool pode_ler = t - i->t_vazio >= IRC_VAZIO_US &&
                    REDE_FILA - rede_ocupacao(&r->recepcao) >= IRC_FOLGA;
    if (i->enviar)
        esp_pedir(e, IRC_F_ENVIAR, irc_montar(i, d));
    else if (t - i->t_conferir >= IRC_CONFERIR_US)
    {
        d[0] = i->conexao;
        esp_pedir(e, IRC_F_ESTADO, 1u);
    }
    else if (pronto && rede_ocupacao(&r->envio) != 0u && (e->ultima != IRC_F_ENVIAR || !pode_ler))
    {
        e->prep_i = e->prep_n = 0u;
        e->fase = ESP_PREPARANDO;
    }
    else if (pode_ler)
    {
        d[0] = i->conexao;
        d[1] = (uint8_t)IRC_LEITURA;
        d[2] = (uint8_t)(IRC_LEITURA >> 8);
        esp_pedir(e, IRC_F_RECEBER, 3u);
    }
}

// Transforma o pacote "destino, 0, texto" em PRIVMSG. Destino vazio: o canal.
static inline void REDE_NA_RAM(esp_preparar_irc)(rede_t *r, esp_t *e)
{
    REDE_BARREIRA();
    irc_t *im = &e->irc;
    uint8_t *d = &e->tx[3];
    uint32_t s = r->envio.saida;
    uint32_t n = *rede_lugar(&r->envio, s), i = e->prep_i, o = e->prep_n;
    if (i == 0u && o == 0u)
    {
        d[0] = im->conexao;
        d[1] = 1u;
        o = irc_por(d, 2u, irc_t_privmsg);
        if (*rede_lugar(&r->envio, s + 1u) == 0u)
            o = irc_por(d, o, im->canal);
        e->prep_texto = false;
    }
    bool ruim = false;
    for (uint32_t fim = i + REDE_POR_PASSO; i < n && i < fim; ++i)
    {
        uint8_t b = *rede_lugar(&r->envio, s + 1u + i);
        if (!e->prep_texto && b == 0u)
        {
            e->prep_texto = true;
            d[o++] = ' ';
            d[o++] = ':';
        }
        else if (!e->prep_texto && (b <= ' ' || b == ','))
            ruim = true;
        else
            d[o++] = b == 0u || b == '\r' || b == '\n' ? ' ' : b;    // um só comando por pacote
    }
    e->prep_i = i;
    e->prep_n = o;
    if (i < n && !ruim)
        return;
    ruim = ruim || !e->prep_texto || d[o - 1u] == ':';
    REDE_BARREIRA();
    r->envio.saida = s + n + 1u;
    if (ruim)
    {
        ++r->erros_envio;
        e->fase = ESP_OCIOSO;
        return;
    }
    d[o++] = '\r';
    d[o++] = '\n';
    esp_pedir(e, IRC_F_ENVIAR, o);
}

// Escolhe o próximo pedido.
static inline void REDE_NA_RAM(esp_decidir)(rede_t *r, esp_t *e)
{
    uint8_t *d = &e->tx[3], b;
    uint32_t t = REDE_AGORA();
    while (ESP_HW_LER(&b)) { }      // sobras, como o aviso "Ready" do módulo

    if (e->fechar)
    {
        d[0] = 0u;                  // todas as conexões transitórias
        esp_pedir(e, ESP_F_FECHAR, 1u);
        return;
    }
    if (e->irc.fechar)
    {
        if (e->irc.despedir && !e->irc.saindo)
        {
            e->irc.saindo = true;
            e->irc.t_vazio = t;
            esp_pedir(e, IRC_F_ENVIAR, irc_montar(&e->irc, d));
        }
        else if (!e->irc.saindo || t - e->irc.t_vazio >= IRC_SAIDA_US)
        {
            d[0] = 0u;              // solta também o que ficou de antes de um reset
            esp_pedir(e, IRC_F_FECHAR, 1u);
        }
        return;
    }
    bool aberta = e->aberta || e->irc.fase == IRC_VIVO;
    if (t - e->t_estado >= (aberta && r->wifi ? ESP_ESTADO_US : ESP_TENTATIVA_US) &&
        !(e->ultima == ESP_F_ESTADO && aberta))
    {
        esp_pedir(e, ESP_F_ESTADO, 0u);
        return;
    }
    if (r->modo == REDE_MODO_IRC)
        esp_decidir_irc(r, e);
    if (r->modo != REDE_MODO_REDE)
        return;
    if (!e->aberta)
    {
        if (r->wifi && t - e->t_abrir >= ESP_TENTATIVA_US)
        {
            d[0] = r->par[6];
            d[1] = r->par[7];
            d[2] = 1u;              // transitória
            esp_pedir(e, ESP_F_ABRIR, 3u);
        }
        return;
    }

    // Envio primeiro, mas alternado com a recepção quando os dois têm trabalho.
    bool ha_envio = rede_ocupacao(&r->envio) != 0u;
    bool pode_perguntar = t - e->t_vazio >= ESP_VAZIO_US;
    if (ha_envio && (e->ultima != ESP_F_ENVIAR || !pode_perguntar))
    {
        e->prep_i = 0u;
        e->fase = ESP_PREPARANDO;
    }
    else if (pode_perguntar)
    {
        d[0] = e->conexao;
        d[1] = 0x00u;               // até 256 bytes, para notar os grandes demais
        d[2] = 0x01u;
        esp_pedir(e, ESP_F_RECEBER, 3u);
    }
}

static inline void REDE_NA_RAM(esp_preparar)(rede_t *r, esp_t *e)
{
    REDE_BARREIRA();
    uint32_t s = r->envio.saida;
    uint32_t n = *rede_lugar(&r->envio, s);
    uint32_t i = e->prep_i, fim = i + REDE_POR_PASSO;
    if (fim > n)
        fim = n;
    for (; i < fim; ++i)
        e->tx[10u + i] = *rede_lugar(&r->envio, s + 1u + i);
    e->prep_i = i;
    if (i < n)
        return;
    REDE_BARREIRA();
    r->envio.saida = s + n + 1u;
    e->tx[3] = e->conexao;
    for (int k = 0; k < 6; ++k)
        e->tx[4 + k] = r->par[k];
    esp_pedir(e, ESP_F_ENVIAR, n + 7u);
}

static inline void REDE_NA_RAM(esp_passo)(rede_t *r, esp_t *e)
{
    if (!e->iniciado)
    {
        e->iniciado = true;
        e->fechar = true;           // o módulo não reinicia junto com o Pico
        e->fase = ESP_CALANDO;
        e->t_byte = REDE_AGORA();
        e->t_estado = e->t_abrir = e->t_byte - ESP_TENTATIVA_US;
    }
    if (ESP_HW_ENVIANDO())
        return;
    if (e->fase == ESP_ESPERANDO)
        esp_receber(r, e);
    else if (e->fase == ESP_PREPARANDO)
    {
        if (r->modo == REDE_MODO_IRC)
            esp_preparar_irc(r, e);
        else
            esp_preparar(r, e);
    }
    else if (e->fase == ESP_OCIOSO)
        esp_decidir(r, e);
    else
    {
        uint8_t b;
        for (uint32_t k = 0; k < REDE_POR_PASSO && ESP_HW_LER(&b); ++k)
            e->t_byte = REDE_AGORA();
        if (REDE_AGORA() - e->t_byte >= ESP_CALMA_US)
            e->fase = ESP_OCIOSO;
    }
}

// Passo do núcleo 1: pedidos do MSX, eco local ou módulo WiFi.
static inline void REDE_NA_RAM(rede_servico)(rede_t *r, esp_t *e)
{
    bool mudou;
    bool livre = rede_servico_pedidos(r, &mudou);
    if (mudou)
    {
        if (r->modo_novo || r->modo != REDE_MODO_IRC)
            e->descartar = true;    // no IRC, LIMPAR não interrompe a conexão
        if (r->modo_novo)
        {
            e->fechar = true;
            e->aberta = false;
            if (e->irc.fase == IRC_VIVO)
                e->irc.despedir = e->irc.fechar = true;
            e->irc.fase = IRC_PARADO;
            e->irc.enviar = 0u;
            if (r->modo == REDE_MODO_IRC)
            {
                e->irc.fechar = true;
                irc_iniciar(r, &e->irc);
            }
        }
        if (e->fase == ESP_PREPARANDO)
            e->fase = ESP_OCIOSO;   // o pacote foi jogado fora
    }
    if (!livre)
        return;
    if (r->modo == REDE_MODO_ECO)
        rede_servico_eco(r);
    if (r->ativo)
        esp_passo(r, e);
}

#endif // ESP_H
