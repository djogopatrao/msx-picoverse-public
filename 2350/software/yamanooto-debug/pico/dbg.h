// dbg.h - depurador do MSX pelo cartucho.
//
// O núcleo 0 chama dbg_read() e dbg_write() em cada acesso do MSX ao jogo; o núcleo 1
// chama dbg_service(), que conversa com o PC por linhas de texto. Não usa o SDK, para
// poder ser testado no PC.
//
// Parada: na leitura de um endereço X com breakpoint, o Pico serve "JP X". Se o Z80
// voltar a ler X em seguida, X foi executado, e não lido como dado; então vem "JP
// monitor". Uma interrupção no meio só faz a sequência recomeçar mais tarde.
//
// Quem inclui define antes:
//   DBG_BANK(a)             banco de 8 KB da ROM visível no endereço a
//   DBG_GAME_READ(a), DBG_GAME_WRITE(a, v)
//   DBG_PEEK(a)             leitura da ROM sem efeitos, usada pelo núcleo 1
//   DBG_GET(), DBG_PUT(c)   canal com o PC: byte ou -1; false se não coube
//   DBG_NOW()               microssegundos
//   DBG_FLASH(i)            const uint8_t *: página i (256 bytes) da área do depurador
//   DBG_FLASH_PROGRAM(i, p) grava a página i, sem apagar; núcleo 0; false se falhou
#ifndef DBG_H
#define DBG_H

#include <stdbool.h>
#include <stdint.h>

#ifndef DBG_IN_RAM
#define DBG_IN_RAM(name) name
#endif
#ifndef DBG_TABELA
#define DBG_TABELA(name) name
#endif
#ifndef DBG_BARRIER
#define DBG_BARRIER() __sync_synchronize()
#endif
#include "monitor.h"

#define DBG_VERSION      2u
#define DBG_MAX_BP       32u
#define DBG_ANY_BANK     0xFFFFu
#define DBG_FIRST        0x4000u
#define DBG_LAST         0xBFFDu      // o JP ocupa 3 bytes
#define DBG_WINDOW       0x3C00u      // dentro da página de 16 KB
#define DBG_WINDOW_SIZE  0x300u
#define DBG_TIMEOUT_US   300000u
#define DBG_REREAD_US    2u           // releitura do R800 numa instrução que sai do cartucho; ver dbg_leaves
#define DBG_MAGIC        0x47424456u
#define DBG_FLASH_PAGES  256u         // o UF2 traz a área apagada; cada A gasta uma página

// Variáveis na janela; ver monitor.s
enum { V_CMD = 0x180, V_STATUS = 0x181, V_ADDR = 0x182, V_LEN = 0x184, V_PORT = 0x186,
       V_REGS = 0x190, V_IFF = 0x1A6, V_BUF = 0x200, DBG_REGS = 24 };
enum { CMD_READ = 1, CMD_WRITE, CMD_IN, CMD_OUT, CMD_GO };

// Estado do núcleo 0. De LOOP1 a JUMP2: próximo byte esperado da sequência.
enum { DBG_RUN, DBG_LOOP1, DBG_LOOP2, DBG_AGAIN, DBG_JUMP1, DBG_JUMP2, DBG_ENTER, DBG_MONITOR };

typedef struct { uint16_t addr, bank; } dbg_bp_t;

// O reset do MSX também reinicia o Pico, e a RAM se perde. Para parar no INIT da ROM, o
// pedido A grava a lista na flash; ela vale só para a partida seguinte.
typedef struct {
    uint32_t magic, count, check;
    dbg_bp_t bp[DBG_MAX_BP];
} dbg_saved_t;

typedef union {
    uint8_t byte[256];
    struct { dbg_saved_t list; uint32_t free[28], used; } s;   // used: 0 depois da partida
} dbg_page_t;
_Static_assert(sizeof(dbg_page_t) == 256u, "uma página da flash");
enum { DBG_FLASH_IDLE, DBG_FLASH_ARM, DBG_FLASH_USED };        // pedidos ao núcleo 0

typedef struct {
    volatile uint8_t state;           // só o núcleo 0 escreve
    volatile uint8_t status;          // aviso do monitor; o núcleo 1 zera
    volatile bool skip;               // passa uma vez pelo breakpoint em skip_addr
    volatile uint16_t skip_addr;
    bool passed;                      // só do núcleo 0: acabou de passar por skip_addr, em pass_t
    uint8_t pass_op;
    uint32_t pass_t;
    volatile uint32_t rereads, reread_max;   // quantas, e o maior intervalo em us
    uint16_t pc;                      // endereço da parada
    volatile uint32_t map[1024];      // um bit por endereço, de 0x4000 a 0xBFFF
    volatile uint32_t data_hits;      // dados lidos num breakpoint: byte errado ao jogo
    volatile uint32_t retries;        // sequências cortadas, quase sempre por interrupção
    volatile uint32_t stops;
    volatile uint8_t mon[DBG_WINDOW_SIZE];

    // PUSH AF do monitor quando o SP do jogo aponta para o cartucho, como em tabelas
    // lidas com POP: a escrita não chega ao mapper e é devolvida na leitura.
    bool halt;                        // leituras repetidas do endereço após um HALT
    bool going;                       // o monitor recebeu CMD_GO
    bool entering;                    // até o monitor avisar que parou
    uint8_t push_wait, push_n;
    uint16_t push_a[2];
    uint8_t push_v[2];

    volatile uint8_t flash_req;       // DBG_FLASH_*; o núcleo 0 zera ao terminar
    volatile bool flash_ok;
    dbg_page_t page;
    uint32_t used_page;               // página lida na partida, a marcar como usada

    // Só do núcleo 1, exceto a lista, que o núcleo 0 lê
    bool used_pending, arming;
    dbg_saved_t saved;
    char line[560], out[560];
    uint32_t line_n, out_n, out_i;
    bool line_bad;
    uint8_t pending;                  // CMD_* à espera do Z80
    uint16_t pending_addr, pending_n;
    uint32_t pending_t, go_stops;
} dbg_t;

static inline bool DBG_IN_RAM(dbg_bit)(const dbg_t *d, uint16_t a)
{
    uint32_t i = (uint32_t)a - DBG_FIRST;
    return i < 0x8000u && (d->map[i >> 5] >> (i & 31u) & 1u);
}

// ------------------------------------------------------------------ núcleo 0
static inline uint16_t DBG_IN_RAM(dbg_window)(const dbg_t *d)
{
    return (uint16_t)((d->pc & 0xC000u) | DBG_WINDOW);
}

static bool DBG_IN_RAM(dbg_match)(dbg_t *d, uint16_t a)
{
    const dbg_saved_t *s = &d->saved;
    uint32_t n = s->count, bank = DBG_BANK(a);
    for (uint32_t i = 0; i < n && i < DBG_MAX_BP; ++i)
        if (s->bp[i].addr == a && (s->bp[i].bank == DBG_ANY_BANK || s->bp[i].bank == bank))
            return true;
    return false;
}

// Instrução de 1 byte que pode sair do cartucho: RET, RET cc, RST e JP (HL). Chamada em
// laço pela RAM, é lida várias vezes seguidas sem outra leitura do cartucho no meio.
static inline bool DBG_IN_RAM(dbg_leaves)(uint8_t op)
{
    return op == 0xC9u || op == 0xE9u || (op & 0xC7u) == 0xC0u || (op & 0xC7u) == 0xC7u;
}

static uint8_t DBG_IN_RAM(dbg_read_run)(dbg_t *d, uint16_t a)
{
    d->state = DBG_RUN;
    if (d->passed)
    {
        // O R800 às vezes lê duas vezes o 1º byte depois de um salto. Se a instrução tivesse
        // sido executada, a leitura seguinte seria a do byte seguinte.
        uint32_t t = (uint32_t)(DBG_NOW() - d->pass_t);
        if (a == d->skip_addr && (!dbg_leaves(d->pass_op) || t <= DBG_REREAD_US))
        {
            ++d->rereads;
            if (t > d->reread_max)
                d->reread_max = t;
            return DBG_GAME_READ(a);
        }
        d->passed = false;
    }
    if (d->skip && a == d->skip_addr)
    {
        d->skip = false;
        d->passed = true;
        d->pass_t = DBG_NOW();
        d->pass_op = DBG_GAME_READ(a);
        return d->pass_op;
    }
    else if (dbg_bit(d, a) && dbg_match(d, a))
    {
        d->pc = a;
        d->state = DBG_LOOP1;
        d->halt = false;
        return 0xC3u;
    }
    return DBG_GAME_READ(a);
}

static uint8_t DBG_IN_RAM(dbg_read_special)(dbg_t *d, uint16_t a)
{
    uint16_t x = d->pc, w = dbg_window(d), off = (uint16_t)(a - w);
    switch (d->state)
    {
    case DBG_LOOP1:
        if (a == x)                   // em HALT, o Z80 lê o endereço seguinte e descarta
        {
            d->halt = true;
            return 0xC3u;
        }
        if (d->halt && a != (uint16_t)(x + 1u))
            return dbg_read_run(d, a);
        if (a != (uint16_t)(x + 1u)) break;
        d->state = DBG_LOOP2;
        return (uint8_t)x;
    case DBG_LOOP2:
        if (a != (uint16_t)(x + 2u)) break;
        d->state = DBG_AGAIN;
        return (uint8_t)(x >> 8);
    case DBG_AGAIN:
        if (a != x)
        {
            ++d->retries;             // interrupção, ou cópia de um bloco da ROM
            return dbg_read_run(d, a);
        }
        d->state = DBG_JUMP1;
        return 0xC3u;
    case DBG_JUMP1:
        if (a == x)                   // releitura do R800
            return 0xC3u;
        if (a != (uint16_t)(x + 1u)) break;
        d->state = DBG_JUMP2;
        return (uint8_t)w;
    case DBG_JUMP2:
        if (a != (uint16_t)(x + 2u)) break;
        for (uint32_t i = 0; i < 0x180u; ++i)
            d->mon[i] = mon_codigo[x >> 15][i];
        d->mon[V_CMD] = 0u;
        d->entering = true;
        d->push_wait = d->push_n = 0u;
        d->state = DBG_ENTER;
        return (uint8_t)(w >> 8);
    case DBG_ENTER:                   // uma interrupção ainda pode rodar código do jogo
        d->push_wait = off == MON_PUSH ? 2u : 0u;
        if (off > MON_DI)
            return DBG_GAME_READ(a);
        if (off == MON_DI)
            d->state = DBG_MONITOR;
        return d->mon[off];
    case DBG_MONITOR:
        if (off >= DBG_WINDOW_SIZE)
        {
            if (d->entering)
                for (uint32_t i = 0; i < d->push_n; ++i)
                    if (d->push_a[i] == a)
                        return d->push_v[i];
            return DBG_GAME_READ(a);
        }
        uint8_t v = d->mon[off];
        if (off == V_CMD && v != 0u)
        {
            DBG_BARRIER();            // os parâmetros antes da ordem
            d->mon[V_CMD] = 0u;
            d->going = v == CMD_GO;
        }
        else if (off == MON_FIM && d->going)
        {
            d->going = false;
            d->skip_addr = (uint16_t)(d->mon[MON_PC] | d->mon[MON_FIM] << 8);
            d->skip = true;
            d->state = DBG_RUN;
        }
        return v;
    }
    ++d->data_hits;
    return dbg_read_run(d, a);
}

static inline uint8_t DBG_IN_RAM(dbg_read)(dbg_t *d, uint16_t a)
{
    if (d->state == DBG_RUN && !d->skip && !d->passed && !dbg_bit(d, a))
        return DBG_GAME_READ(a);
    if (d->state == DBG_RUN)
        return dbg_read_run(d, a);
    return dbg_read_special(d, a);
}

static inline void DBG_IN_RAM(dbg_write)(dbg_t *d, uint16_t a, uint8_t v)
{
    if (d->state >= DBG_ENTER)
    {
        uint16_t off = (uint16_t)(a - dbg_window(d));
        if (off >= V_CMD && off < DBG_WINDOW_SIZE)
        {
            d->mon[off] = v;
            if (off == V_STATUS)
            {
                if (v == 1u)
                {
                    ++d->stops;
                    d->entering = false;
                }
                DBG_BARRIER();        // os dados antes do aviso
                d->status = v;
            }
            return;
        }
        if (d->push_wait)
        {
            --d->push_wait;
            d->push_a[d->push_n] = a;
            d->push_v[d->push_n++] = v;
            return;
        }
        if (d->state == DBG_MONITOR && d->entering)
            return;                   // o monitor repondo o que havia abaixo do SP
    }
    DBG_GAME_WRITE(a, v);
}

// ------------------------------------------------------------------ núcleo 1
static uint32_t dbg_sum(const dbg_saved_t *s)
{
    uint32_t c = 0x1505u ^ s->count;
    for (uint32_t i = 0; i < DBG_MAX_BP; ++i)
        c = c * 33u ^ (s->bp[i].addr | (uint32_t)s->bp[i].bank << 16);
    return c;
}

static void dbg_set_bit(dbg_t *d, uint16_t a, bool on)
{
    uint32_t i = (uint32_t)a - DBG_FIRST, m = 1u << (i & 31u);
    d->map[i >> 5] = on ? d->map[i >> 5] | m : d->map[i >> 5] & ~m;
}

static bool dbg_blank(uint32_t page)
{
    const uint8_t *p = DBG_FLASH(page);
    for (uint32_t i = 0; i < 256u; ++i)
        if (p[i] != 0xFFu)
            return false;
    return true;
}

static uint32_t dbg_first_blank(void)
{
    uint32_t i = 0u;
    while (i < DBG_FLASH_PAGES && !dbg_blank(i))
        ++i;
    return i;
}

// Antes de ligar o barramento, com d zerado.
static void dbg_init(dbg_t *d)
{
    dbg_saved_t *s = &d->saved;
    d->state = DBG_RUN;
    uint32_t n = dbg_first_blank();
    if (n != 0u)
    {
        const uint8_t *p = DBG_FLASH(n - 1u);
        for (uint32_t i = 0; i < 256u; ++i)
            d->page.byte[i] = p[i];
        const dbg_saved_t *f = &d->page.s.list;
        if (f->magic == DBG_MAGIC && f->count <= DBG_MAX_BP && f->check == dbg_sum(f) &&
            d->page.s.used == 0xFFFFFFFFu)
        {
            *s = *f;
            d->used_page = n - 1u;
            d->used_pending = true;
        }
    }
    s->magic = DBG_MAGIC;
    s->check = dbg_sum(s);
    for (uint32_t i = 0; i < s->count; ++i)
        if (s->bp[i].addr >= DBG_FIRST && s->bp[i].addr <= DBG_LAST)
            dbg_set_bit(d, s->bp[i].addr, true);
}

// Núcleo 0, fora de um ciclo do MSX: a gravação leva cerca de 1 ms, com o Z80 em /WAIT.
static void dbg_flash_task(dbg_t *d)
{
    uint32_t n = d->flash_req == DBG_FLASH_ARM ? dbg_first_blank() : d->used_page;
    DBG_BARRIER();
    d->flash_ok = n < DBG_FLASH_PAGES && DBG_FLASH_PROGRAM(n, d->page.byte);
    DBG_BARRIER();
    d->flash_req = DBG_FLASH_IDLE;
}

static void DBG_IN_RAM(dbg_flash_ask)(dbg_t *d, uint8_t req)
{
    for (uint32_t i = 0; i < 256u; ++i)
        d->page.byte[i] = 0xFFu;
    if (req == DBG_FLASH_ARM)
        d->page.s.list = d->saved;
    else
        d->page.s.used = 0u;
    DBG_BARRIER();
    d->flash_req = req;
}

static bool DBG_IN_RAM(dbg_bp_add)(dbg_t *d, uint16_t a, uint16_t bank)
{
    dbg_saved_t *s = &d->saved;
    for (uint32_t i = 0; i < s->count; ++i)
        if (s->bp[i].addr == a && s->bp[i].bank == bank)
            return true;
    if (s->count == DBG_MAX_BP)
        return false;
    s->bp[s->count] = (dbg_bp_t){ a, bank };
    DBG_BARRIER();
    ++s->count;
    s->check = dbg_sum(s);
    DBG_BARRIER();
    dbg_set_bit(d, a, true);
    return true;
}

static bool DBG_IN_RAM(dbg_bp_del)(dbg_t *d, uint16_t a, uint16_t bank)
{
    dbg_saved_t *s = &d->saved;
    bool found = false, other = false;
    dbg_set_bit(d, a, false);         // desliga enquanto a lista muda
    DBG_BARRIER();
    for (uint32_t i = 0; i < s->count;)
        if (s->bp[i].addr == a && s->bp[i].bank == bank)
        {
            s->bp[i] = s->bp[--s->count];
            s->bp[s->count] = (dbg_bp_t){ 0u, 0u };
            found = true;
        }
        else
            other |= s->bp[i++].addr == a;
    s->check = dbg_sum(s);
    DBG_BARRIER();
    dbg_set_bit(d, a, other);
    return found;
}

static bool DBG_IN_RAM(dbg_stopped)(const dbg_t *d)
{
    return d->state == DBG_MONITOR && d->status != 0u;
}

static void DBG_IN_RAM(dbg_text)(dbg_t *d, const char *s)
{
    while (*s)
        d->out[d->out_n++] = *s++;
}

static void DBG_IN_RAM(dbg_hex)(dbg_t *d, uint32_t v, uint32_t digits)
{
    while (digits--)
        d->out[d->out_n++] = "0123456789ABCDEF"[v >> digits * 4u & 15u];
}

// Lê um número hexadecimal de até max dígitos, depois de espaços.
static bool DBG_IN_RAM(dbg_arg)(const char **p, uint32_t max, uint32_t *v)
{
    while (**p == ' ')
        ++*p;
    uint32_t n = 0u;
    for (*v = 0u; n < max; ++n, ++*p)
    {
        char c = **p;
        uint32_t x = c >= '0' && c <= '9' ? (uint32_t)(c - '0') :
                     c >= 'A' && c <= 'F' ? (uint32_t)(c - 'A') + 10u :
                     c >= 'a' && c <= 'f' ? (uint32_t)(c - 'a') + 10u : 16u;
        if (x == 16u)
            break;
        *v = *v << 4 | x;
    }
    return n != 0u;
}

// Um byte: sempre dois dígitos.
static bool DBG_IN_RAM(dbg_byte)(const char **p, uint32_t *v)
{
    while (**p == ' ')
        ++*p;
    const char *q = *p;
    return dbg_arg(p, 2, v) && *p - q == 2;
}

static void DBG_IN_RAM(dbg_order)(dbg_t *d, uint8_t cmd, uint32_t addr, uint32_t n)
{
    uint32_t v = cmd == CMD_IN || cmd == CMD_OUT ? V_PORT : V_ADDR;
    d->mon[v] = (uint8_t)addr;
    d->mon[v + 1u] = (uint8_t)(addr >> 8);
    d->mon[V_LEN] = (uint8_t)n;
    d->mon[V_LEN + 1u] = (uint8_t)(n >> 8);
    d->pending = cmd;
    d->pending_addr = (uint16_t)addr;
    d->pending_n = (uint16_t)n;
    d->pending_t = DBG_NOW();
    d->status = 0u;
    DBG_BARRIER();
    d->mon[V_CMD] = cmd;
}

// Executa uma linha. Resposta: "+dados" ou "-motivo". Ver PROTOCOLO.md.
static void DBG_IN_RAM(dbg_line)(dbg_t *d, const char *p)
{
    char c = *p++;
    uint32_t a, b, n;
    bool stopped = dbg_stopped(d);
    switch (c)
    {
    case 'V':
        dbg_text(d, "+PVDBG ");
        dbg_hex(d, DBG_VERSION, 2);
        if (dbg_arg(&p, 8, &a))       // devolvido, para o PC achar o ponto da conversa
        {
            dbg_text(d, " ");
            dbg_hex(d, a, 8);
        }
        return;
    case '?':
        dbg_text(d, stopped ? "+S " : "+R ");
        dbg_hex(d, stopped ? d->pc : 0u, 4);
        d->out[d->out_n++] = ' ';
        dbg_hex(d, d->stops, 8);
        d->out[d->out_n++] = ' ';
        dbg_hex(d, d->data_hits, 8);
        d->out[d->out_n++] = ' ';
        dbg_hex(d, d->retries, 8);
        return;
    case 'A':
        d->arming = true;             // resposta em dbg_service, depois de gravar
        dbg_flash_ask(d, DBG_FLASH_ARM);
        return;
    case 'R':
        dbg_text(d, "+");
        dbg_hex(d, d->rereads, 8);
        dbg_text(d, " ");
        dbg_hex(d, d->reread_max, 8);
        return;
#ifdef DBG_SOM_TOTAL
    case 'S':                         // S n: total de sons e o registro n (ouvido.h)
        if (!dbg_arg(&p, 2, &a))
            a = 0u;
        dbg_text(d, "+");
        dbg_hex(d, DBG_SOM_TOTAL, 8);
        for (uint32_t i = 0; i < DBG_SOM_PALAVRAS; ++i)
        {
            dbg_text(d, " ");
            dbg_hex(d, DBG_SOM(a, i), 8);
        }
        return;
#endif
    case 'K':
        dbg_text(d, "+");
        for (uint32_t i = 0x4000u; i < 0xC000u; i += 0x2000u)
            dbg_hex(d, DBG_BANK((uint16_t)i), 4);
        return;
    case 'L':
        dbg_text(d, "+");
        for (uint32_t i = 0; i < d->saved.count; ++i)
        {
            dbg_hex(d, d->saved.bp[i].addr, 4);
            dbg_hex(d, d->saved.bp[i].bank, 4);
        }
        return;
    case 'B':
    case 'D':
        if (!dbg_arg(&p, 4, &a) || a < DBG_FIRST || a > DBG_LAST || (a >= 0x7FFAu && a < 0x8000u))
            return dbg_text(d, "-endereco");
        if (!dbg_arg(&p, 4, &b))
            b = DBG_ANY_BANK;
        if (c == 'B' ? dbg_bp_add(d, (uint16_t)a, (uint16_t)b) : dbg_bp_del(d, (uint16_t)a, (uint16_t)b))
            return dbg_text(d, "+");
        return dbg_text(d, c == 'B' ? "-cheio" : "-nao existe");
    default:
        break;
    }
    if (c == 0 || c < 'C' || (c != 'G' && c != 'W' && c != 'C' && c != 'M' && c != 'm' && c != 'I' && c != 'O'))
        return dbg_text(d, "-comando");
    if (!stopped)
        return dbg_text(d, "-rodando");
    switch (c)
    {
    case 'G':
        dbg_text(d, "+");
        dbg_hex(d, d->pc, 4);
        for (uint32_t i = 0; i < DBG_REGS; ++i)
            dbg_hex(d, d->mon[V_REGS + i], 2);
        return;
    case 'W':
    {
        uint8_t r[DBG_REGS];
        if (!dbg_arg(&p, 4, &a))
            return dbg_text(d, "-parametro");
        for (uint32_t i = 0; i < DBG_REGS; ++i)
        {
            if (!dbg_byte(&p, &n))
                return dbg_text(d, "-parametro");
            r[i] = (uint8_t)n;
        }
        // O novo PC tem de ficar na mesma página: a janela do monitor depende dele.
        if ((a ^ d->pc) & 0xC000u)
            return dbg_text(d, "-pagina");
        d->pc = (uint16_t)a;
        for (uint32_t i = 0; i < DBG_REGS; ++i)
            d->mon[V_REGS + i] = r[i];
        return dbg_text(d, "+");
    }
    case 'C':
        d->mon[MON_EI] = d->mon[V_IFF] & 0x04u ? 0xFBu : 0x00u;
        d->mon[MON_PC] = (uint8_t)d->pc;
        d->mon[MON_FIM] = (uint8_t)(d->pc >> 8);
        d->go_stops = d->stops;
        dbg_order(d, CMD_GO, 0u, 0u);
        return;
    case 'M':
    case 'I':
        if (!dbg_arg(&p, 4, &a) || !dbg_arg(&p, 4, &n) || n == 0u || n > 256u)
            return dbg_text(d, "-parametro");
        dbg_order(d, c == 'M' ? CMD_READ : CMD_IN, a, n);
        return;
    default:                          // m, O
        if (!dbg_arg(&p, 4, &a) || *p != ' ')
            return dbg_text(d, "-parametro");
        for (n = 0u; n < 256u && dbg_byte(&p, &b); ++n)
            d->mon[V_BUF + n] = (uint8_t)b;
        if (n == 0u || *p != 0)
            return dbg_text(d, "-parametro");
        b = dbg_window(d);
        if (c == 'm' && (a + n > 0x10000u || (a < b + DBG_WINDOW_SIZE && a + n > b)))
            return dbg_text(d, "-janela do monitor");
        dbg_order(d, c == 'm' ? CMD_WRITE : CMD_OUT, a, n);
        return;
    }
}

static void DBG_IN_RAM(dbg_finish)(dbg_t *d)
{
    bool go = d->pending == CMD_GO;
    if (go ? d->state != DBG_MONITOR || d->stops != d->go_stops : d->status == 2u)
    {
        DBG_BARRIER();
        dbg_text(d, "+");
        if (d->pending == CMD_READ || d->pending == CMD_IN)
            for (uint32_t i = 0; i < d->pending_n; ++i)
            {
                // Sob a janela do monitor, o que vale é a ROM do jogo
                uint16_t a = (uint16_t)(d->pending_addr + i);
                bool covered = d->pending == CMD_READ && (uint16_t)(a - dbg_window(d)) < DBG_WINDOW_SIZE;
                dbg_hex(d, covered ? DBG_PEEK(a) : d->mon[V_BUF + i], 2);
            }
    }
    else if (DBG_NOW() - d->pending_t > DBG_TIMEOUT_US)
        dbg_text(d, "-sem resposta do Z80");
    else
        return;
    d->pending = 0u;
    d->out[d->out_n++] = '\n';
}

// Um passo curto; chamar sempre.
static void DBG_IN_RAM(dbg_service)(dbg_t *d)
{
    while (d->out_i < d->out_n && DBG_PUT(d->out[d->out_i]))
        ++d->out_i;
    if (d->out_i < d->out_n)
        return;
    d->out_i = d->out_n = 0u;
    if (d->flash_req != DBG_FLASH_IDLE)
        return;
    if (d->used_pending)
    {
        d->used_pending = false;
        return dbg_flash_ask(d, DBG_FLASH_USED);
    }
    if (d->arming)
    {
        DBG_BARRIER();
        d->arming = false;
        dbg_text(d, d->flash_ok ? "+\n" : "-sem espaco na flash; regrave o UF2\n");
        return;
    }
    if (d->pending)
        return dbg_finish(d);
    for (uint32_t k = 0; k < 64u; ++k)
    {
        int c = DBG_GET();
        if (c < 0)
            return;
        if (c != '\n' && c != '\r')
        {
            if (d->line_n < sizeof d->line - 1u)
                d->line[d->line_n++] = (char)c;
            else
                d->line_bad = true;
            continue;
        }
        if (d->line_n == 0u)
            continue;
        d->line[d->line_n] = 0;
        if (d->line_bad)
            dbg_text(d, "-linha longa");
        else
            dbg_line(d, d->line);
        d->line_n = 0u;
        d->line_bad = false;
        if (!d->pending && !d->arming)
            d->out[d->out_n++] = '\n';
        return;
    }
}

#endif // DBG_H
