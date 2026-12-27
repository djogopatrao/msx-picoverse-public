// ROM de teste da rede do Yamanooto: troca pacotes com o PC (eco_pc.py) a cada
// quadro, como um jogo, e mede a ida e volta com o relógio do Pico.
//
// Repete para sempre: sem som, com SCC e com FM; no turbo R, em Z80 e R800. Cada
// som toca primeiro com a rede desligada e depois ligada, sem reiniciar a nota,
// para se ouvir a diferença. Os resultados vão para a tela e para o PC.

// Com GRAVAR definido (teste_gravar.c), também salva 256 bytes na flash a cada
// segundo, no meio da troca de pacotes, e confere o que foi gravado.

#include "comum.h"

#define QUADROS   600                   // pacotes por rodada, um por quadro
#define SEM_REDE  300                   // quadros de som com a rede desligada
#define ESPERA    60                    // quadros a mais, para os atrasados
#define P50       (QUADROS / 2)
#define P95       (QUADROS - QUADROS / 20)
#define P99       (QUADROS - QUADROS / 100)
#ifdef GRAVAR
#define CASOS     4                     // SCC e FM, cada um em rajada e por quadro
#define LINHA     18
#else
#define CASOS     3
#define LINHA     17
#endif
#define ENDERECO  ((const uint8_t *)0x7F02)     // IP e portas, postos por montar.py

static uint16_t faixa[256];             // pacotes por tempo, em unidades de 1,024 ms
static uint8_t chegou[QUADROS / 8];
static uint8_t pacote[256];
static uint16_t voltaram, errados, repetidos, soma, soma_erros, rodadas;
static uint16_t p50, p95, p99, maior;
static uint16_t agora_lo, agora_hi;
static uint8_t rodada_id;
static uint16_t linha_id;
static const uint8_t *rom_p;
static uint8_t cpu_r800, modo_som, turbo;
static uint16_t medida[6];              // ver o comando MEDIDAS
static uint16_t audio_sem, atrasos_sem; // áudio com a rede desligada
static uint8_t par_ip[4], pc_ip[4];
static char linha[150];
static uint8_t linha_n;

static void relogio(void)
{
    P_ESTADO = CMD_RELOGIO;
    agora_lo = P_DADO;
    agora_lo |= (uint16_t)P_DADO << 8;
    agora_hi = P_DADO;
    agora_hi |= (uint16_t)P_DADO << 8;
}

static void medidas(void)
{
    uint8_t i;
    P_ESTADO = CMD_MEDIDAS;
    i = P_DADO;
    for (i = 0; i < 4; ++i) par_ip[i] = P_DADO;
    for (i = 0; i < 6; ++i)
    {
        medida[i] = P_DADO;
        medida[i] |= (uint16_t)P_DADO << 8;
    }
}

// ------------------------------------------------------------- linha de texto
static void l_texto(const char *s) { while (*s) linha[linha_n++] = *s++; }
static void l_num(uint16_t n, uint8_t casas)
{
    static const uint16_t casa[5] = { 10000, 1000, 100, 10, 1 };
    uint8_t i;
    for (i = 0; i < 5; ++i)
    {
        char c = '0';
        while (n >= casa[i]) { n -= casa[i]; ++c; }
        if (c != '0') casas = 5;        // nunca corta algarismos
        if (casas >= 5 - i) linha[linha_n++] = c;
    }
}
static void l_ms(uint16_t v)            // 999 = não voltou
{
    if (v == 999) l_texto(" --");
    else l_num(v, 3);
}
static void l_mostrar(uint8_t x, uint8_t y)
{
    linha[linha_n] = 0;
    texto(x, y, linha);
}

// Manda a linha ao PC e espera a confirmação; repete se for preciso.
static void l_mandar(void)
{
    uint8_t t, i, n;
    uint16_t t0;
    ++linha_id;
    for (t = 0; t < 5; ++t)
    {
        P_DADO = 'R';
        P_DADO = (uint8_t)linha_id;
        P_DADO = (uint8_t)(linha_id >> 8);
        for (i = 0; i < linha_n; ++i) P_DADO = linha[i];
        P_ESTADO = CMD_ENVIAR;
        t0 = JIFFY;
        while (JIFFY - t0 < 20)
            if (P_ESTADO & HA_BYTE)
            {
                n = P_DADO;
                for (i = 0; i < n; ++i) pacote[i] = P_DADO;
                if (pacote[0] == 'R' && n == 3 && pacote[1] == (uint8_t)linha_id) return;
            }
    }
}

#ifdef GRAVAR
// ----------------------------------------------------------------- gravação
// Comandos da flash S29GL064, como num jogo para Yamanooto. O setor de teste, de
// 8 KB, fica logo depois da ROM (0x8000 na flash, banco 4), visto em 0x8000.
//
// Cada comando gasta um registro de 512 bytes no diário do firmware, que tem 8192
// e só se apaga cheio, o que demora. Por isso o teste termina sozinho.
#define BANCO_2   (*(volatile uint8_t *)0x9000)
#define SETOR     ((volatile uint8_t *)0x8000)
#define VOLTAS    2                     // repetições de todos os casos

static uint8_t salvo, parte;            // número do save e próxima parte (0 a 9)
static uint16_t gravados, flash_erros, op_max;

// Em inicio.s
extern volatile uint8_t *fl_destino;
extern const uint8_t *fl_origem;
extern uint8_t fl_apagar, fl_falha;
extern uint16_t fl_t0[2];
void flash_copiar(void);
void flash_executar(void);

// Parte 0: apaga o setor. Partes 1 a 8: 32 bytes cada. Parte 9: confere.
static void gravar_parte(void)
{
    uint8_t i, n;
    uint16_t lo, hi;
    volatile uint8_t *p;
    BANCO_2 = 4;
    if (parte == 9)
    {
        i = 0;
        do if (SETOR[i] != (uint8_t)(i * 31 + salvo)) ++flash_erros; while (++i);
        if (SETOR[256] != 0xFF) ++flash_erros;
        ++gravados;
        return;
    }
    fl_apagar = !parte;
    n = parte ? (uint8_t)(parte - 1) << 5 : 0;
    p = SETOR + n;
    fl_destino = p;
    fl_origem = pacote;
    for (i = 0; i < 32; ++i, ++n) pacote[i] = (uint8_t)(n * 31 + salvo);
    fl_falha = 0;
    flash_executar();
    if (fl_falha) ++flash_erros;
    relogio();
    hi = agora_hi - fl_t0[1] - (agora_lo < fl_t0[0]);
    lo = agora_lo - fl_t0[0];
    if (hi) lo = 65535;
    if (lo > op_max) op_max = lo;
}

// Diagnóstico da flash e da PSRAM, dado pelo firmware (ver flash_diag em rede.h).
static void diagnosticar(const char *quando, uint8_t y)
{
    static const char hexa[17] = "0123456789ABCDEF";
    uint8_t i, v;
    linha_n = 0;
    l_texto(quando);
    P_ESTADO = 10;
    for (i = 0; i < 16; ++i)
    {
        v = P_DADO;
        linha[linha_n++] = hexa[v >> 4];
        linha[linha_n++] = hexa[v & 15];
    }
    l_mostrar(2, y);
    l_mandar();
}

// Um save por segundo. Em rajada, tudo no mesmo quadro; senão, uma parte por quadro.
static void gravar(uint16_t quadro)
{
    static uint8_t conta;
    if (!quadro) conta = 30;
    if (++conta == 60)
    {
        conta = 0;
        parte = 0;
        ++salvo;
    }
    if (parte > 9 || flash_erros >= 3) return;      // não insiste se não grava
    if (modo_som & 1) { gravar_parte(); ++parte; }
    else do gravar_parte(); while (++parte < 10 && flash_erros < 3);
}
#endif

// ------------------------------------------------------------------- rodada
static void receber(uint16_t enviados)
{
    uint8_t n, i, f, m;
    uint16_t seq, lo, hi;
    while (P_ESTADO & HA_BYTE)
    {
        n = P_DADO;
        for (i = 0; i < n; ++i) pacote[i] = P_DADO;
        if (pacote[0] != 'E' || pacote[1] != rodada_id) continue;   // de antes
        relogio();
        seq = pacote[2] | (uint16_t)pacote[3] << 8;
        if (n != 9 || seq >= enviados || pacote[8] != (uint8_t)(pacote[2] ^ pacote[4] ^ 0xA5)) { ++errados; continue; }
        m = 1 << (seq & 7);
        if (chegou[seq >> 3] & m) { ++repetidos; continue; }
        chegou[seq >> 3] |= m;
        ++voltaram;
        lo = pacote[4] | (uint16_t)pacote[5] << 8;
        hi = pacote[6] | (uint16_t)pacote[7] << 8;
        hi = agora_hi - hi - (agora_lo < lo);
        lo = agora_lo - lo;
        f = hi >= 4 ? 255 : (uint8_t)(hi << 6) | (uint8_t)(lo >> 10);
        ++faixa[f];
    }
}

// Lê a ROM o tempo todo, em pedaços, para disputar o barramento com a rede.
static void ler_rom(void)
{
    uint8_t i;
    for (i = 0; i < 32; ++i) soma += *rom_p++;
    if (rom_p == (const uint8_t *)FIM_SOMA)
    {
        if (soma != SOMA_ROM) ++soma_erros;
        soma = 0;
        rom_p = (const uint8_t *)0x4000;
    }
}

static void enviar(uint16_t seq)
{
    relogio();
    P_DADO = 'E';
    P_DADO = rodada_id;
    P_DADO = (uint8_t)seq;
    P_DADO = (uint8_t)(seq >> 8);
    P_DADO = (uint8_t)agora_lo;
    P_DADO = (uint8_t)(agora_lo >> 8);
    P_DADO = (uint8_t)agora_hi;
    P_DADO = (uint8_t)(agora_hi >> 8);
    P_DADO = (uint8_t)seq ^ (uint8_t)agora_lo ^ 0xA5;
    P_ESTADO = CMD_ENVIAR;
}

// Tempo de áudio em % do limite, sem divisão.
static uint16_t porcento(uint16_t us)
{
    uint16_t um = 0, n = 0, c = medida[1];
    while (c >= 100) { c -= 100; ++um; }
    if (!um) return 0;
    while (us >= um) { us -= um; ++n; }
    return n;
}

#ifndef GRAVAR
// Só o som e a leitura da ROM, com a conexão fechada.
static void sem_rede(void)
{
    uint16_t i, t0;
    texto(2, 22, "Agora: rede DESLIGADA");
    comando(CMD_DESCONECTAR);
    for (i = 0; i < SEM_REDE; ++i)
    {
        if (i == 60) medidas();         // passada a troca de som, começa a medir
        t0 = JIFFY;
        do ler_rom(); while (JIFFY == t0);
    }
    medidas();
    audio_sem = medida[0];
    atrasos_sem = medida[2];
}
#endif

static uint8_t rodada(void)
{
    uint16_t i, t0, k;
    ++rodada_id;
    voltaram = errados = repetidos = 0;
    for (i = 0; i < 256; ++i) faixa[i] = 0;
    for (i = 0; i < sizeof chegou; ++i) chegou[i] = 0;
#ifdef GRAVAR
    parte = 10;
    op_max = 0;
#endif
    medidas();                          // zera as medidas de áudio
    t0 = JIFFY;
    for (i = 0; i < QUADROS + ESPERA; ++i)
    {
        if (i < QUADROS) enviar(i);
#ifdef GRAVAR
        if (i < QUADROS) gravar(i);
#endif
        k = i < QUADROS ? i + 1 : QUADROS;
        do { receber(k); ler_rom(); } while (JIFFY == t0);
        t0 = JIFFY;
        if (i >= QUADROS && voltaram == QUADROS) break;
        if (i == 180 && !voltaram) return 0;    // o PC sumiu
    }
    medidas();

    // Percentis sobre os enviados: um pacote perdido conta como tempo infinito.
    p50 = p95 = p99 = maior = 999;
    k = 0;
    for (i = 0; i < 256; ++i)
    {
        if (!faixa[i]) continue;
        k += faixa[i];
        maior = i;
        if (p50 == 999 && k >= P50) p50 = i;
        if (p95 == 999 && k >= P95) p95 = i;
        if (p99 == 999 && k >= P99) p99 = i;
    }
    return 1;
}

static void relatar(void)
{
#ifdef GRAVAR
    static const char *const nome[4] = { " SCCr", " SCCq", " FM r", " FM q" };
#else
    static const char *const nome[3] = { " -  ", " SCC", " FM " };
#endif
    uint8_t y = 10 + modo_som + (cpu_r800 ? CASOS : 0);

    linha_n = 0;
    l_texto(cpu_r800 ? "R800" : "Z80 ");
    l_texto(nome[modo_som]);
    l_texto(" ");  l_num(voltaram, 3);
    l_texto("  "); l_ms(p50);
    l_texto(" ");  l_ms(p95);
    l_texto(" ");  l_ms(p99);
    l_texto(" ");  l_ms(maior);
#ifdef GRAVAR
    l_texto(" ");  l_num(porcento(medida[0]), 3);
    l_texto(" ");  l_num(op_max, 5);
    l_mostrar(1, y);
    linha_n = 0;
    l_texto("Gravados ");  l_num(gravados, 1);
    l_texto(" Erros ");    l_num(flash_erros, 1);
    l_texto("  ");
    l_mostrar(2, 21);
#else
    l_texto("  "); l_num(porcento(audio_sem), 3);
    l_texto(" ");  l_num(porcento(medida[0]), 3);
    l_mostrar(2, y);
#endif

    linha_n = 0;
    l_texto("Dados errados ");  l_num(errados, 1);
    l_texto("  ROM ");          l_num(soma_erros, 1);
    l_texto("  Repetidos ");    l_num(repetidos, 1);
    l_texto("  ");
    l_mostrar(2, LINHA);
    linha_n = 0;
    l_texto("Audio: limite ");  l_num(medida[1], 1);
    l_texto(" us, atrasos ");   l_num(atrasos_sem, 1);
    l_texto("/");               l_num(medida[2], 1);
    l_texto("  ");
    l_mostrar(2, LINHA + 1);
    linha_n = 0;
    l_texto("Modulo: falhas "); l_num(medida[3], 1);
    l_texto(" perdas ");        l_num(medida[4], 1);
    l_texto(" envio ");         l_num(medida[5], 1);
    l_texto("  ");
    l_mostrar(2, LINHA + 2);
#ifndef GRAVAR
    numero(12, 21, rodadas);
#endif

    linha_n = 0;
    l_texto(cpu_r800 ? "R800" : "Z80 ");
    l_texto(nome[modo_som]);
    l_texto(" voltaram "); l_num(voltaram, 3);
    l_texto(" ms ");  l_ms(p50);
    l_texto(" ");     l_ms(p95);
    l_texto(" ");     l_ms(p99);
    l_texto(" ");     l_ms(maior);
    l_texto(" audio "); l_num(audio_sem, 1);
    l_texto(","); l_num(medida[0], 1);
    l_texto("/");     l_num(medida[1], 1);
    l_texto(" atrasos "); l_num(atrasos_sem, 1);
    l_texto(","); l_num(medida[2], 1);
    l_texto(" erros "); l_num(errados, 1);
    l_texto(" rom "); l_num(soma_erros, 1);
    l_texto(" mod "); l_num(medida[3], 1);
    l_texto(","); l_num(medida[4], 1);
    l_texto(","); l_num(medida[5], 1);
#ifdef GRAVAR
    l_texto(" grav "); l_num(gravados, 1);
    l_texto(","); l_num(flash_erros, 1);
    l_texto(","); l_num(op_max, 1);
    l_texto("us");
    l_mandar();
    diagnosticar("dep ", 24);
#else
    l_mandar();
#endif
}

// ------------------------------------------------------------------ conexão
static void esperar_estado(uint8_t bit)
{
    while (!(P_ESTADO & bit)) { }
}

static void ligar(const uint8_t *ip)
{
    uint8_t i;
    for (i = 0; i < 4; ++i) P_DADO = ip[i];
    for (; i < 8; ++i) P_DADO = ENDERECO[i];
    comando(CMD_CONECTAR);
    esperar_estado(PAR);
}

// Procura o PC no IP gravado na ROM e, alternadamente, por difusão.
static void procurar(void)
{
    static const uint8_t todos[4] = { 255, 255, 255, 255 };
    uint8_t i, n, difusao = 0;
    uint16_t t0;
    for (;;)
    {
        texto(2, 5, difusao ? "PC: procurando na rede local...    "
                            : "PC: procurando no IP configurado...");
        ligar(difusao ? todos : ENDERECO);
        for (n = 0; n < 4; ++n)
        {
            P_DADO = 'Q';
            P_ESTADO = CMD_ENVIAR;
            t0 = JIFFY;
            while (JIFFY - t0 < 30)
                if (P_ESTADO & HA_BYTE)
                {
                    if (P_DADO == 1 && P_DADO == 'A') goto achou;
                    comando(CMD_LIMPAR);
                }
        }
        difusao ^= 1;
    }
achou:
    medidas();
    for (i = 0; i < 4; ++i) pc_ip[i] = par_ip[i];
    linha_n = 0;
    l_texto("PC: ");
    for (i = 0; i < 4; ++i) { if (i) l_texto("."); l_num(par_ip[i], 1); }
    l_texto("                        ");
    l_mostrar(2, 5);
}

void principal(void)
{
    uint8_t v;

    bios_texto40();
    texto(2, 1, "YAMANOOTO COM REDE: TESTE DO WIFI");
    v = identificar();
    if (v != 2)
    {
        texto(2, 4, v ? "Versao da rede diferente da ROM." : "Portas 5C/5D: NAO ENCONTRADAS");
        return;
    }
    texto(2, 3, "Portas 5C/5D: encontradas");
    turbo = VERSAO >= 3;
    rodadas = soma = soma_erros = 0;
    rodada_id = cpu_r800 = modo_som = 0;
    rom_p = (const uint8_t *)0x4000;
    relogio();
    linha_id = agora_lo;                // não repete números de antes do reset
    rodada_id = (uint8_t)(agora_lo >> 8);

    texto(2, 4, "WiFi: esperando a rede...");
    esperar_estado(WIFI);
    texto(2, 4, "WiFi: pronto             ");
    procurar();

    texto(2, 7, "Ida e volta em ms, 600 pacotes, 60/s");
#ifdef GRAVAR
    gravados = flash_erros = 0;
    flash_copiar();
    diagnosticar("ant ", 23);
    salvo = (uint8_t)linha_id;
    texto(1, 8, "r = de uma vez  q = um pedaco por quadro");
    texto(1, 9, "CPU  Som  vol. med p95 p99 max au% us");
#else
    texto(2, 9, "CPU  Som vol.  med p95 p99 max  audio%");
    texto(2, 21, "Rodadas:");
#endif

    for (;;)
    {
        if (turbo) bios_cpu(cpu_r800);
#ifdef GRAVAR
        som(modo_som < 2 ? '2' : '3');
        texto(2, 22, modo_som & 1 ? "Agora: por quadro " : "Agora: de uma vez ");
#else
        som(modo_som + '1');
        sem_rede();
        texto(2, 22, "Agora: rede LIGADA   ");
        ligar(pc_ip);
#endif
        if (rodada()) { ++rodadas; relatar(); }
        else { som('1'); comando(CMD_LIMPAR); procurar(); continue; }
        if (++modo_som == CASOS)
        {
            modo_som = 0;
            if (turbo) cpu_r800 ^= 1;
#ifdef GRAVAR
            if (rodadas >= CASOS * VOLTAS && !cpu_r800 && (!turbo || rodadas >= 2 * CASOS * VOLTAS))
            {
                som('1');
                texto(2, 22, "TERMINADO. Pode desligar.");
                linha_n = 0;
                l_texto("FIM");
                l_mandar();
                return;
            }
#endif
        }
    }
}
