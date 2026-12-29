/* Малювання: рядок за рядком, із маскою покриття там, де є заокруглення або прозорість. Лише цілі числа. */
#include "paint.h"
#include "text.h"
#include "raster.h"
#include "klib.h"

#define MAXW 4096
#define INF 1000000
static uint8_t mask[MAXW];
static uint32_t line[MAXW];

static uint32_t blend(uint32_t d, uint32_t s, uint32_t a) {      /* a: 0..256 */
    uint32_t rb = d & 0xFF00FF, g = d & 0x00FF00;
    rb += (((s & 0xFF00FF) - rb) * a) >> 8; g += (((s & 0x00FF00) - g) * a) >> 8;
    return (rb & 0xFF00FF) | (g & 0x00FF00);
}
static void fill(const struct surf *s, int x, int y, int w, int h, uint32_t c) {
    int x0 = x < s->x0 ? s->x0 : x, y0 = y < s->y0 ? s->y0 : y, x1 = x + w > s->x1 ? s->x1 : x + w, y1 = y + h > s->y1 ? s->y1 : y + h;
    uint32_t a = c >> 24;
    if (!a || x0 >= x1) return;
    a += a >> 7;
    for (; y0 < y1; y0++) {
        uint32_t *d = s->px + (size_t)y0 * (size_t)s->w;
        if (a == 256) for (int i = x0; i < x1; i++) d[i] = c & 0xFFFFFF; else for (int i = x0; i < x1; i++) d[i] = blend(d[i], c, a);
    }
}
/* Покриття пікселя (i, j) від кута квадрата R x R, вписаного в коло радіуса R: 0..255 */
static uint32_t corner(int R, int i, int j) {
    int a = 2 * (R - i) - 1, b = 2 * (R - j) - 1, d2 = a * a + b * b, lo = 2 * R - 1, hi = 2 * R + 1;
    if (d2 <= lo * lo) return 255;
    if (d2 >= hi * hi) return 0;
    if (R > 600) return d2 < 4 * R * R ? 255 : 0;
    int c = (64 * R + 32 - (int)isqrt32((uint32_t)d2 << 10)) * 4;
    return (uint32_t)(c < 0 ? 0 : c > 255 ? 255 : c);
}
/* Помножити маску рядка y (пікселі a..b) на покриття заокругленого прямокутника. 1 = маска змінилась */
static int round_row(uint8_t *m, int a, int b, int y, int X, int Y, int W, int H, const uint16_t r[4]) {
    int t = y - Y, u = Y + H - 1 - y, ch = 0;
    if (t < 0 || u < 0) { memset(m, 0, (size_t)(b - a)); return 1; }
    for (int k = 0; k < 4; k++) {                            /* 0 і 3 - ліві кути, 1 і 2 - праві */
        int R = r[k], j = k < 2 ? t : u, left = k == 0 || k == 3;
        if (!R || j >= R) continue;
        for (int i = 0; i < R; i++) {
            int x = left ? X + i : X + W - 1 - i;
            if (x < a || x >= b) continue;
            uint32_t c = corner(R, i, j);
            if (c == 255) break;
            m[x - a] = (uint8_t)(m[x - a] * c / 255); ch = 1;
        }
    }
    for (int x = a; x < b && x < X; x++) { m[x - a] = 0; ch = 1; }
    for (int x = X + W > a ? X + W : a; x < b; x++) { m[x - a] = 0; ch = 1; }
    return ch;
}
struct clipr { int x, y, w, h; uint16_t r[4]; int on; };      /* заокруглене обрізання предком */
static const uint8_t *cover(int a, int b, int y, int X, int Y, int W, int H, const uint16_t *r, const struct clipr *k, int alpha) {      /* 0 = усе непрозоре */
    int ch = alpha != 255;
    memset(mask, alpha, (size_t)(b - a));
    if (r && (r[0] | r[1] | r[2] | r[3])) ch |= round_row(mask, a, b, y, X, Y, W, H, r);
    if (k && k->on) ch |= round_row(mask, a, b, y, k->x, k->y, k->w, k->h, k->r);
    return ch ? mask : 0;
}
static void put_color(uint32_t *d, int n, uint32_t c, const uint8_t *m) {
    uint32_t a = c >> 24;
    if (!m && a == 255) { c &= 0xFFFFFF; for (int i = 0; i < n; i++) d[i] = c; return; }
    for (int i = 0; i < n; i++) { uint32_t t = m ? a * m[i] / 255 : a; if (t) d[i] = blend(d[i], c, t + (t >> 7)); }
}
static void put_pixels(uint32_t *d, int n, const uint32_t *p, const uint8_t *m) {
    for (int i = 0; i < n; i++) {
        uint32_t t = p[i] >> 24;
        if (m) t = t * m[i] / 255;
        if (t == 255) d[i] = p[i] & 0xFFFFFF; else if (t) d[i] = blend(d[i], p[i], t + (t >> 7));
    }
}

/* ================= рамка, тінь, градієнт ================= */
static void border(const struct surf *s, const struct ditem *q, int x, int y, const struct clipr *k) {
    const uint8_t *w = q->u.b.w; const uint32_t *c = q->u.b.c;
    if (!(w[0] | w[1] | w[2] | w[3])) return;
    int rnd = q->r[0] | q->r[1] | q->r[2] | q->r[3];
    if (!rnd && !k->on) {
        struct { int x, y, w, h; } e[4] = { { x, y, q->w, w[0] }, { x + q->w - w[1], y + w[0], w[1], q->h - w[0] - w[2] }, { x, y + q->h - w[2], q->w, w[2] }, { x, y + w[0], w[3], q->h - w[0] - w[2] } };
        for (int i = 0; i < 4; i++) {
            if (!w[i]) continue;
            uint32_t col = (c[i] & 0xFFFFFF) | (c[i] >> 24) * q->alpha / 255 << 24;
            int on = q->u.b.s[i] == 2 ? w[i] * 3 : w[i], per = q->u.b.s[i] == 2 ? on * 2 : on * 2;
            if (q->u.b.s[i] < 2) { fill(s, e[i].x, e[i].y, e[i].w, e[i].h, col); continue; }
            if (i & 1) { for (int t = 0; t < e[i].h; t += per) fill(s, e[i].x, e[i].y + t, w[i], on < e[i].h - t ? on : e[i].h - t, col); }
            else for (int t = 0; t < e[i].w; t += per) fill(s, e[i].x + t, e[i].y, on < e[i].w - t ? on : e[i].w - t, w[i], col);
        }
        return;
    }
    static uint8_t in[MAXW];
    uint16_t ri[4] = { q->r[0], q->r[1], q->r[2], q->r[3] };
    for (int i = 0; i < 4; i++) { int m = w[i < 2 ? 0 : 2] > w[i == 0 || i == 3 ? 3 : 1] ? w[i < 2 ? 0 : 2] : w[i == 0 || i == 3 ? 3 : 1]; ri[i] = (uint16_t)(ri[i] > m ? ri[i] - m : 0); }
    int a = x < s->x0 ? s->x0 : x, b = x + q->w > s->x1 ? s->x1 : x + q->w, y0 = y < s->y0 ? s->y0 : y, y1 = y + q->h > s->y1 ? s->y1 : y + q->h;
    for (int j = y0; j < y1 && a < b; j++) {                  /* зовнішній контур мінус внутрішній */
        const uint8_t *m = cover(a, b, j, x, y, q->w, q->h, q->r, k, q->alpha);
        if (!m) { memset(mask, 255, (size_t)(b - a)); m = mask; }
        memset(in, 255, (size_t)(b - a));
        round_row(in, a, b, j, x + w[3], y + w[0], q->w - w[1] - w[3], q->h - w[0] - w[2], ri);
        uint32_t *d = s->px + (size_t)j * (size_t)s->w + a;
        for (int i = 0; i < b - a; i++) {
            if (in[i] == 255) continue;
            int X = a + i - x, Y = j - y, hs = X * 2 < q->w ? 3 : 1, vs = Y * 2 < q->h ? 0 : 2, dx = hs == 3 ? X : q->w - 1 - X, dy = vs ? q->h - 1 - Y : Y;
            int side = !w[hs] ? vs : !w[vs] ? hs : (dx + 1) * w[vs] < (dy + 1) * w[hs] ? hs : vs;      /* у кутку кольори сходяться по діагоналі */
            uint32_t col = c[side], t = (col >> 24) * m[i] / 255 * (255 - in[i]) / 255;
            if (t) d[i] = blend(d[i], col, t + (t >> 7));
        }
    }
}
static void shadow(const struct surf *s, int x, int y, int w, int h, const uint16_t r[4], const struct shadow *q, const struct clipr *k, int alpha) {
    int X = x + q->x - q->spread, Y = y + q->y - q->spread, W = w + 2 * q->spread, H = h + 2 * q->spread, B = q->blur, R = 0;
    if (W < 1 || H < 1) return;
    for (int i = 0; i < 4; i++) if (r[i] > R) R = r[i];
    int hole = R;                                            /* глибше за радіус рамка закриває тінь цілком */
    if (R) R += q->spread;
    if (R < B) R = B;
    if (R > W / 2) R = W / 2;
    if (R > H / 2) R = H / 2;
    if (R < 0) R = 0;
    int a = X - B < s->x0 ? s->x0 : X - B, b = X + W + B > s->x1 ? s->x1 : X + W + B, y0 = Y - B < s->y0 ? s->y0 : Y - B, y1 = Y + H + B > s->y1 ? s->y1 : Y + H + B;
    static uint8_t in[MAXW];
    if (a >= b) return;
    for (int j = y0; j < y1; j++) {
        uint32_t *d = s->px + (size_t)j * (size_t)s->w; const uint8_t *m = 0;
        int inside = j >= y && j < y + h, qy = 2 * j + 1 - (2 * Y + H);      /* у половинах пікселя від центра */
        if (qy < 0) qy = -qy;
        qy -= H - 2 * R;
        if (inside) { memset(in, 255, (size_t)(b - a)); round_row(in, a, b, j, x, y, w, h, r); }
        if (k && k->on) { memset(mask, 255, (size_t)(b - a)); round_row(mask, a, b, j, k->x, k->y, k->w, k->h, k->r); m = mask; }
        for (int i = a; i < b; i++) {
            if (inside) { if (i == x + hole && j >= y + hole && j < y + h - hole) { i = x + w - hole; if (i >= b) break; if (i < a) i = a; } if (in[i - a] == 255) continue; }
            int qx = 2 * i + 1 - (2 * X + W), dd;
            if (qx < 0) qx = -qx;
            qx -= W - 2 * R;
            if (qx > 0 && qy > 0) dd = (int)(isqrt32((uint32_t)(qx * qx + qy * qy) << 6) >> 3); else dd = qx > qy ? qx : qy;
            dd -= 2 * R;                                     /* > 0 - зовні */
            uint32_t t;
            if (!B) t = dd < 0 ? 255 : 0;
            else {
                int f = (2 * B - dd) * 64 / B;               /* 0..256 */
                if (f <= 0) continue;
                if (f > 256) f = 256;
                t = (uint32_t)(f * f * (768 - 2 * f) >> 16);
                if (t > 255) t = 255;
            }
            t = t * (q->c >> 24) / 255 * (uint32_t)alpha / 255;
            if (inside) t = t * (255u - in[i - a]) / 255;
            if (m) t = t * m[i - a] / 255;
            if (t) d[i] = blend(d[i], q->c, t + (t >> 7));
        }
    }
}
static int sine(int deg) {                                   /* 16.16, похибка до 0.002 */
    deg = (deg % 360 + 360) % 360;
    int neg = deg >= 180, d = neg ? deg - 180 : deg;
    int64_t p = (int64_t)d * (180 - d), v = 4 * p * 65536 / (40500 - p);
    return (int)(neg ? -v : v);
}
static void gradient(const struct surf *s, const struct ditem *q, int x, int y, const struct clipr *k) {
    static uint32_t ramp[257];
    const struct grad *g = &q->u.g;
    for (int i = 0, j = 0; i <= 256; i++) {                   /* кольори - з урахуванням прозорості, інакше "у прозоре" сіріло б */
        int p = i * 10000 / 256;
        while (j < g->n && g->pos[j] <= p) j++;
        if (!j || j == g->n) { ramp[i] = g->c[j ? g->n - 1 : 0]; continue; }
        uint32_t c0 = g->c[j - 1], c1 = g->c[j]; int64_t d = g->pos[j] - g->pos[j - 1], u = p - g->pos[j - 1], a0 = c0 >> 24, a1 = c1 >> 24, a = a0 * (d - u) + a1 * u;
        uint32_t r = 0;
        if (a) for (int b = 0; b < 24; b += 8) r |= (uint32_t)(((int64_t)(c0 >> b & 255) * a0 * (d - u) + (int64_t)(c1 >> b & 255) * a1 * u) / a) << b;
        ramp[i] = (uint32_t)(a / d) << 24 | r;
    }
    int a = x < s->x0 ? s->x0 : x, b = x + q->w > s->x1 ? s->x1 : x + q->w, y0 = y < s->y0 ? s->y0 : y, y1 = y + q->h > s->y1 ? s->y1 : y + q->h;
    if (a >= b) return;
    int64_t sn = sine(g->ang), cs = -(int64_t)sine(g->ang + 90), len = (sn < 0 ? -sn : sn) * q->w + (cs < 0 ? -cs : cs) * q->h;      /* напрям (sin, -cos): 0 - угору */
    int cx = q->w * g->cx / 100, cy = q->h * g->cy / 100, rx = cx > q->w - cx ? cx : q->w - cx, ry = cy > q->h - cy ? cy : q->h - cy;
    if (len < 1) len = 1;
    if (rx < 1) rx = 1;
    if (ry < 1) ry = 1;
    for (int j = y0; j < y1; j++) {
        const uint8_t *m = cover(a, b, j, x, y, q->w, q->h, q->r, k, q->alpha);
        if (!g->radial) {
            int64_t v = (sn * (2 * (a - x) + 1 - q->w) + cs * (2 * (j - y) + 1 - q->h)) * 128;      /* t*256 = v / len + 128 */
            int64_t step = sn * 256;
            if (!sn) { int64_t t = v / len + 128; put_color(s->px + (size_t)j * (size_t)s->w + a, b - a, ramp[t < 0 ? 0 : t > 256 ? 256 : t], m); continue; }
            for (int i = 0; i < b - a; i++, v += step) { int64_t t = v / len + 128; line[i] = ramp[t < 0 ? 0 : t > 256 ? 256 : t]; }
        } else {
            int64_t dy = (int64_t)(j - y - cy) * 2896 / ry;   /* 4096 / sqrt(2): коло проходить через найдальший кут */
            for (int i = a; i < b; i++) { int64_t dx = (int64_t)(i - x - cx) * 2896 / rx; uint32_t t = isqrt32((uint32_t)(dx * dx + dy * dy)) >> 4; line[i - a] = ramp[t > 256 ? 256 : t]; }
        }
        put_pixels(s->px + (size_t)j * (size_t)s->w + a, b - a, line, m);
    }
}

/* ================= картинки ================= */
static void image(const struct surf *s, const struct ditem *q, int x, int y, const struct clipr *k, uint32_t ticks) {
    const struct bitmap *bm = anim_at(q->u.i.a, ticks);
    int sx = x + q->u.i.ox, sy = y + q->u.i.oy, tile = q->kind == IT_TILE;
    int a = x < s->x0 ? s->x0 : x, b = x + q->w > s->x1 ? s->x1 : x + q->w, y0 = y < s->y0 ? s->y0 : y, y1 = y + q->h > s->y1 ? s->y1 : y + q->h;
    if (!(tile && q->u.i.rx)) { if (a < sx) a = sx; if (b > sx + bm->w) b = sx + bm->w; }
    if (!(tile && q->u.i.ry)) { if (y0 < sy) y0 = sy; if (y1 > sy + bm->h) y1 = sy + bm->h; }
    if (a >= b) return;
    int fx = ((a - sx) % bm->w + bm->w) % bm->w; uint32_t tint = q->u.i.tint;
    for (int j = y0; j < y1; j++) {
        const uint32_t *p = bm->px + (size_t)(((j - sy) % bm->h + bm->h) % bm->h) * (size_t)bm->w;
        uint32_t *d = s->px + (size_t)j * (size_t)s->w + a; const uint8_t *m = cover(a, b, j, x, y, q->w, q->h, q->r, k, q->alpha);
        if (fx + b - a <= bm->w && !tint) { put_pixels(d, b - a, p + fx, m); continue; }
        for (int i = 0, t = fx; i < b - a; i++) { line[i] = tint ? (tint & 0xFFFFFF) | (p[t] >> 24) * (tint >> 24) / 255 << 24 : p[t]; if (++t == bm->w) t = 0; }
        put_pixels(d, b - a, line, m);
    }
}

/* ================= текст ================= */
struct ink { const struct surf *s; uint32_t c; uint32_t a; };
static void put_glyph(void *u, int x, int y, int w, int h, const uint8_t *m) {
    const struct ink *k = u; const struct surf *s = k->s;
    int x0 = x < s->x0 ? s->x0 : x, y0 = y < s->y0 ? s->y0 : y, x1 = x + w > s->x1 ? s->x1 : x + w, y1 = y + h > s->y1 ? s->y1 : y + h;
    for (int j = y0; j < y1; j++) {
        const uint8_t *q = m + (size_t)(j - y) * (size_t)w - x; uint32_t *d = s->px + (size_t)j * (size_t)s->w;
        for (int i = x0; i < x1; i++) { uint32_t t = q[i]; if (!t) continue; t = t * k->a / 255; if (t == 255) d[i] = k->c; else if (t) d[i] = blend(d[i], k->c, t + (t >> 7)); }
    }
}
int paint_text(const struct surf *s, int x, int base, const char *t, uint32_t n, int fl, int size, uint32_t rgb) {
    struct ink k = { s, rgb & 0xFFFFFF, 255 };
    return txt_draw(x, base, t, n, fl, size, 0, 0, put_glyph, &k);
}
void paint_round(const struct surf *s, int x, int y, int w, int h, int r, uint32_t c) {
    uint16_t rr[4] = { (uint16_t)r, (uint16_t)r, (uint16_t)r, (uint16_t)r };
    int a = x < s->x0 ? s->x0 : x, b = x + w > s->x1 ? s->x1 : x + w, y0 = y < s->y0 ? s->y0 : y, y1 = y + h > s->y1 ? s->y1 : y + h;
    for (int j = y0; j < y1 && a < b; j++) put_color(s->px + (size_t)j * (size_t)s->w + a, b - a, c, cover(a, b, j, x, y, w, h, rr, 0, 255));
}
void paint_shadow(const struct surf *s, int x, int y, int w, int h, int r, int dy, int blur, uint32_t c) {
    uint16_t rr[4] = { (uint16_t)r, (uint16_t)r, (uint16_t)r, (uint16_t)r }; struct shadow q = { 0, dy, blur, 0, c };
    shadow(s, x, y, w, h, rr, &q, 0, 255);
}

/* ================= кадр ================= */
void view_paint(const struct surf *o, const struct view *v, int ox, int oy, int hover, uint32_t ticks) {
    if (o->x1 - o->x0 > MAXW) return;
    for (uint32_t i = 0; i < v->n; i++) {
        const struct ditem *q = &v->it[i]; struct surf s = *o; struct clipr k;
        int x = ox + q->x, y = oy + q->y, ext = q->kind == IT_SHADOW ? 600 : 6;
        if (y >= s.y1 + ext || y + q->h + ext <= s.y0 || x >= s.x1 + ext || x + q->w + ext <= s.x0 || !q->alpha) continue;
        if (q->cx0 > -INF) {                                 /* overflow: hidden */
            if (ox + q->cx0 > s.x0) s.x0 = ox + q->cx0;
            if (oy + q->cy0 > s.y0) s.y0 = oy + q->cy0;
            if (ox + q->cx1 < s.x1) s.x1 = ox + q->cx1;
            if (oy + q->cy1 < s.y1) s.y1 = oy + q->cy1;
            if (s.x0 >= s.x1 || s.y0 >= s.y1) continue;
        }
        k.on = q->kr > 0;
        if (k.on) { k.x = ox + q->kx0; k.y = oy + q->ky0; k.w = q->kx1 - q->kx0; k.h = q->ky1 - q->ky0; int m = k.w < k.h ? k.w : k.h, r = q->kr > m / 2 ? m / 2 : q->kr; for (int j = 0; j < 4; j++) k.r[j] = (uint16_t)(r < 0 ? 0 : r); }
        if (q->kind == IT_BOX) {
            if (q->bg >> 24) {
                int a = x < s.x0 ? s.x0 : x, b = x + q->w > s.x1 ? s.x1 : x + q->w, y0 = y < s.y0 ? s.y0 : y, y1 = y + q->h > s.y1 ? s.y1 : y + q->h;
                for (int j = y0; j < y1 && a < b; j++) put_color(s.px + (size_t)j * (size_t)s.w + a, b - a, q->bg, cover(a, b, j, x, y, q->w, q->h, q->r, &k, q->alpha));
            }
            border(&s, q, x, y, &k);
        } else if (q->kind == IT_TEXT) {
            if (q->bg >> 24) fill(&s, x - 1, y - 1, q->w + 2, q->h + 2, q->bg);
            if (!(q->color >> 24) || !q->u.t.len) continue;
            struct ink ink = { &s, (q->link >= 0 && q->link == hover ? 0xC2410C : q->color) & 0xFFFFFF, (q->color >> 24) * q->alpha / 255 };
            int base = y + q->u.t.asc, th = q->u.t.size / 14 + (q->u.t.size < 14);
            txt_draw(x, base, v->text + q->u.t.off, q->u.t.len, q->u.t.fl, q->u.t.size, q->u.t.ls, q->u.t.ws, put_glyph, &ink);
            if (q->deco & 1) fill(&s, x, base + th + q->u.t.size / 16, q->w, th, ink.a << 24 | ink.c);
            if (q->deco & 2) fill(&s, x, base - q->u.t.size * 3 / 10, q->w, th, ink.a << 24 | ink.c);
        } else if (q->kind == IT_SHADOW) shadow(&s, x, y, q->w, q->h, q->r, &q->u.s, &k, q->alpha);
        else if (q->kind == IT_GRAD) gradient(&s, q, x, y, &k);
        else image(&s, q, x, y, &k, ticks);
    }
}
