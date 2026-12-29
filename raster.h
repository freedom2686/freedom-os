#ifndef RASTER_H
#define RASTER_H
/* Згладжена заливка контурів: літери, SVG. Координати - 16.16, вісь y вниз. */
#include <stdint.h>
#define RFX 65536
struct ras { int w, h; int32_t *a; int32_t x, y, sx, sy; };      /* a - накопичені прирости покриття; x, y - перо; sx, sy - початок контуру */
int  ras_init(struct ras *r, int w, int h);              /* 0 = ok */
void ras_free(struct ras *r);
void ras_move(struct ras *r, int32_t x, int32_t y);      /* почати контур (попередній замикається) */
void ras_line(struct ras *r, int32_t x, int32_t y);
void ras_quad(struct ras *r, int32_t cx, int32_t cy, int32_t x, int32_t y);
void ras_cubic(struct ras *r, int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t x, int32_t y);
void ras_close(struct ras *r);
void ras_done(struct ras *r, uint8_t *out, int evenodd);  /* покриття 0..255, w*h; готує r до нового контуру */
uint32_t isqrt32(uint32_t v);
int32_t  isqrt_fx(int64_t v);                             /* корінь із квадрата довжини: (16.16)^2 -> 16.16 */
#endif
