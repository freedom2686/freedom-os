#ifndef CSS_H
#define CSS_H
/* CSS: розбір таблиць стилів, селектори, каскад і обчислені стилі елементів. */
#include <stdint.h>
#include "dom.h"

enum { D_NONE, D_INLINE, D_BLOCK, D_IBLOCK, D_LIST, D_FLEX, D_IFLEX, D_GRID, D_IGRID, D_TABLE, D_ITABLE, D_ROWGROUP, D_ROW, D_CELL, D_CAPTION, D_COL, D_CONTENTS };
enum { AL_LEFT, AL_CENTER, AL_RIGHT, AL_JUSTIFY };
enum { WS_NORMAL, WS_NOWRAP, WS_PRE, WS_PREWRAP, WS_PRELINE };
enum { TT_NONE, TT_UPPER, TT_LOWER, TT_CAP };
enum { LI_NONE, LI_DISC, LI_DECIMAL, LI_ALPHA, LI_UALPHA, LI_ROMAN, LI_UROMAN };
enum { POS_STATIC, POS_REL, POS_ABS, POS_FIXED };
enum { VA_BASE, VA_TOP, VA_MIDDLE, VA_BOTTOM, VA_SUB, VA_SUPER };
enum { J_START, J_CENTER, J_END, J_BETWEEN, J_AROUND, J_EVENLY };
enum { A_AUTO, A_STRETCH, A_START, A_CENTER, A_END };
enum { BGS_AUTO, BGS_COVER, BGS_CONTAIN, BGS_LEN };
enum { FIT_FILL, FIT_CONTAIN, FIT_COVER, FIT_NONE, FIT_DOWN };
enum { PT_COLOR, PT_NONE, PT_URL };                       /* fill і stroke у SVG */

struct len { int set, px, pct; };                         /* set = 0: auto; інакше px + pct/100 відсотків */
static inline int len_px(struct len l, int base, int dflt) { return l.set ? l.px + (int)((int64_t)l.pct * base / 10000) : dflt; }

struct cvar { struct cvar *next; const char *name, *val; };
struct cssurl { struct cssurl *next; char *url; struct rimg *img; };       /* background-image, mask-image */
#define GSTOPS 8
struct grad { uint8_t radial, n, cx, cy; int16_t ang; uint32_t c[GSTOPS]; int16_t pos[GSTOPS]; };      /* pos - у сотих відсотка; cx, cy - центр у відсотках */
struct shadow { int x, y, blur, spread; uint32_t c; };
struct paint { uint32_t c; uint8_t kind; const char *url; };
struct style {
    /* успадковуються */
    uint32_t color;
    int fs, lh;                                           /* розмір шрифту і рядка (0 = звичайний), px */
    uint8_t bold, italic, underline, strike, align, ws, tt, list, hidden, nohit, spacing, collapse, breakw, mono;                               /* mono: родина шрифту - TF_MONO, TF_FIXEL, TF_ARSENAL або 0 */
    int ls;                                               /* letter-spacing, 1/64 px */
    struct cvar *vars;
    struct paint fill, stroke; int strokew; uint8_t evenodd, cap, join, fillop, strokeop;      /* SVG; strokew - у сотих */
    /* ні */
    uint32_t bg;                                          /* 0xAARRGGBB, як і color */
    struct cssurl *bgimg, *mask; uint8_t bgsize, bgrepx, bgrepy; struct len bgx, bgy, bgw, bgh;
    const struct grad *grad; uint8_t gradtop;             /* gradtop: градієнт лежить поверх картинки */
    struct len rad[4]; struct shadow sh[2]; uint8_t nsh, opac, fit, ellip; struct len fitx, fity;
    int ratiow, ratioh, clamp;                            /* aspect-ratio; line-clamp */
    const char *content;                                  /* ::before, ::after */
    const char *anim; uint8_t afill;
    uint32_t stopc; uint8_t stopop;
    uint8_t display, position, flt, clear, clip, clipx, border_box, valign, snug, caption;       /* flt/clear: 1 ліворуч, 2 праворуч, 3 обидва */
    uint8_t column, wrap, justify, aitems, aself, jitems, reverse;
    struct len m[4], p[4], pos[4];                        /* верх, право, низ, ліво */
    int bw[4]; uint32_t bc[4]; uint8_t bs[4], bcset[4];
    struct len w, h, minw, maxw, minh, maxh, basis, tx, ty;
    int grow, shrink, gapx, gapy, order, z, zset, span, rspan;   /* grow/shrink у сотих */
    int gcol, grow1;                                      /* grid-column / grid-row: перша лінія (0 - авто) */
    const char *cols, *rows, *autorows, *areas, *area;    /* grid-template-columns, -rows, grid-auto-rows, grid-template-areas, grid-area */
    int rot;                                              /* transform: rotate(), градуси */
};

struct css;
/* p - пул правил; tmp - пул значень, на які вказують обчислені стилі: його чистять перед повним перерахунком */
struct css *css_new(struct pool *p, struct pool *tmp, int vw, int vh);     /* vw x vh - розмір області перегляду */
void css_add(struct css *c, const char *text, uint32_t n);
void css_compute(struct css *c, struct node *n, const struct style *parent, struct style *out);
int  css_pseudo(struct css *c, struct node *n, int pe, struct style *out);      /* ::before (1), ::after (2) елемента зі стилем n->st; 1 = є вміст */
uint32_t css_rules(const struct css *c);                  /* скільки правил (змінюється, коли додають таблиці) */
struct cssurl *css_urls(struct css *c);
int  css_media(const char *q, int vw, int vh);           /* чи підходить медіазапит (порожній - так) */
int  css_color(const char *s, uint32_t *argb);            /* 1 = це колір */

struct sel;
struct sel *css_sel(struct pool *p, const char *s);       /* список селекторів; 0 = помилка */
int  css_match(const struct sel *l, const struct node *n);
#endif
