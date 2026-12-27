// Mapper ASCII-8: quatro bancos de 8 KB em 4000h, 6000h, 8000h e A000h; os registradores
// ficam em 6000h, 6800h, 7000h e 7800h, 2 KB cada um. Tudo em zero ao ligar.
#ifndef ASCII8_H
#define ASCII8_H
#include <stdbool.h>
#include <stdint.h>

// Verdadeiro se a escrita troca um banco. mascara: bancos da ROM - 1 (potência de 2).
static inline bool ascii8_write(uint16_t banks[4], uint32_t mask, uint16_t addr, uint8_t data)
{
    if ((addr & 0xE000u) != 0x6000u)
        return false;
    banks[(addr >> 11) & 3u] = (uint16_t)(data & mask);
    return true;
}
#endif
