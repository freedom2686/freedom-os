#ifndef SVG_H
#define SVG_H
/* Векторні картинки SVG: файли (<img>, фон) і теги <svg> просто у сторінці. Без анімації, фільтрів, масок і тексту. */
#include <stdint.h>
#include "dom.h"
#include "css.h"
#include "img.h"

int  svg_size(const uint8_t *d, uint32_t n, int *w, int *h);              /* 0 = це SVG; природний розмір */
struct bitmap *svg_draw(const uint8_t *d, uint32_t n, int w, int h);      /* файл; 0 = помилка */
void svg_box(const struct node *n, int *w, int *h);                       /* те саме для тега */
uint32_t svg_sig(const struct doc *d, const struct node *n);              /* змінюється, коли треба малювати заново */
struct bitmap *svg_node(struct doc *d, struct css *c, struct node *n, int w, int h);      /* n->st має бути обчислений */
#endif
