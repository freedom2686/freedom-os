#ifndef LAYOUT_H
#define LAYOUT_H
/* Розкладка: дерево зі стилями -> список готових до малювання елементів (view). Вікно (задача gui) бачить лише
 * view і ніколи - дерево, тож сторінку можна змінювати, поки на екрані лишається попередній кадр. */
#include <stdint.h>
#include "dom.h"
#include "css.h"
#include "img.h"

/* Картинка потрібного розміру з усіма кадрами */
struct anim { int refs, n, total; uint16_t delay[IMG_FRAMES]; struct bitmap *fr[IMG_FRAMES]; };
void anim_unref(struct anim *a);
struct bitmap *anim_at(const struct anim *a, uint32_t ticks);      /* кадр для моменту часу (тік = 0.01 с) */

/* Завантажена картинка сторінки. Тримаємо стиснутий файл, а розпаковуємо лише тоді, коли потрібна копія нового розміру:
 * сторінка з сотнею фотографій інакше зайняла б усю пам'ять. */
struct rimg {
    struct rimg *next;
    char *url;
    int state;                                            /* 0 - ще не завантажена, 1 - є, 2 - помилка */
    int w, h, svg;                                        /* справжній розмір */
    uint8_t *data; uint32_t dn;
    uint32_t sig;                                         /* <svg> у сторінці: з чого намальовано копії */
    struct anim *sc[3]; int sw[3], sh[3], used[3];        /* готові копії */
};
int  rimg_open(struct rimg *r, uint8_t *data, uint32_t n);      /* забирає data (kmalloc) собі; 0 = формат знайомий */
extern size_t web_memory;                                 /* скільки пам'яті може зайняти сторінка разом із картинками (задає вікно браузера) */
struct anim *rimg_scaled(struct rimg *r, int w, int h);   /* нове посилання або 0 */
void rimg_trim(struct rimg *r);                           /* викинути копії, яких остання розкладка не просила */
void rimg_free(struct rimg *r);                           /* пам'ять картинки; сам запис - у пулі */

enum { IT_BOX, IT_TEXT, IT_SHADOW, IT_GRAD, IT_IMG, IT_TILE };
struct ditem {
    int x, y, w, h;
    int cx0, cy0, cx1, cy1;                               /* межі обрізання (overflow: hidden) */
    int kx0, ky0, kx1, ky1, kr;                           /* те саме із заокругленими кутами радіуса kr (0 = немає) */
    uint16_t r[4];                                        /* радіуси кутів: лівий верхній і далі за годинниковою стрілкою */
    struct node *node;                                    /* чия це ділянка; користується лише задача браузера */
    int link, z;                                          /* номер у view.links або -1 */
    uint8_t nohit;                                        /* pointer-events: none - миша бачить те, що під елементом */
    uint8_t kind, deco, alpha, main;                      /* deco: 1 підкреслення, 2 закреслення; main: рамка елемента, до якої дописують тінь і фон */
    uint32_t color, bg;                                   /* 0xAARRGGBB; 0 - прозоро */
    union {
        struct { uint32_t off, len; int w64; int16_t ls, ws; uint16_t size, asc; uint8_t fl; } t;      /* ширина й відступи між літерами та словами - у 1/64 */
        struct { uint32_t c[4]; uint8_t w[4], s[4]; } b;  /* рамка */
        struct { struct anim *a; int ox, oy; uint32_t tint; uint8_t rx, ry; } i;      /* зсув картинки, повторення (IT_TILE), колір маски */
        struct grad g;
        struct shadow s;
    } u;
};
struct view {
    struct ditem *it; uint32_t n, cap;
    char *text; uint32_t tn, tcap;
    char *lpool; uint32_t ln, lcap; uint32_t *links; uint32_t nl, clinks;      /* адреси посилань */
    int refs, w, h, animated, oom;
    uint32_t bg;
    char title[128];
};
struct view *view_ref(struct view *v);
void view_free(struct view *v);                           /* мінус одне посилання */

/* Обчислити стилі й розкласти документ на ширину vw. focus - поле вводу з курсором (або 0). 0 = немає пам'яті */
struct view *layout(struct doc *d, struct css *c, struct pool *tmp, int vw, int vh, const struct node *focus);
const struct ditem *view_hit(const struct view *v, int x, int y);          /* верхній елемент у точці сторінки */
#endif
