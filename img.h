#ifndef IMG_H
#define IMG_H
/* Картинки: PNG, JPEG (звичайні й прогресивні), GIF (з анімацією), BMP, WebP, ICO. Великі зменшуються ще під час розпакування. */
#include <stdint.h>

/* Готові пікселі 0xAARRGGBB. Лічильник посилань: ту саму картинку одночасно тримають сторінка і вікно (різні задачі). */
struct bitmap { int refs, w, h, pad; uint32_t px[]; };
struct bitmap *bm_new(int w, int h);                     /* 0 = немає пам'яті */
struct bitmap *bm_ref(struct bitmap *b);
void           bm_unref(struct bitmap *b);
struct bitmap *bm_scale(struct bitmap *b, int w, int h); /* нове посилання; той самий розмір - той самий bitmap */

#define IMG_FRAMES 64
#define IMG_SIDE   16384                                  /* більші картинки не беремося розпаковувати */
struct image {
    int w, h;                                             /* справжній розмір (кадри можуть бути зменшені) */
    int n, truncated;
    struct bitmap *fr[IMG_FRAMES];
    uint16_t delay[IMG_FRAMES];                           /* у сотих секунди */
};
int  img_size(const uint8_t *d, uint32_t n, int *w, int *h);       /* лише розмір із заголовка; 0 = знайомий формат */
int  img_decode(const uint8_t *d, uint32_t n, int ww, int wh, struct image *im);   /* ww x wh - якого розміру досить (0 - справжнього); 0 = ok */
void img_free(struct image *im);
#endif
