#ifndef FONT_H
#define FONT_H
#include <stdint.h>
#define FONT_COUNT 181
extern const uint16_t font_cps[FONT_COUNT];      /* відсортовані кодові точки Unicode */
extern const uint8_t font_bits[FONT_COUNT][16];  /* 16 рядків по 8 пікселів (старший біт - зліва) */
#endif
