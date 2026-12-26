// Partes comuns às ROMs de teste: portas, BIOS, texto e som.

// O SDCC do MSXgl vem sem as bibliotecas padrão.
typedef unsigned char uint8_t;
typedef unsigned int uint16_t;

__sfr __at(0x5C) P_ESTADO;
__sfr __at(0x5D) P_DADO;
__sfr __at(0xA0) PSG_REG;
__sfr __at(0xA1) PSG_ESCR;
__sfr __at(0xA2) PSG_LER;
__sfr __at(0xA8) PPI_SLOT;
__sfr __at(0x7C) FM_REG;
__sfr __at(0x7D) FM_DADO;

#define CMD_IDENTIFICAR 1
#define CMD_LIMPAR      2
#define CMD_DIAGNOSTICO 3
#define CMD_CONECTAR    4
#define CMD_ENVIAR      5
#define CMD_DESCONECTAR 6
#define CMD_ECO         7
#define CMD_MEDIDAS     8
#define CMD_RELOGIO     9

#define HA_BYTE  0x01
#define CABE     0x02
#define PAR      0x04
#define WIFI     0x08
#define ERRO     0x10
#define OCUPADO  0x20

#define JIFFY    (*(volatile uint16_t *)0xFC9E)
#define VERSAO   (*(const uint8_t *)0x002D)
#define SOMA_ROM (*(const uint16_t *)0x7F00)    // preenchida por montar.py
#define FIM_SOMA 0x7F00

void bios_chput(char c);
void bios_posicao(uint8_t x, uint8_t y);
void bios_texto40(void);
uint8_t bios_tecla(void);
void bios_cpu(uint8_t modo);
void bloco_enviar(const uint8_t *p);
void bloco_receber(uint8_t *p);
void principal(void);

static void texto(uint8_t x, uint8_t y, const char *s)
{
    bios_posicao(x, y);
    while (*s) bios_chput(*s++);
}

static void numero(uint8_t x, uint8_t y, uint16_t n)
{
    // Sem divisão: o SDCC do MSXgl não traz essa rotina.
    static const uint16_t casa[5] = { 10000, 1000, 100, 10, 1 };
    char b[6];
    uint8_t i;
    for (i = 0; i < 5; ++i)
    {
        b[i] = '0';
        while (n >= casa[i]) { n -= casa[i]; ++b[i]; }
    }
    b[5] = 0;
    texto(x, y, b);
}

// Espera um bit do estado; 0 se demorar demais.
static uint8_t esperar(uint8_t bit)
{
    uint16_t n = 20000;
    do { if (P_ESTADO & bit) return 1; } while (--n);
    return 0;
}

// Comando que o núcleo 1 do Pico precisa atender.
static void comando(uint8_t c)
{
    uint16_t n = 20000;
    P_ESTADO = c;
    while ((P_ESTADO & OCUPADO) && --n) { }
}

// ------------------------------------------------------------------ som
static void fm(uint8_t r, uint8_t v)
{
    uint8_t i;
    FM_REG = r;
    for (i = 0; i < 4; ++i) __asm__("nop");
    FM_DADO = v;
    for (i = 0; i < 20; ++i) __asm__("nop");
}

static void som(uint8_t modo)
{
    volatile uint8_t *scc = (volatile uint8_t *)0x9800;
    uint8_t i;
    *(volatile uint8_t *)0x9000 = 0x3F;         // mostra o SCC na página 2
    scc[0x8F] = 0;
    for (i = 0; i < 9; ++i) fm(0x20 + i, 0);
    if (modo == '2')
    {
        // Acorde nos 5 canais, onda triangular
        static const uint16_t tom[5] = { 427, 339, 284, 213, 169 };
        for (i = 0; i < 128; ++i)
        {
            uint8_t f = i & 31;
            scc[i] = (uint8_t)((f < 16 ? f : 31 - f) * 12 - 90);
        }
        for (i = 0; i < 5; ++i)
        {
            scc[0x80 + i * 2] = (uint8_t)tom[i];
            scc[0x81 + i * 2] = (uint8_t)(tom[i] >> 8);
            scc[0x8A + i] = 9;
        }
        scc[0x8F] = 0x1F;
    }
    else if (modo == '3')
    {
        // Acorde nos 9 canais: o caso mais pesado para o núcleo 1 do Pico
        static const uint8_t nota[9] = { 172, 217, 1, 172, 217, 1, 172, 217, 1 };
        static const uint8_t oitava[9] = { 6, 6, 6, 8, 8, 8, 10, 10, 10 };   // já deslocada
        static const uint8_t alto[9] = { 0, 0, 1, 0, 0, 1, 0, 0, 1 };
        fm(0x0E, 0);
        for (i = 0; i < 9; ++i)
        {
            fm(0x10 + i, nota[i]);
            fm(0x30 + i, 0x84);                 // órgão, som sustentado
            fm(0x20 + i, (uint8_t)(0x30 | oitava[i] | alto[i]));
        }
    }
    *(volatile uint8_t *)0x9000 = 2;
}

static uint8_t identificar(void)
{
    uint8_t v[4], i;
    P_ESTADO = 1;
    for (i = 0; i < 4; ++i) v[i] = P_DADO;
    return v[0] == 'P' && v[1] == 'V' && v[2] == 'N' ? v[3] : 0;
}

