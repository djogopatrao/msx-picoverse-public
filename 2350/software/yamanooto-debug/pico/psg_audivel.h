#pragma once
#include <stdbool.h>
#include "emu2149.h"
// Algum canal do PSG está soando? (volume fixo diferente de zero, ou envelope andando). O misturador não conta: com tom
// e ruído desligados o canal fica no nível do volume, e é assim que os jogos tocam amostras e som de 1 bit.
static inline bool __not_in_flash_func(psg_has_audible_channels)(const PSG *psg)
{
    for (uint8_t channel = 0; channel < 3; channel++)
    {
        uint8_t volume = psg->reg[8 + channel] & 0x1Fu;
        if ((volume & 0x10u) != 0u ? psg->env_freq != 0u : volume != 0u)
            return true;
    }
    return false;
}
