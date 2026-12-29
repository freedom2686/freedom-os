/* Растеризація точним обчисленням площі: кожен відрізок додає в клітинки знаковий приріст покриття,
 * а сума приростів уздовж рядка дає покриття пікселя. Лише цілі числа. */
#include "raster.h"
#include "klib.h"
#include "mem.h"

int ras_init(struct ras *r, int w, int h) {
    memset(r, 0, sizeof *r);
    if (w < 1 || h < 1 || w > 4096 || h > 4096) return -1;
    uint32_t n = (uint32_t)(w + 2) * (uint32_t)h * 4;
    if (!(r->a = kmalloc(n))) return -1;
    memset(r->a, 0, n);
    r->w = w; r->h = h;
    return 0;
}
void ras_free(struct ras *r) { kfree(r->a); r->a = 0; }

static void edge(struct ras *r, int64_t x0, int64_t y0, int64_t x1, int64_t y1) {
    int dir = 1;
    if (y0 == y1) return;
    if (y0 > y1) { int64_t t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dir = -1; }
    int64_t H = (int64_t)r->h * RFX, W = (int64_t)r->w * RFX;
    if (y1 <= 0 || y0 >= H) return;
    int64_t k = (x1 - x0) * RFX / (y1 - y0), x = x0;      /* зсув x на один рядок */
    if (y0 < 0) { x -= y0 * k / RFX; y0 = 0; }
    if (y1 > H) y1 = H;
    for (int64_t y = y0; y < y1;) {
        int64_t row = y / RFX, ny = (row + 1) * RFX;
        if (ny > y1) ny = y1;
        int64_t dy = ny - y, nx = x + dy * k / RFX, a = x < nx ? x : nx, b = x < nx ? nx : x, d = dy * dir;
        int32_t *o = r->a + row * (r->w + 2);
        if (a < 0) a = 0;
        if (b < 0) b = 0;
        if (a > W) a = W;
        if (b > W) b = W;
        int64_t ai = a / RFX, bi = (b + RFX - 1) / RFX;
        if (bi <= ai + 1) {                                /* у межах однієї клітинки */
            int64_t m = (a + b) / 2 - ai * RFX, p = d * m / RFX;
            o[ai] += (int32_t)(d - p); o[ai + 1] += (int32_t)p;
        } else {
            int64_t s = (int64_t)RFX * RFX / (b - a), fa = RFX - (a - ai * RFX), fb = b - (bi - 1) * RFX, left = d;
            int64_t v = d * (s * fa / RFX * fa / RFX / 2) / RFX, prev = v;      /* площа трикутника у першій клітинці */
            o[ai] += (int32_t)v;
            int64_t sum = v;
            for (int64_t i = ai + 1; i < bi - 1; i++) {      /* покриття наростає лінійно */
                int64_t c = d * (s * (fa + (i - ai - 1) * RFX + RFX / 2) / RFX) / RFX;
                o[i] += (int32_t)(c - prev); sum += c - prev; prev = c;
            }
            int64_t last = d - d * (s * fb / RFX * fb / RFX / 2) / RFX;      /* остання клітинка: решта, крім трикутника за лінією */
            o[bi - 1] += (int32_t)(last - prev); sum += last - prev;
            o[bi] += (int32_t)(left - sum);
        }
        x = nx; y = ny;
    }
}
void ras_line(struct ras *r, int32_t x, int32_t y) { edge(r, r->x, r->y, x, y); r->x = x; r->y = y; }
void ras_close(struct ras *r) { if (r->x != r->sx || r->y != r->sy) ras_line(r, r->sx, r->sy); }
void ras_move(struct ras *r, int32_t x, int32_t y) { ras_close(r); r->x = r->sx = x; r->y = r->sy = y; }

static int steps(int64_t dx, int64_t dy) {                 /* на скільки відрізків ділити криву */
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    int64_t d = (dx > dy ? dx : dy) / (RFX / 4);
    int n = 2;
    while (n * n < d && n < 48) n++;
    return n;
}
void ras_quad(struct ras *r, int32_t cx, int32_t cy, int32_t x, int32_t y) {
    int64_t x0 = r->x, y0 = r->y;
    int n = steps(x0 - 2 * (int64_t)cx + x, y0 - 2 * (int64_t)cy + y);
    for (int i = 1; i < n; i++) {
        int64_t t = i, u = n - i, q = (int64_t)n * n;
        ras_line(r, (int32_t)((u * u * x0 + 2 * u * t * cx + t * t * x) / q), (int32_t)((u * u * y0 + 2 * u * t * cy + t * t * y) / q));
    }
    ras_line(r, x, y);
}
void ras_cubic(struct ras *r, int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t x, int32_t y) {
    int64_t x0 = r->x, y0 = r->y;
    int a = steps(3 * (x0 - 2 * (int64_t)ax + bx), 3 * (y0 - 2 * (int64_t)ay + by)), b = steps(3 * ((int64_t)ax - 2 * (int64_t)bx + x), 3 * ((int64_t)ay - 2 * (int64_t)by + y)), n = a > b ? a : b;
    for (int i = 1; i < n; i++) {
        int64_t t = i, u = n - i, q = (int64_t)n * n * n;
        ras_line(r, (int32_t)((u * u * u * x0 + 3 * u * u * t * ax + 3 * u * t * t * bx + t * t * t * x) / q), (int32_t)((u * u * u * y0 + 3 * u * u * t * ay + 3 * u * t * t * by + t * t * t * y) / q));
    }
    ras_line(r, x, y);
}
void ras_done(struct ras *r, uint8_t *out, int evenodd) {
    ras_close(r);
    for (int y = 0; y < r->h; y++) {
        int32_t *p = r->a + y * (r->w + 2); int64_t acc = 0;
        for (int x = 0; x < r->w; x++) {
            acc += p[x];
            int64_t v = acc < 0 ? -acc : acc;
            if (evenodd) { v %= 2 * RFX; if (v > RFX) v = 2 * RFX - v; }
            *out++ = (uint8_t)(v >= RFX ? 255 : v * 255 / RFX);
        }
        memset(p, 0, (size_t)(r->w + 2) * 4);
    }
    r->x = r->y = r->sx = r->sy = 0;
}
uint32_t isqrt32(uint32_t v) { uint32_t r = 0, b = 1u << 30; while (b > v) b >>= 2; for (; b; b >>= 2) if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; return r; }
int32_t isqrt_fx(int64_t s) { uint64_t v = s < 0 ? 0 : (uint64_t)s, r = 0, b = 1ull << 62; while (b > v) b >>= 2; for (; b; b >>= 2) if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; return r > 0x7FFFFFFF ? 0x7FFFFFFF : (int32_t)r; }
