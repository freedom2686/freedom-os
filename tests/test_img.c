/* Декодери картинок і gzip: порівняння з еталонними пікселями та пошкоджені файли. make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../img.h"
#include "../inflate.h"
#include "../png.h"
#include "imgs_gen.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
void *kmalloc(uint32_t n) { return malloc(n); }
void kfree(void *p) { free(p); }
#define N (sizeof imgs / sizeof imgs[0])

static void good(void) {
    for (uint32_t i = 0; i < N; i++) {
        struct image im;
        int sw, sh;
        CHECK(!img_size(imgs[i].d, imgs[i].n, &sw, &sh) && sw == imgs[i].w && sh == imgs[i].h);
        if (img_decode(imgs[i].d, imgs[i].n, 0, 0, &im)) { printf("FAIL %s: not decoded\n", imgs[i].name); exit(1); }
        CHECK(im.w == imgs[i].w && im.h == imgs[i].h && im.n == 1 && im.fr[0]->w == im.w && im.fr[0]->h == im.h && !im.truncated);
        int worst = 0; long sum = 0;
        for (int k = 0; k < im.w * im.h; k++) {
            uint32_t a = im.fr[0]->px[k], b = imgs[i].px[k];
            if (!(b >> 24) && !(a >> 24)) continue;                          /* колір прозорого пікселя неважливий */
            for (int s = 0; s < 32; s += 8) { int d = abs((int)((a >> s) & 255) - (int)((b >> s) & 255)); if (d > worst) worst = d; sum += d; }
        }
        if (worst > imgs[i].tol || sum > (long)im.w * im.h * 4 * 4) { printf("FAIL %s: difference %d, total %ld\n", imgs[i].name, worst, sum); exit(1); }
        img_free(&im);
    }
    struct image im;
    CHECK(!img_decode(anim_gif, sizeof anim_gif, 0, 0, &im) && im.n == 3 && im.delay[0] == 10 && im.delay[1] == 20 && im.delay[2] == 30);
    CHECK((im.fr[0]->px[9] & 0xFFFFFF) == 0xFF0000 && (im.fr[1]->px[9] & 0xFFFFFF) == 0x00FF00 && (im.fr[2]->px[9] & 0xFFFFFF) == 0x0000FF);
    img_free(&im);
    printf("images: %d kinds ok\n", (int)N + 1);
}
static void scale(void) {
    struct bitmap *b = bm_new(4, 4), *s;
    for (int i = 0; i < 16; i++) b->px[i] = (i % 4) < 2 ? 0xFF000000 : 0xFFFFFFFF;
    CHECK((s = bm_scale(b, 4, 4)) == b && b->refs == 2); bm_unref(s);
    s = bm_scale(b, 2, 2); CHECK(s->px[0] == 0xFF000000 && s->px[1] == 0xFFFFFFFF); bm_unref(s);
    s = bm_scale(b, 1, 1); CHECK(((s->px[0] & 255) >= 126 && (s->px[0] & 255) <= 129)); bm_unref(s);
    s = bm_scale(b, 16, 3); CHECK(s->px[0] == 0xFF000000 && s->px[15] == 0xFFFFFFFF); bm_unref(s);
    for (int i = 0; i < 16; i++) b->px[i] = i % 2 ? 0x00FF00FF : 0xFF00FF00;             /* прозорі пікселі не псують кольору */
    s = bm_scale(b, 2, 2); CHECK((s->px[0] & 0xFFFFFF) == 0x00FF00 && s->px[0] >> 24 == 127); bm_unref(s);
    bm_unref(b);
    printf("scaling ok\n");
}
static void gz(void) {
    static const uint8_t hello[] = { 0x1F,0x8B,0x08,0x00,0x00,0x00,0x00,0x00,0x02,0x0A,0xCB,0x48,0xCD,0xC9,0xC9,0x57,0xC8,0x40,0x90,0x00,0x80,0x88,0xF9,0xE5,0x11,0x00,0x00,0x00 };      /* "hello hello hello" */
    uint32_t n; uint8_t *o = gunzip(hello, sizeof hello, 1000, &n);
    CHECK(o && n == 17 && !memcmp(o, "hello hello hello", 17)); free(o);
    CHECK(!gunzip(hello, 12, 1000, &n) && !gunzip((const uint8_t *)"plain text is not gzip", 22, 1000, &n));
    o = gunzip(hello, sizeof hello, 5, &n); CHECK(o && n == 5); free(o);
    printf("gzip ok\n");
}
static void fuzz(void) {
    for (int it = 0; it < 30000; it++) {
        uint32_t i = (uint32_t)rand() % (N + 1), n = i < N ? imgs[i].n : sizeof anim_gif;
        const uint8_t *s = i < N ? imgs[i].d : anim_gif;
        uint32_t cut = rand() % 4 ? n : (uint32_t)rand() % n + 1;
        uint8_t *b = malloc(cut);
        memcpy(b, s, cut);
        for (int k = rand() % 6; k > 0; k--) b[(uint32_t)rand() % (rand() % 2 && cut > 60 ? 60 : cut)] = (uint8_t)rand();
        struct image im;
        int sw, sh; img_size(b, cut, &sw, &sh);
        if (!img_decode(b, cut, rand() % 2 ? 9 : 0, 6, &im)) {
            CHECK(im.n > 0 && im.fr[0]);
            struct bitmap *q = bm_scale(im.fr[0], 5, 7);
            bm_unref(q); img_free(&im);
        }
        free(b);
    }
    for (int it = 0; it < 30000; it++) { uint8_t b[64], o[300]; int ok; for (int i = 0; i < 64; i++) b[i] = (uint8_t)rand(); uint8_t *e = malloc(64); memcpy(e, b, 64); CHECK(inflate_raw(e, 64, o, sizeof o, &ok) <= sizeof o); free(e); }
    printf("images: fuzz ok\n");
}
static void encode(void) {                                    /* png_encode -> img_decode: ті самі пікселі */
    for (int it = 0; it < 60; it++) {
        int w = 1 + rand() % 300, h = 1 + rand() % 200, kind = it % 4; uint32_t *px = malloc((size_t)w * h * 4), n;
        for (int i = 0; i < w * h; i++) { int x = i % w, y = i / w; px[i] = kind == 0 ? 0xFFFFFF : kind == 1 ? (uint32_t)rand() & 0xFFFFFF : kind == 2 ? (uint32_t)(x * 255 / w) << 16 | (uint32_t)(y * 255 / h) : (x / 20 + y / 17) % 3 ? 0x2563EB : 0xFFD700; }
        uint8_t *p = png_encode(px, w, h, &n), *e = malloc(n); CHECK(p); memcpy(e, p, n); free(p);
        struct image im; CHECK(!img_decode(e, n, 0, 0, &im) && im.w == w && im.h == h && !im.truncated);
        for (int i = 0; i < w * h; i++) CHECK(im.fr[0]->px[i] == (px[i] | 0xFF000000u));
        CHECK(kind != 0 || n < 1200); CHECK(kind != 3 || n < (uint32_t)(w * h) / 8 + 400);
        img_free(&im); free(e); free(px);
    }
    printf("png encoder ok\n");
}
int main(void) { srand(7); encode(); good(); scale(); gz(); fuzz(); return 0; }
