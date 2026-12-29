#ifndef PAINT_H
#define PAINT_H
/* Малювання готового кадру сторінки (view) у масив пікселів: вікно браузера, а на хості - tests і знімки сторінок. */
#include <stdint.h>
#include "layout.h"

struct surf { uint32_t *px; int w; int x0, y0, x1, y1; };      /* 0x00RRGGBB, w - пікселів у рядку; межі малювання */
/* (ox, oy) - де на поверхні лівий верхній кут сторінки; hover - номер посилання під мишею; ticks - час для анімацій */
void view_paint(const struct surf *s, const struct view *v, int ox, int oy, int hover, uint32_t ticks);
int  paint_text(const struct surf *s, int x, int base, const char *t, uint32_t n, int fl, int size, uint32_t rgb);      /* повертає x після тексту */
void paint_round(const struct surf *s, int x, int y, int w, int h, int r, uint32_t argb);
void paint_shadow(const struct surf *s, int x, int y, int w, int h, int r, int dy, int blur, uint32_t argb);
#endif
