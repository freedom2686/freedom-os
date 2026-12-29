/* Растеризатор контурів і шрифти TrueType: площі фігур, ширини рядків, межі масок. make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../raster.h"
#include "../text.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
void *kmalloc(uint32_t n) { return malloc(n ? n : 1); }
void kfree(void *p) { free(p); }

static long area(const uint8_t *m, int n) { long s = 0; for (int i = 0; i < n; i++) s += m[i]; return s; }
static void shapes(void) {
    struct ras r; static uint8_t m[100 * 100];
    CHECK(!ras_init(&r, 100, 100));
    ras_move(&r, 10 * RFX, 10 * RFX); ras_line(&r, 60 * RFX, 10 * RFX); ras_line(&r, 60 * RFX, 30 * RFX); ras_line(&r, 10 * RFX, 30 * RFX); ras_done(&r, m, 0);
    CHECK(area(m, 10000) == 50L * 20 * 255 && m[10 * 100 + 10] == 255 && !m[10 * 100 + 9] && !m[10 * 100 + 60]);
    ras_move(&r, 10 * RFX + RFX / 2, 10 * RFX); ras_line(&r, 12 * RFX, 10 * RFX); ras_line(&r, 12 * RFX, 11 * RFX); ras_line(&r, 10 * RFX + RFX / 2, 11 * RFX); ras_done(&r, m, 0);
    CHECK(m[1010] >= 126 && m[1010] <= 128 && m[1011] == 255 && !m[1012]);
    ras_move(&r, 0, 0); ras_line(&r, 80 * RFX, 0); ras_line(&r, 0, 37 * RFX); ras_done(&r, m, 0);      /* пологі ребра */
    CHECK(labs(area(m, 10000) - 80L * 37 * 255 / 2) < 3000);
    int R = 40 * RFX, C = 50 * RFX, q = (int)((int64_t)R * 36195 / 65536);      /* коло з чотирьох кривих Безьє */
    ras_move(&r, C + R, C); ras_cubic(&r, C + R, C + q, C + q, C + R, C, C + R); ras_cubic(&r, C - q, C + R, C - R, C + q, C - R, C); ras_cubic(&r, C - R, C - q, C - q, C - R, C, C - R); ras_cubic(&r, C + q, C - R, C + R, C - q, C + R, C);
    ras_move(&r, C + R / 2, C); ras_line(&r, C, C + R / 2); ras_line(&r, C - R / 2, C); ras_line(&r, C, C - R / 2);
    ras_done(&r, m, 1);                                      /* парне-непарне: ромб усередині - дірка */
    CHECK(labs(area(m, 10000) / 255 - (long)(3.14159 * 1600 - 800)) < 12 && !m[50 * 100 + 50]);
    for (int it = 0; it < 20000; it++) {                     /* будь-які координати: без виходу за межі, сума приростів сходиться */
        for (int i = 0; i < 3; i++) ras_line(&r, (int32_t)((uint32_t)rand() * 7u) >> (rand() % 12), (int32_t)((uint32_t)rand() * 5u) >> (rand() % 12));
        if (it % 50 == 49) ras_done(&r, m, 0);
    }
    ras_done(&r, m, 0);
    ras_free(&r);
    CHECK(isqrt32(1000000) == 1000 && isqrt32(0xFFFFFFFF) == 65535 && isqrt_fx((int64_t)(3 * RFX) * (3 * RFX) + (int64_t)(4 * RFX) * (4 * RFX)) == 5 * RFX);
    printf("raster ok\n");
}
static uint8_t cv[400][900]; static int x0, x1, y0, y1;
static void put(void *u, int x, int y, int w, int h, const uint8_t *m) {
    (void)u;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) if (m[j * w + i]) {
        int X = x + i, Y = y + j;
        if (X < x0) x0 = X;
        if (X > x1) x1 = X;
        if (Y < y0) y0 = Y;
        if (Y > y1) y1 = Y;
        if (X >= 0 && Y >= 0 && X < 900 && Y < 400 && m[j * w + i] > cv[Y][X]) cv[Y][X] = m[j * w + i];
    }
}
static int line(int x, int y, const char *s, int fl, int size) { x0 = y0 = 9999; x1 = y1 = -9999; return txt_draw(x, y, s, (uint32_t)strlen(s), fl, size, 0, 0, put, 0); }
static void fonts(const char *file) {
    int a, d, l;
    txt_metrics(0, 16, &a, &d, &l); CHECK(a >= 14 && a <= 16 && d >= 3 && d <= 5 && l >= 18 && l <= 20);
    CHECK(txt_has('A') && txt_has(0x416) && txt_has(0x457) && txt_has(0x20B4) && txt_has(0x2014) && txt_has(0x2192) && !txt_has(0x4E2D) && !txt_has(0x1F600) && !txt_has(10));
    CHECK(txt_adv(TF_MONO, 16, 'i') == txt_adv(TF_MONO, 16, 'W') && txt_adv(0, 16, 'i') < txt_adv(0, 16, 'W') && txt_width(0, 16, "AB", 2) == txt_adv(0, 16, 'A') + txt_adv(0, 16, 'B'));
    int e = line(20, 40, "Hxg", 0, 32), w = txt_width(0, 32, "Hxg", 3);
    CHECK(e == (20 * 64 + w + 63) / 64 && x0 >= 20 && x1 < e && y0 >= 40 - 26 && y0 <= 40 - 20 && y1 >= 40 + 4 && y1 <= 40 + 9);
    line(20, 40, "Ж", 0, 32); int h = y1; line(20, 40, "Й", 0, 32); CHECK(h == 39 && y0 < 16);      /* складена літера вища */
    memset(cv, 0, sizeof cv);
    static const int sz[] = { 11, 13, 14, 16, 18, 24, 32, 48 };
    int y = 10;
    for (int i = 0; i < 8; i++) { txt_metrics(0, sz[i], &a, &d, &l); y += a; int x = line(10, y, "Школа барменів Barschool «Їжак», 1 250 ₴ — ґава ", 0, sz[i]); line(x, y, "жирний Bold", TF_BOLD, sz[i]); y += d + 4; }
    line(10, y + 16, "mono int main(void) { return 0; } код", TF_MONO, 14); line(400, y + 16, "жирний mono", TF_MONO | TF_BOLD, 14); line(550, y + 16, "курсив Italic", TF_ITALIC, 18);
    if (file) { FILE *f = fopen(file, "wb"); fprintf(f, "P5\n900 400\n255\n"); for (int j = 0; j < 400; j++) for (int i = 0; i < 900; i++) fputc(255 - cv[j][i], f); fclose(f); }
    for (uint32_t cp = 32; cp < 0x2800; cp++) for (int fl = 0; fl < 8; fl++) { char s[4]; int n = cp < 0x80 ? (s[0] = (char)cp, 1) : cp < 0x800 ? (s[0] = (char)(0xC0 | cp >> 6), s[1] = (char)(0x80 | (cp & 63)), 2) : (s[0] = (char)(0xE0 | cp >> 12), s[1] = (char)(0x80 | (cp >> 6 & 63)), s[2] = (char)(0x80 | (cp & 63)), 3); txt_draw(5, 50, s, (uint32_t)n, fl, 9 + (int)(cp % 50), 0, 0, put, 0); }
    CHECK(txt_draw(0, 0, "\xE2", 1, 0, 16, 0, 0, put, 0) >= 0 && txt_width(0, 400, "\xF0\x9F\x98\x80", 4) >= 0);
    txt_flush();
    printf("fonts ok\n");
}
int main(int argc, char **argv) { shapes(); fonts(argc > 1 ? argv[1] : 0); return 0; }
