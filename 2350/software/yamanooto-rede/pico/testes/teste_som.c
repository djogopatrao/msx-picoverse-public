// Compara os emuladores de som alterados com os originais, amostra por amostra.
// Compilado duas vezes; as saídas têm de ser iguais byte a byte.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "emu2413.h"
#include "emu2212.h"
#include "emu2149.h"
int main(void)
{
    srand(7);
    OPLL *o = OPLL_new(3579545, 22050);
    OPLL_setChipType(o, 0); OPLL_reset(o);
    static SCC s; s.clk = 3579545; s.rate = 22050; SCC_set_quality(&s, 1); s.type = SCC_ENHANCED; SCC_reset(&s); s.active = 1;
    static PSG p; PSG_setVolumeMode(&p, 2); p.clk = 3579545 / 2; p.rate = 22050; PSG_setQuality(&p, 1); PSG_reset(&p);
    for (int i = 0; i < 60 * 22050; ++i)
    {
        if (i % 300 == 0)
            for (int k = 0; k < 6; ++k)
            {
                OPLL_writeReg(o, rand() % 0x39, (uint8_t)rand());
                SCC_writeMem(&s, 0x9800 + rand() % 0x90, rand() & 255);
                PSG_writeReg(&p, rand() % 14, rand() & 255);
            }
        int16_t v[3] = { OPLL_calc(o), SCC_calc(&s), PSG_calc(&p) };
        fwrite(v, 1, sizeof v, stdout);
    }
    return 0;
}
