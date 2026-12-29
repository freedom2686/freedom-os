#ifndef WEBP_H
#define WEBP_H
/* WebP: VP8 (з втратами), VP8L (без втрат) і окремий канал прозорості. З анімації - лише перший кадр. */
#include <stdint.h>
int webp_size(const uint8_t *d, uint32_t n, int *w, int *h);      /* 0 = ok */
/* open - дізнались розмір (не 0 - відмова), row - черговий рядок 0xAARRGGBB. 0 = ok */
int webp_decode(const uint8_t *d, uint32_t n, int (*open)(void *u, int w, int h), void (*row)(void *u, const uint32_t *px), void *u);
#endif
