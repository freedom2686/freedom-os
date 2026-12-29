#ifndef INFLATE_H
#define INFLATE_H
#include <stdint.h>
/* DEFLATE (RFC 1951). Пише в out не більше max байтів. Повертає скільки отримано; *ok = 1, якщо потік дійшов до кінця. */
uint32_t inflate_raw(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t max, int *ok);
uint32_t inflate_zlib(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t max, int *ok);      /* RFC 1950 (PNG) */
/* gzip (RFC 1952): новий kmalloc-буфер або 0, якщо дані биті */
uint8_t *gunzip(const uint8_t *in, uint32_t n, uint32_t max, uint32_t *len);
#endif
