// rede.h - interface de rede do Yamanooto: duas portas de E/S para o MSX.
//
// O núcleo 0 atende as portas; o núcleo 1 cuida do módulo WiFi (esp.h). Entre
// eles há duas filas de um produtor e um consumidor, sem trava, de pacotes:
// um byte de tamanho (1 a 255) e os dados.
//
//   base + 0  leitura: estado           escrita: comando
//   base + 1  leitura: byte recebido    escrita: byte a enviar
//
// Enviar: escrever os dados e o comando ENVIAR. Receber: com HA_BYTE = 1, ler o
// tamanho e depois todos os dados, sem precisar consultar o estado de novo.
//
// Este arquivo não depende do SDK, para poder ser testado no PC.

#ifndef REDE_H
#define REDE_H

#include <stdbool.h>
#include <stdint.h>

#ifndef REDE_NA_RAM
#define REDE_NA_RAM(nome) nome
#endif
#ifndef REDE_BARREIRA
#define REDE_BARREIRA() __sync_synchronize()
#endif
#ifndef REDE_AGORA
#error "Defina REDE_AGORA(): relogio de 32 bits em microssegundos"
#endif

#define REDE_PORTA_PADRAO  0x5Cu
#define REDE_VERSAO        2u       // versão da interface vista pelo MSX

// Estado
#define REDE_HA_BYTE       0x01u    // há pacote ou resposta para ler
#define REDE_CABE_BYTE     0x02u    // cabe mais um byte no pacote a enviar
#define REDE_PAR           0x04u    // conectado: os pacotes estão sendo enviados
#define REDE_WIFI          0x08u    // WiFi pronto, com IP
#define REDE_ERRO          0x10u    // houve perda ou comando inválido; ler apaga
#define REDE_OCUPADO       0x20u    // comando em andamento: esperar
// bits 6 e 7: sempre 0

// Comandos. Depois de LIMPAR, CONECTAR, DESCONECTAR e ECO, esperar OCUPADO = 0.
#define REDE_CMD_IDENTIFICAR 0x01u  // resposta: 'P' 'V' 'N' versão
#define REDE_CMD_LIMPAR      0x02u  // joga fora os pacotes nas duas direções
#define REDE_CMD_DIAGNOSTICO 0x03u  // resposta: 1 byte, REDE_DIAG_*
#define REDE_CMD_CONECTAR    0x04u  // antes, escrever 8 bytes nos dados: IP (4),
                                    // porta do par (2) e porta local (2), byte
                                    // baixo primeiro. IP 255.255.255.255: procura
                                    // na rede local e fica com quem responder
#define REDE_CMD_ENVIAR      0x05u  // envia o que foi escrito nos dados
#define REDE_CMD_DESCONECTAR 0x06u
#define REDE_CMD_ECO         0x07u  // devolve os pacotes sem usar a rede (teste)
#define REDE_CMD_MEDIDAS     0x08u  // resposta: ver rede_medidas()
#define REDE_CMD_RELOGIO     0x09u  // resposta: microssegundos, 4 bytes

#define REDE_CMD_DIAG_FLASH  0x0Au  // resposta: 16 bytes, ver flash_diag
#define REDE_CMD_FIRMWARE    0x0Bu  // resposta: versão do firmware, 2 bytes
#define REDE_CMD_IRC         0x0Cu  // entra num canal de IRC; antes, escrever nos
                                    // dados: opções (1), porta (2, byte baixo
                                    // primeiro) e servidor, apelido e canal, com 0
                                    // entre eles. DESCONECTAR sai
#define REDE_CMD_IRC_ESTADO  0x0Du  // resposta: 21 bytes, ver rede_irc_estado();
                                    // firmware sem IRC: 255

// Opções do IRC
#define REDE_IRC_SSL       0x01u
#define REDE_IRC_CONFERIR  0x02u    // recusa certificado inválido; exige SSL

// Estado do IRC. O bit REDE_PAR do estado geral equivale a PRONTO.
enum { REDE_IRC_DESLIGADO, REDE_IRC_CONECTANDO, REDE_IRC_ENTRANDO, REDE_IRC_PRONTO,
       REDE_IRC_ESPERA,             // caiu ou não conseguiu: tenta de novo sozinho
       REDE_IRC_ERRO };             // desistiu

// Motivo da última falha. "número" traz o detalhe.
enum { REDE_IRC_M_NENHUM, REDE_IRC_M_DNS, REDE_IRC_M_CONEXAO, REDE_IRC_M_SSL,
       REDE_IRC_M_CERTIFICADO, REDE_IRC_M_CAIU, REDE_IRC_M_SEM_RESPOSTA,
       REDE_IRC_M_RECUSA,           // número: resposta do servidor, como 477
       REDE_IRC_M_EXPULSO, REDE_IRC_M_MODULO, REDE_IRC_M_PARAMETRO };

// Primeiro byte dos pacotes recebidos no modo IRC; depois, textos com 0 entre eles
#define REDE_IRC_MENSAGEM  'M'      // de quem, para quem, texto
#define REDE_IRC_ENTROU    'E'      // quem entrou no canal
#define REDE_IRC_SAIU      'S'      // quem saiu do canal
#define REDE_IRC_CAIU      'Q'      // quem saiu do servidor, motivo
#define REDE_IRC_APELIDO   'N'      // apelido velho, novo
#define REDE_IRC_AUSENTE   'X'      // destino de uma mensagem que não existe

// Versão deste firmware; a mesma do CMakeLists.txt. Parte do Yamanooto v1.20.
#define REDE_FIRMWARE_MAIOR  1u
#define REDE_FIRMWARE_MENOR  2u

#define REDE_DIAG_BUSDIR   0x01u    // o sinal PIO0 -> PIO2 do /BUSDIR funciona

#define REDE_FILA          1024u    // potência de 2
#define REDE_PACOTE_MAX    255u
#define REDE_POR_PASSO     32u      // bytes movidos por passo do núcleo 1

enum { REDE_MODO_LIVRE, REDE_MODO_ECO, REDE_MODO_REDE, REDE_MODO_IRC };

typedef struct {
    uint8_t dados[REDE_FILA];
    volatile uint32_t entrada;      // só o produtor escreve
    volatile uint32_t saida;        // só o consumidor escreve
} rede_fila_t;

typedef struct {
    rede_fila_t envio;              // núcleo 0 -> núcleo 1
    rede_fila_t recepcao;           // núcleo 1 -> núcleo 0
    volatile uint32_t limpar;       // 0 parado, 1 pedido, 2 feito pelo núcleo 1

    // Só do núcleo 0
    uint32_t rascunho;              // bytes do pacote ainda não enviado
    uint32_t perdas_vistas;
    uint8_t resposta[24];           // resposta de comando, lida antes da fila
    uint8_t resposta_n, resposta_i;
    uint8_t diagnostico;
    // 0: PSRAM aceita na partida; 1-3: identificação da PSRAM (9Fh); 4-7: palavra
    // lida no teste da partida (certa: 78 56 34 12); 8: gravações na flash
    // desde a partida; 9: recusadas; 10: metade do diário em uso; 11: geração dela;
    // 12-13: duração em ms do último apagamento do diário (0 = nenhum);
    // 14-15: registros achados no diário na partida.
    uint8_t flash_diag[16];
    bool rascunho_ruim;
    bool erro;

    // Pedido do núcleo 0, válido enquanto limpar == 1
    bool modo_novo;
    uint8_t modo_pedido;
    uint8_t par_pedido[8];
    uint8_t irc_param_n;            // os bytes estão no rascunho, na fila de envio

    // Do núcleo 1, lidos pelo núcleo 0
    volatile bool ativo;            // o MSX usou a rede (este, do núcleo 0)
    volatile bool wifi, par_pronto;
    volatile uint8_t wifi_estado;   // resposta do módulo; 5 = tem IP
    volatile uint8_t par_ip[4];
    volatile uint32_t perdas;       // pacotes recebidos que não couberam
    volatile uint32_t falhas_modulo, erros_envio;
    volatile uint32_t audio_max_us, audio_estouros;
    volatile uint32_t audio_orcamento_us;
    volatile bool zerar_audio;      // pedido do núcleo 0
    volatile uint8_t irc_estado, irc_motivo;
    volatile uint16_t irc_numero;
    volatile uint8_t irc_apelido[17];

    // Só do núcleo 1
    uint8_t modo;
    uint8_t par[8];
    uint32_t eco_i;
    uint8_t irc_param[REDE_PACOTE_MAX];
} rede_t;

static inline uint32_t REDE_NA_RAM(rede_ocupacao)(const rede_fila_t *f)
{
    return f->entrada - f->saida;
}

static inline uint8_t *REDE_NA_RAM(rede_lugar)(rede_fila_t *f, uint32_t i)
{
    return &f->dados[i & (REDE_FILA - 1u)];
}

// Produtor: os bytes do pacote já estão em entrada + 1...; publica o pacote.
static inline void REDE_NA_RAM(rede_publicar)(rede_fila_t *f, uint32_t n)
{
    uint32_t e = f->entrada;
    *rede_lugar(f, e) = (uint8_t)n;
    REDE_BARREIRA();                // os dados antes do índice
    f->entrada = e + n + 1u;
}

// ----------------------------------------------------------- núcleo 0 (MSX)
static inline void REDE_NA_RAM(rede_concluir_limpeza)(rede_t *r)
{
    if (r->limpar == 2u)
    {
        REDE_BARREIRA();
        r->recepcao.saida = r->recepcao.entrada;
        REDE_BARREIRA();
        r->perdas_vistas = r->perdas;
        r->limpar = 0u;
    }
}

static inline void REDE_NA_RAM(rede_pedir)(rede_t *r, bool modo_novo, uint8_t modo)
{
    r->modo_novo = modo_novo;
    r->modo_pedido = modo;
    r->rascunho = 0u;
    r->rascunho_ruim = false;
    r->resposta_n = r->resposta_i = 0u;
    r->erro = false;
    REDE_BARREIRA();
    r->limpar = 1u;
}

static inline void REDE_NA_RAM(rede_resposta16)(rede_t *r, uint32_t v)
{
    if (v > 0xFFFFu)
        v = 0xFFFFu;
    r->resposta[r->resposta_n++] = (uint8_t)v;
    r->resposta[r->resposta_n++] = (uint8_t)(v >> 8);
}

// 17 bytes: estado do módulo (1), IP do par (4) e, com 2 bytes cada: tempo máximo
// e orçamento de um bloco de áudio em us, blocos atrasados, falhas do módulo,
// pacotes recebidos perdidos e erros de envio. Zera as medidas de áudio.
static inline void REDE_NA_RAM(rede_medidas)(rede_t *r)
{
    r->resposta[r->resposta_n++] = r->wifi_estado;
    for (int i = 0; i < 4; ++i)
        r->resposta[r->resposta_n++] = r->par_ip[i];
    rede_resposta16(r, r->audio_max_us);
    rede_resposta16(r, r->audio_orcamento_us);
    rede_resposta16(r, r->audio_estouros);
    rede_resposta16(r, r->falhas_modulo);
    rede_resposta16(r, r->perdas);
    rede_resposta16(r, r->erros_envio);
    r->zerar_audio = true;
}

// 21 bytes: estado, motivo, número (2) e o apelido em uso, com 0 até o fim.
static inline void REDE_NA_RAM(rede_irc_estado)(rede_t *r)
{
    r->resposta[r->resposta_n++] = r->irc_estado;
    REDE_BARREIRA();
    r->resposta[r->resposta_n++] = r->irc_motivo;
    rede_resposta16(r, r->irc_numero);
    for (uint32_t i = 0; i < 17u; ++i)
        r->resposta[r->resposta_n++] = r->irc_apelido[i];
}

static inline void REDE_NA_RAM(rede_comando)(rede_t *r, uint8_t v)
{
    uint32_t n = r->rascunho;
    switch (v)
    {
    case REDE_CMD_ENVIAR:
        if (n == 0u || r->rascunho_ruim)
            r->erro = true;
        else
            rede_publicar(&r->envio, n);
        r->rascunho = 0u;
        r->rascunho_ruim = false;
        return;
    case REDE_CMD_CONECTAR:
        if (n != 8u || r->rascunho_ruim)
        {
            r->rascunho = 0u;
            r->rascunho_ruim = false;
            r->erro = true;
            return;
        }
        for (uint32_t i = 0; i < 8u; ++i)
            r->par_pedido[i] = *rede_lugar(&r->envio, r->envio.entrada + 1u + i);
        r->ativo = true;
        rede_pedir(r, true, REDE_MODO_REDE);
        return;
    case REDE_CMD_IRC:
        if (n == 0u || r->rascunho_ruim)
        {
            r->rascunho = 0u;
            r->rascunho_ruim = false;
            r->erro = true;
            return;
        }
        r->irc_param_n = (uint8_t)n;
        r->ativo = true;
        rede_pedir(r, true, REDE_MODO_IRC);
        return;
    case REDE_CMD_DESCONECTAR:
        rede_pedir(r, true, REDE_MODO_LIVRE);
        return;
    case REDE_CMD_ECO:
        rede_pedir(r, true, REDE_MODO_ECO);
        return;
    case REDE_CMD_LIMPAR:
        rede_pedir(r, false, 0u);
        return;
    default:
        break;
    }

    // Comandos com resposta
    r->resposta_n = r->resposta_i = 0u;
    if (v == REDE_CMD_IDENTIFICAR)
    {
        r->resposta[0] = 'P';
        r->resposta[1] = 'V';
        r->resposta[2] = 'N';
        r->resposta[3] = REDE_VERSAO;
        r->resposta_n = 4u;
        r->ativo = true;            // o módulo WiFi só é usado a partir daqui
    }
    else if (v == REDE_CMD_DIAGNOSTICO)
    {
        r->resposta[0] = r->diagnostico;
        r->resposta_n = 1u;
    }
    else if (v == REDE_CMD_DIAG_FLASH)
    {
        for (uint32_t i = 0; i < 16u; ++i)
            r->resposta[i] = r->flash_diag[i];
        r->resposta_n = 16u;
    }
    else if (v == REDE_CMD_FIRMWARE)
    {
        r->resposta[0] = REDE_FIRMWARE_MAIOR;
        r->resposta[1] = REDE_FIRMWARE_MENOR;
        r->resposta_n = 2u;
    }
    else if (v == REDE_CMD_MEDIDAS)
        rede_medidas(r);
    else if (v == REDE_CMD_IRC_ESTADO)
        rede_irc_estado(r);
    else if (v == REDE_CMD_RELOGIO)
    {
        uint32_t t = REDE_AGORA();
        rede_resposta16(r, t & 0xFFFFu);
        rede_resposta16(r, t >> 16);
    }
    else
        r->erro = true;
}

static inline void REDE_NA_RAM(rede_escrever)(rede_t *r, bool dado, uint8_t v)
{
    rede_concluir_limpeza(r);
    if (r->limpar != 0u)
        r->erro = true;             // o MSX não esperou OCUPADO = 0
    else if (!dado)
        rede_comando(r, v);
    else if (r->rascunho < REDE_PACOTE_MAX &&
             rede_ocupacao(&r->envio) + r->rascunho + 2u <= REDE_FILA)
    {
        *rede_lugar(&r->envio, r->envio.entrada + 1u + r->rascunho) = v;
        ++r->rascunho;
    }
    else
    {
        r->rascunho_ruim = true;    // não coube: o pacote inteiro é descartado
        r->erro = true;
    }
}

static inline uint8_t REDE_NA_RAM(rede_ler)(rede_t *r, bool dado)
{
    rede_concluir_limpeza(r);
    if (dado)
    {
        if (r->resposta_i < r->resposta_n)
            return r->resposta[r->resposta_i++];
        uint32_t s = r->recepcao.saida;
        if (r->limpar == 0u && s != r->recepcao.entrada)
        {
            REDE_BARREIRA();
            uint8_t b = *rede_lugar(&r->recepcao, s);
            REDE_BARREIRA();        // libera o lugar só depois de ler
            r->recepcao.saida = s + 1u;
            return b;
        }
        r->erro = true;             // leitura sem byte disponível
        return 0xFFu;
    }

    uint8_t e = 0u;
    if (r->wifi)
        e |= REDE_WIFI;
    if (r->resposta_i < r->resposta_n)
        e |= REDE_HA_BYTE;
    if (r->limpar != 0u)
        e |= REDE_OCUPADO;
    else
    {
        uint32_t p = r->perdas;
        if (p != r->perdas_vistas)
        {
            r->perdas_vistas = p;
            r->erro = true;
        }
        if (rede_ocupacao(&r->recepcao) != 0u)
            e |= REDE_HA_BYTE;
        if (r->rascunho < REDE_PACOTE_MAX &&
            rede_ocupacao(&r->envio) + r->rascunho + 2u <= REDE_FILA)
            e |= REDE_CABE_BYTE;
        if (r->par_pronto)
            e |= REDE_PAR;
    }
    if (r->erro)
    {
        e |= REDE_ERRO;
        r->erro = false;
    }
    return e;
}

// -------------------------------------------------------- núcleo 1 (serviço)
// Atende LIMPAR e troca de modo. Devolve false se não há nada mais a fazer agora;
// *mudou avisa que o que estava em andamento deve ser descartado.
static inline bool REDE_NA_RAM(rede_servico_pedidos)(rede_t *r, bool *mudou)
{
    *mudou = false;
    if (r->limpar == 1u)
    {
        REDE_BARREIRA();
        if (r->modo_novo)
        {
            r->modo = r->modo_pedido;
            for (int i = 0; i < 8; ++i)
                r->par[i] = r->par_pedido[i];
            for (int i = 0; i < 4; ++i)
                r->par_ip[i] = r->modo == REDE_MODO_REDE ? r->par[i] : 0u;
            r->par_pronto = r->modo == REDE_MODO_ECO;
            r->irc_estado = REDE_IRC_DESLIGADO;
            if (r->modo == REDE_MODO_IRC)
                for (uint32_t i = 0; i < r->irc_param_n; ++i)
                    r->irc_param[i] = *rede_lugar(&r->envio, r->envio.entrada + 1u + i);
        }
        r->envio.saida = r->envio.entrada;
        r->eco_i = 0u;
        *mudou = true;
        REDE_BARREIRA();
        r->limpar = 2u;
    }
    return r->limpar == 0u;
}

// Eco local, em passos curtos.
static inline void REDE_NA_RAM(rede_servico_eco)(rede_t *r)
{
    uint32_t s = r->envio.saida;
    if (s == r->envio.entrada)
        return;
    REDE_BARREIRA();
    uint32_t n = *rede_lugar(&r->envio, s);
    if (REDE_FILA - rede_ocupacao(&r->recepcao) < n + 1u)
        return;                     // espera o MSX ler
    uint32_t e = r->recepcao.entrada;
    uint32_t i = r->eco_i, fim = i + REDE_POR_PASSO;
    if (fim > n)
        fim = n;
    for (; i < fim; ++i)
        *rede_lugar(&r->recepcao, e + 1u + i) = *rede_lugar(&r->envio, s + 1u + i);
    r->eco_i = i;
    if (i == n)
    {
        rede_publicar(&r->recepcao, n);
        r->envio.saida = s + n + 1u;
        r->eco_i = 0u;
    }
}

#endif // REDE_H
