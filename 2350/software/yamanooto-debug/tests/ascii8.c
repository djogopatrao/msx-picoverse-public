#include <stdio.h>
#include <string.h>
#include "../pico/ascii8.h"
int main(void)
{
    uint16_t b[4], e[4]; int ruins = 0;
    for (uint32_t a = 0; a < 65536; ++a) for (int v = 0; v < 256; v += 15) {
        for (int i = 0; i < 4; ++i) b[i] = e[i] = 200 + i;
        int r = a >= 0x7800 && a < 0x8000 ? 3 : a >= 0x7000 && a < 0x7800 ? 2 : a >= 0x6800 && a < 0x7000 ? 1 : a >= 0x6000 && a < 0x6800 ? 0 : -1;
        if (r >= 0) e[r] = v % 128;
        ruins += ascii8_write(b, 127, a, v) != (r >= 0) || memcmp(b, e, sizeof b);
    }
    printf("ASCII-8: %d erros\n", ruins); return ruins != 0;
}
