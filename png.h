#ifndef PNG_H
#define PNG_H
/* Запис PNG (24 біти, без прозорості) зі справжнім стисненням deflate. Читає PNG img.c. */
#include <stdint.h>
uint8_t *png_encode(const uint32_t *px, int w, int h, uint32_t *len);      /* kmalloc або 0 */
#endif
