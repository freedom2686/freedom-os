#ifndef TEXT_H
#define TEXT_H
/* Згладжені шрифти TrueType довільного розміру (браузер). Вбудовані Roboto, DejaVu Sans Mono, Fixel і Arsenal, див. fonts/. */
#include <stdint.h>
enum { TF_BOLD = 1, TF_MONO = 2, TF_ITALIC = 4, TF_FIXEL = 8, TF_ARSENAL = 16 };      /* без назви родини - Roboto */
/* Вимірювання: не чіпає екрана, доступне з будь-якої задачі. Ширини - у 1/64 пікселя */
int  txt_adv(int fl, int size, uint32_t cp);
int  txt_width(int fl, int size, const char *s, uint32_t n);
int  txt_has(uint32_t cp);                                /* 1 = є у шрифті */
void txt_metrics(int fl, int size, int *asc, int *desc, int *line);      /* над і під базовою лінією; звичайна висота рядка */
/* Малювання (лише задача, яка малює стільницю): put отримує маску літери */
typedef void (*txt_put)(void *u, int x, int y, int w, int h, const uint8_t *mask);
int  txt_draw(int x, int base, const char *s, uint32_t n, int fl, int size, int spacing, int words, txt_put put, void *u);      /* повертає x після тексту; spacing - між літерами, words - додатково між словами, 1/64 */
void txt_flush(void);                                     /* забути намальовані літери */
#endif
