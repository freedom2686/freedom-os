/* Декодер WebP за RFC 6386 (VP8, лише ключовий кадр) і RFC 9649 (контейнер, VP8L, ALPH). Цілі числа, усі індекси
 * з файлу перевіряються: пошкоджені дані дають помилку або частково правильну картинку. */
#include "webp.h"
#include "klib.h"
#include "mem.h"
#include "vp8_tab.h"

#define MAX_PX (16u * 1024 * 1024)
static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t le24(const uint8_t *p) { return le16(p) | (uint32_t)p[2] << 16; }
static uint32_t le32(const uint8_t *p) { return le24(p) | (uint32_t)p[3] << 24; }
static uint8_t clamp(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

/* ================= VP8L ================= */
struct br { const uint8_t *p, *e; uint64_t v; int n, over; };      /* біти - від молодшого */
static void refill(struct br *b) { while (b->n <= 56) { if (b->p < b->e) b->v |= (uint64_t)*b->p++ << b->n; else if (b->n < 32) b->over++; b->n += 8; if (b->over > 64) break; } }
static uint32_t bits(struct br *b, int k) {
    if (b->n < k) refill(b);
    uint32_t r = (uint32_t)(b->v & ((1ull << k) - 1));
    b->v >>= k; b->n -= k;
    return r;
}
struct huff { uint16_t look[256], cnt[16]; uint16_t *sym; };      /* look: символ << 4 | довжина для кодів до 8 біт; 15 - довший */
struct group { struct huff h[5]; };

static int build(struct huff *h, const uint8_t *len, int n) {      /* 0 = ok */
    uint16_t off[16]; int code = 0, used = 0;
    memset(h, 0, sizeof *h);
    for (int i = 0; i < n; i++) { h->cnt[len[i]]++; used += len[i] != 0; }
    h->cnt[0] = 0;
    if (!(h->sym = kmalloc((uint32_t)(used ? used : 1) * 2))) return -1;
    if (used < 2) {                                          /* єдиний символ не займає жодного біта */
        h->sym[0] = 0;
        for (int i = 0; i < n; i++) if (len[i]) h->sym[0] = (uint16_t)i;
        for (int i = 0; i < 256; i++) h->look[i] = (uint16_t)(h->sym[0] << 4);
        return 0;
    }
    off[1] = 0;
    for (int l = 1; l < 15; l++) off[l + 1] = (uint16_t)(off[l] + h->cnt[l]);
    for (int i = 0; i < n; i++) if (len[i]) h->sym[off[len[i]]++] = (uint16_t)i;
    for (int i = 0; i < 256; i++) h->look[i] = 15;
    for (int l = 1, k = 0; l <= 15; l++) {
        for (int i = 0; i < h->cnt[l]; i++, k++, code++) {
            if (code >= 1 << l) return -1;                   /* кодів більше, ніж вміщує довжина */
            if (l > 8) continue;
            int r = 0;
            for (int b = 0; b < l; b++) r |= (code >> b & 1) << (l - 1 - b);
            for (int f = r; f < 256; f += 1 << l) h->look[f] = (uint16_t)(h->sym[k] << 4 | l);
        }
        code <<= 1;
    }
    return code == 1 << 16 ? 0 : -1;                         /* дерево має бути повним */
}
static int sym(struct br *b, const struct huff *h) {
    if (b->n < 15) refill(b);
    uint32_t e = h->look[b->v & 255];
    if ((e & 15) != 15) { b->v >>= e & 15; b->n -= (int)(e & 15); return (int)(e >> 4); }
    int code = 0, first = 0, idx = 0;
    for (int l = 1; l <= 15; l++) {
        code |= (int)(b->v >> (l - 1) & 1);
        int c = h->cnt[l];
        if (code - first < c) { b->v >>= l; b->n -= l; return h->sym[idx + code - first]; }
        idx += c; first = (first + c) << 1; code <<= 1;
    }
    b->over = 100;
    return 0;
}
static int read_code(struct br *b, struct huff *h, int n) {
    static const uint8_t order[19] = { 17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    uint8_t *len = kmalloc((uint32_t)n + 256); int r = -1;
    if (!len) return -1;
    memset(len, 0, (size_t)n + 256);
    if (bits(b, 1)) {
        int two = (int)bits(b, 1), big = (int)bits(b, 1), s = (int)bits(b, big ? 8 : 1);
        if (s < n) len[s] = 1;
        if (two) { s = (int)bits(b, 8); if (s < n) len[s] = 1; }
        r = build(h, len, n);
    } else {
        uint8_t cl[19]; struct huff c; int k = 4 + (int)bits(b, 4), max = n, prev = 8, i = 0;
        memset(cl, 0, sizeof cl);
        for (int q = 0; q < k; q++) cl[order[q]] = (uint8_t)bits(b, 3);
        if (bits(b, 1)) { int nb = 2 + 2 * (int)bits(b, 3); max = 2 + (int)bits(b, nb); }
        c.sym = 0;
        if (max <= n && !build(&c, cl, 19)) {
            while (i < n && max-- > 0 && !b->over) {
                int s = sym(b, &c), rep, v = 0;
                if (s < 16) { len[i++] = (uint8_t)s; if (s) prev = s; continue; }
                if (s == 16) { rep = 3 + (int)bits(b, 2); v = prev; } else rep = s == 17 ? 3 + (int)bits(b, 3) : 11 + (int)bits(b, 7);
                if (i + rep > n) break;
                while (rep--) len[i++] = (uint8_t)v;
            }
            r = build(h, len, n);
        }
        kfree(c.sym);
    }
    kfree(len);
    return r;
}
static uint32_t prefix(struct br *b, int c) { if (c < 4) return (uint32_t)c + 1; int e = (c - 2) >> 1; return ((2u + (uint32_t)(c & 1)) << e) + bits(b, e) + 1; }

/* Зображення з w*h значень ARGB: саме картинка (main) або допоміжна таблиця */
static uint32_t *entropy(struct br *b, int w, int h, int main, int depth) {
    static const int8_t dm[120][2] = {
        {0,1},{1,0},{1,1},{-1,1},{0,2},{2,0},{1,2},{-1,2},{2,1},{-2,1},{2,2},{-2,2},{0,3},{3,0},{1,3},{-1,3},{3,1},{-3,1},{2,3},{-2,3},{3,2},{-3,2},{0,4},{4,0},{1,4},{-1,4},{4,1},{-4,1},
        {3,3},{-3,3},{2,4},{-2,4},{4,2},{-4,2},{0,5},{3,4},{-3,4},{4,3},{-4,3},{5,0},{1,5},{-1,5},{5,1},{-5,1},{2,5},{-2,5},{5,2},{-5,2},{4,4},{-4,4},{3,5},{-3,5},{5,3},{-5,3},{0,6},{6,0},
        {1,6},{-1,6},{6,1},{-6,1},{2,6},{-2,6},{6,2},{-6,2},{4,5},{-4,5},{5,4},{-5,4},{3,6},{-3,6},{6,3},{-6,3},{0,7},{7,0},{1,7},{-1,7},{5,5},{-5,5},{7,1},{-7,1},{4,6},{-4,6},{6,4},{-6,4},
        {2,7},{-2,7},{7,2},{-7,2},{3,7},{-3,7},{7,3},{-7,3},{5,6},{-5,6},{6,5},{-6,5},{8,0},{4,7},{-4,7},{7,4},{-7,4},{8,1},{8,2},{6,6},{-6,6},{8,3},{5,7},{-5,7},{7,5},{-7,5},{8,4},{6,7},
        {-6,7},{7,6},{-7,6},{8,5},{7,7},{-7,7},{8,6},{8,7} };
    int cb = 0, mb = 0, mw = 0, ng = 1, ok = 0, have = 0;
    uint32_t *o = 0, *meta = 0, *cache = 0, n = (uint32_t)w * (uint32_t)h, i = 0;
    struct group *g = 0;
    if (depth > 3) return 0;
    if (bits(b, 1)) { cb = (int)bits(b, 4); if (cb < 1 || cb > 11) return 0; }
    if (main && bits(b, 1)) {
        mb = (int)bits(b, 3) + 2; mw = (w + (1 << mb) - 1) >> mb;
        int mh = (h + (1 << mb) - 1) >> mb;
        if (!(meta = entropy(b, mw, mh, 0, depth + 1))) return 0;
        for (int k = 0; k < mw * mh; k++) { meta[k] = meta[k] >> 8 & 0xFFFF; if ((int)meta[k] >= ng) ng = (int)meta[k] + 1; }
    }
    if (ng > 4096 || !(g = kmalloc((uint32_t)ng * (uint32_t)sizeof *g))) { ng = 0; goto out; }
    memset(g, 0, (size_t)ng * sizeof *g);
    for (; have < ng && !b->over; have++) for (int k = 0; k < 5; k++) if (read_code(b, &g[have].h[k], k == 0 ? 280 + (cb ? 1 << cb : 0) : k == 4 ? 40 : 256)) goto out;
    if (have < ng || !(o = kmalloc(n * 4))) goto out;
    if (cb) { if (!(cache = kmalloc(4u << cb))) goto out; memset(cache, 0, (size_t)4 << cb); }
    ok = 1;
    for (int x = 0, y = 0; i < n;) {
        const struct group *q = &g[meta ? meta[(y >> mb) * mw + (x >> mb)] : 0];
        if (b->over > 8) { memset(o + i, 0, (size_t)(n - i) * 4); break; }      /* файл обірвано: решта прозора */
        int s = sym(b, &q->h[0]); uint32_t c, len = 1;
        if (s < 256) { uint32_t r = (uint32_t)sym(b, &q->h[1]), bl = (uint32_t)sym(b, &q->h[2]), a = (uint32_t)sym(b, &q->h[3]); c = a << 24 | r << 16 | (uint32_t)s << 8 | bl; }
        else if (s >= 280) c = cache && s - 280 < 1 << cb ? cache[s - 280] : 0;
        else {
            len = prefix(b, s - 256);
            uint32_t d = prefix(b, sym(b, &q->h[4]));
            if (d > 120) d -= 120; else { int t = dm[d - 1][0] + dm[d - 1][1] * w; d = t < 1 ? 1 : (uint32_t)t; }
            if (d > i) { ok = 0; break; }
            if (len > n - i) len = n - i;
            for (uint32_t k = 0; k < len; k++) { c = o[i + k] = o[i + k - d]; if (cache) cache[(0x1e35a7bdu * c) >> (32 - cb)] = c; }
            i += len; x += (int)len;
            while (x >= w) { x -= w; y++; }
            continue;
        }
        o[i++] = c;
        if (cache) cache[(0x1e35a7bdu * c) >> (32 - cb)] = c;
        if (++x == w) { x = 0; y++; }
    }
out:
    if (g) for (int k = 0; k < ng; k++) for (int j = 0; j < 5; j++) kfree(g[k].h[j].sym);
    kfree(g); kfree(meta); kfree(cache);
    if (!ok) { kfree(o); o = 0; }
    return o;
}
static uint32_t addp(uint32_t a, uint32_t b) { return (((a & 0xFF00FF00) + (b & 0xFF00FF00)) & 0xFF00FF00) | (((a & 0xFF00FF) + (b & 0xFF00FF)) & 0xFF00FF); }
static uint32_t avg(uint32_t a, uint32_t b) { return (((a ^ b) & 0xFEFEFEFE) >> 1) + (a & b); }
static int ch(uint32_t v, int s) { return (int)(v >> s & 255); }
static int dist(uint32_t a, uint32_t b) { int r = 0; for (int s = 0; s < 32; s += 8) { int d = ch(a, s) - ch(b, s); r += d < 0 ? -d : d; } return r; }
static uint32_t predict(int m, uint32_t L, uint32_t T, uint32_t TR, uint32_t TL) {
    uint32_t r = 0, a;
    switch (m) {
    case 1: return L;
    case 2: return T;
    case 3: return TR;
    case 4: return TL;
    case 5: return avg(avg(L, TR), T);
    case 6: return avg(L, TL);
    case 7: return avg(L, T);
    case 8: return avg(TL, T);
    case 9: return avg(T, TR);
    case 10: return avg(avg(L, TL), avg(T, TR));
    case 11: return dist(T, TL) < dist(L, TL) ? L : T;       /* |L+T-TL - L| = |T-TL| */
    case 12: for (int s = 0; s < 32; s += 8) r |= (uint32_t)clamp(ch(L, s) + ch(T, s) - ch(TL, s)) << s; return r;
    case 13: a = avg(L, T); for (int s = 0; s < 32; s += 8) r |= (uint32_t)clamp(ch(a, s) + (ch(a, s) - ch(TL, s)) / 2) << s; return r;
    default: return 0xFF000000;
    }
}
static uint32_t *lossless(struct br *b, int w, int h) {      /* потік після заголовка розміру; 0 = помилка */
    struct { int type, bits, w; uint32_t *d; } t[4]; int n = 0, seen = 0, fw = w; uint32_t *p = 0;
    while (bits(b, 1)) {
        int k = (int)bits(b, 2);
        if (seen >> k & 1 || n == 4) goto fail;
        seen |= 1 << k;
        t[n].type = k; t[n].w = w; t[n].bits = 0; t[n].d = 0;
        if (k < 2) { t[n].bits = (int)bits(b, 3) + 2; int m = (1 << t[n].bits) - 1; if (!(t[n].d = entropy(b, (w + m) >> t[n].bits, (h + m) >> t[n].bits, 0, 0))) goto fail; }
        if (k == 3) {
            int c = (int)bits(b, 8) + 1; uint32_t *e = entropy(b, c, 1, 0, 0);
            if (!e || !(t[n].d = kmalloc(256 * 4))) { kfree(e); goto fail; }
            memset(t[n].d, 0, 1024);
            for (int i = 0; i < c; i++) t[n].d[i] = i ? addp(t[n].d[i - 1], e[i]) : e[0];
            kfree(e);
            t[n].bits = c <= 2 ? 3 : c <= 4 ? 2 : c <= 16 ? 1 : 0;
            w = (w + (1 << t[n].bits) - 1) >> t[n].bits;
        }
        n++;
        if (b->over) goto fail;
    }
    if (!(p = entropy(b, w, h, 1, 0))) goto fail;
    while (n--) {
        int W = t[n].w, bs = t[n].bits, tw = (W + (1 << bs) - 1) >> bs; uint32_t *d = t[n].d;
        if (t[n].type == 0) {
            for (int y = 0; y < h; y++) for (int x = 0; x < W; x++) {
                uint32_t *q = p + (size_t)y * (size_t)W + x;
                *q = addp(*q, !y ? (x ? q[-1] : 0xFF000000) : !x ? q[-W] : predict((int)(d[(y >> bs) * tw + (x >> bs)] >> 8 & 15), q[-1], q[-W], q[1 - W], q[-W - 1]));      /* праворуч від краю - перший піксель цього ж рядка */
            }
        } else if (t[n].type == 1) {
            for (int y = 0; y < h; y++) for (int x = 0; x < W; x++) {
                uint32_t *q = p + (size_t)y * (size_t)W + x, c = d[(y >> bs) * tw + (x >> bs)];
                int g = (int8_t)(*q >> 8), r = ch(*q, 16) + (((int8_t)c * g) >> 5), bl = ch(*q, 0) + (((int8_t)(c >> 8) * g) >> 5);
                bl += ((int8_t)(c >> 16) * (int8_t)r) >> 5;
                *q = (*q & 0xFF00FF00) | (uint32_t)(r & 255) << 16 | (uint32_t)(bl & 255);
            }
        } else if (t[n].type == 2) { for (uint32_t i = 0; i < (uint32_t)W * (uint32_t)h; i++) { uint32_t g = p[i] >> 8 & 255; p[i] = addp(p[i], g << 16 | g); } }
        else {
            uint32_t *o = kmalloc((uint32_t)W * (uint32_t)h * 4);
            if (!o) { n++; goto fail; }
            int per = (1 << bs) - 1, wd = 8 >> bs;
            for (int y = 0; y < h; y++) for (int x = 0; x < W; x++) o[(size_t)y * (size_t)W + x] = d[(p[(size_t)y * (size_t)tw + (x >> bs)] >> 8 & 255) >> ((x & per) * wd) & ((1u << wd) - 1)];
            kfree(p); p = o;
        }
        kfree(t[n].d); t[n].d = 0;
    }
    (void)fw;
    return p;
fail:
    while (n-- > 0) kfree(t[n].d);
    kfree(p);
    return 0;
}

/* ================= VP8 ================= */
struct bd { const uint8_t *p, *e; uint32_t v, range; int n; };      /* арифметичний декодер: v - n зайвих біт під поточним вікном */
static void bd_init(struct bd *b, const uint8_t *p, const uint8_t *e) { b->p = p; b->e = e; b->v = 0; b->n = -8; b->range = 255; for (int i = 0; i < 2; i++) { b->v = b->v << 8 | (b->p < b->e ? *b->p++ : 0); b->n += 8; } }
static int bit(struct bd *b, int prob) {
    uint32_t split = 1 + (((b->range - 1) * (uint32_t)prob) >> 8);
    if (b->n < 0) { b->v = b->v << 8 | (b->p < b->e ? *b->p++ : 0); b->n += 8; }
    uint32_t big = split << b->n; int r = b->v >= big;
    if (r) { b->v -= big; b->range -= split; } else b->range = split;
    while (b->range < 128) { b->range <<= 1; if (--b->n < 0) { b->v = b->v << 8 | (b->p < b->e ? *b->p++ : 0); b->n += 8; } }
    return r;
}
static int lit(struct bd *b, int k) { int v = 0; while (k--) v = v << 1 | bit(b, 128); return v; }
static int slit(struct bd *b, int k) { int v = lit(b, k); return bit(b, 128) ? -v : v; }      /* величина, потім знак */
static int opt(struct bd *b, int k) { return bit(b, 128) ? slit(b, k) : 0; }

struct mb { uint8_t ymode, uvmode, seg, skip, nocoef; };
struct vp8 {
    int w, h, mw, mh, ys, us;
    uint8_t *y, *u, *v; struct mb *mb;
    uint8_t *atop, *nzt;                                     /* режими підблоків над поточним рядком; ненульові коефіцієнти зверху (9 на макроблок) */
    uint8_t prob[4][8][3][11];
    int segon, segmap, segabs, sq[4], sl[4], segp[3], simple, level, sharp, adj, refd, moded;
    int dq[4][3][2];
};
enum { DC_PRED, V_PRED, H_PRED, TM_PRED, B_PRED };
static const uint8_t zz[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };

static int coeffs(struct bd *b, uint8_t (*p)[3][11], int ctx, int i, const int *dq, int16_t *o) {      /* повертає номер після останнього прочитаного */
    static const uint8_t band[17] = { 0, 1, 2, 3, 6, 4, 5, 6, 6, 6, 6, 6, 6, 6, 6, 7, 0 };
    static const uint8_t c3[] = { 173, 148, 140, 0 }, c4[] = { 176, 155, 140, 135, 0 }, c5[] = { 180, 157, 141, 134, 130, 0 }, c6[] = { 254, 254, 243, 230, 196, 177, 153, 140, 133, 130, 129, 0 };
    static const uint8_t *const cat[4] = { c3, c4, c5, c6 };
    const uint8_t *q = p[band[i]][ctx];
    for (; i < 16; i++) {
        int v;
        if (!bit(b, q[0])) return i;
        while (!bit(b, q[1])) { if (++i == 16) return 16; q = p[band[i]][0]; }
        ctx = 2;
        if (!bit(b, q[2])) { v = 1; ctx = 1; }
        else if (!bit(b, q[3])) v = !bit(b, q[4]) ? 2 : 3 + bit(b, q[5]);
        else if (!bit(b, q[6])) { if (!bit(b, q[7])) v = 5 + bit(b, 159); else { v = 7 + 2 * bit(b, 165); v += bit(b, 145); } }
        else { int b1 = bit(b, q[8]), k = 2 * b1 + bit(b, q[9 + b1]); v = 0; for (const uint8_t *t = cat[k]; *t; t++) v += v + bit(b, *t); v += 3 + (8 << k); }
        q = p[band[i + 1]][ctx];
        o[zz[i]] = (int16_t)((bit(b, 128) ? -v : v) * dq[i > 0]);
    }
    return 16;
}
static void iwht(const int16_t *in, int16_t *out) {           /* out - кожен 16-й: DC шістнадцяти блоків */
    int t[16];
    for (int i = 0; i < 4; i++) { int a = in[i] + in[12 + i], b = in[4 + i] + in[8 + i], c = in[4 + i] - in[8 + i], d = in[i] - in[12 + i]; t[i] = a + b; t[4 + i] = c + d; t[8 + i] = a - b; t[12 + i] = d - c; }
    for (int i = 0; i < 4; i++) {
        int *p = t + i * 4, a = p[0] + p[3], b = p[1] + p[2], c = p[1] - p[2], d = p[0] - p[3];
        out[i * 64] = (int16_t)((a + b + 3) >> 3); out[i * 64 + 16] = (int16_t)((c + d + 3) >> 3); out[i * 64 + 32] = (int16_t)((a - b + 3) >> 3); out[i * 64 + 48] = (int16_t)((d - c + 3) >> 3);
    }
}
static int m1(int v) { return v + ((v * 20091) >> 16); }
static int m2(int v) { return (v * 35468) >> 16; }
static void idct_add(const int16_t *in, uint8_t *o, int st) {
    int t[16];
    for (int i = 0; i < 4; i++) { int a = in[i] + in[8 + i], b = in[i] - in[8 + i], c = m2(in[4 + i]) - m1(in[12 + i]), d = m1(in[4 + i]) + m2(in[12 + i]); t[i] = a + d; t[12 + i] = a - d; t[4 + i] = b + c; t[8 + i] = b - c; }
    for (int i = 0; i < 4; i++, o += st) {
        int *p = t + i * 4, a = p[0] + p[2], b = p[0] - p[2], c = m2(p[1]) - m1(p[3]), d = m1(p[1]) + m2(p[3]);
        o[0] = clamp(o[0] + ((a + d + 4) >> 3)); o[3] = clamp(o[3] + ((a - d + 4) >> 3)); o[1] = clamp(o[1] + ((b + c + 4) >> 3)); o[2] = clamp(o[2] + ((b - c + 4) >> 3));
    }
}
static void pred_block(uint8_t *o, int st, int n, int mode, int mx, int my) {      /* 16x16 або 8x8; сусіди - просто в площині */
    uint8_t A[17], L[16], *T = A + 1;                        /* T[-1] - кут */
    for (int i = -1; i < n; i++) T[i] = my ? (i < 0 && !mx ? 129 : o[i - st]) : 127;
    for (int i = 0; i < n; i++) L[i] = mx ? o[i * st - 1] : 129;
    int dc = 0, sh = n == 16 ? 3 : 2;
    if (mode == DC_PRED) {
        if (my) for (int i = 0; i < n; i++) dc += T[i];
        if (mx) for (int i = 0; i < n; i++) dc += L[i];
        if (mx && my) sh++;
        dc = mx || my ? (dc + (1 << sh)) >> (sh + 1) : 128;
    }
    for (int y = 0; y < n; y++, o += st) {
        if (mode == DC_PRED) memset(o, dc, (size_t)n);
        else if (mode == V_PRED) memcpy(o, T, (size_t)n);
        else if (mode == H_PRED) memset(o, L[y], (size_t)n);
        else for (int x = 0; x < n; x++) o[x] = clamp(L[y] + T[x] - T[-1]);
    }
}
#define A3(x, y, z) ((uint8_t)(((x) + 2 * (y) + (z) + 2) >> 2))
#define A2(x, y) ((uint8_t)(((x) + (y) + 1) >> 1))
static void pred4(uint8_t *o, int st, int mode, const uint8_t *E) {      /* E[0..3] - ліворуч знизу вгору, E[4] - кут, E[5..12] - зверху і зверху-праворуч */
    const uint8_t *A = E + 5; uint8_t L[4] = { E[3], E[2], E[1], E[0] };
#define B(r, c) o[(r) * st + (c)]
#define E3(i) A3(E[(i) - 1], E[i], E[(i) + 1])
#define E2(i) A2(E[i], E[(i) + 1])
#define T3(i) A3(A[(i) - 1], A[i], A[(i) + 1])
#define T2(i) A2(A[i], A[(i) + 1])
    int v = 4;
    switch (mode) {
    case 0: for (int i = 0; i < 4; i++) v += A[i] + L[i]; for (int r = 0; r < 4; r++) memset(o + r * st, v >> 3, 4); break;
    case 1: for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) B(r, c) = clamp(L[r] + A[c] - A[-1]); break;
    case 2: for (int c = 0; c < 4; c++) { uint8_t t = T3(c); for (int r = 0; r < 4; r++) B(r, c) = t; } break;
    case 3: memset(o, A3(A[-1], L[0], L[1]), 4); memset(o + st, A3(L[0], L[1], L[2]), 4); memset(o + 2 * st, A3(L[1], L[2], L[3]), 4); memset(o + 3 * st, A3(L[2], L[3], L[3]), 4); break;
    case 4: B(0, 0) = T3(1); B(0, 1) = B(1, 0) = T3(2); B(0, 2) = B(1, 1) = B(2, 0) = T3(3); B(0, 3) = B(1, 2) = B(2, 1) = B(3, 0) = T3(4); B(1, 3) = B(2, 2) = B(3, 1) = T3(5); B(2, 3) = B(3, 2) = T3(6); B(3, 3) = A3(A[6], A[7], A[7]); break;
    case 5: B(3, 0) = E3(1); B(3, 1) = B(2, 0) = E3(2); B(3, 2) = B(2, 1) = B(1, 0) = E3(3); B(3, 3) = B(2, 2) = B(1, 1) = B(0, 0) = E3(4); B(2, 3) = B(1, 2) = B(0, 1) = E3(5); B(1, 3) = B(0, 2) = E3(6); B(0, 3) = E3(7); break;
    case 6: B(3, 0) = E3(2); B(2, 0) = E3(3); B(3, 1) = B(1, 0) = E3(4); B(2, 1) = B(0, 0) = E2(4); B(3, 2) = B(1, 1) = E3(5); B(2, 2) = B(0, 1) = E2(5); B(3, 3) = B(1, 2) = E3(6); B(2, 3) = B(0, 2) = E2(6); B(1, 3) = E3(7); B(0, 3) = E2(7); break;
    case 7: B(0, 0) = T2(0); B(1, 0) = T3(1); B(2, 0) = B(0, 1) = T2(1); B(1, 1) = B(3, 0) = T3(2); B(2, 1) = B(0, 2) = T2(2); B(3, 1) = B(1, 2) = T3(3); B(2, 2) = B(0, 3) = T2(3); B(3, 2) = B(1, 3) = T3(4); B(2, 3) = T3(5); B(3, 3) = T3(6); break;
    case 8: B(3, 0) = E2(0); B(3, 1) = E3(1); B(2, 0) = B(3, 2) = E2(1); B(2, 1) = B(3, 3) = E3(2); B(2, 2) = B(1, 0) = E2(2); B(2, 3) = B(1, 1) = E3(3); B(1, 2) = B(0, 0) = E2(3); B(1, 3) = B(0, 1) = E3(4); B(0, 2) = E3(5); B(0, 3) = E3(6); break;
    default: B(0, 0) = A2(L[0], L[1]); B(0, 1) = A3(L[0], L[1], L[2]); B(0, 2) = B(1, 0) = A2(L[1], L[2]); B(0, 3) = B(1, 1) = A3(L[1], L[2], L[3]); B(1, 2) = B(2, 0) = A2(L[2], L[3]); B(1, 3) = B(2, 1) = A3(L[2], L[3], L[3]); B(2, 2) = B(2, 3) = B(3, 0) = B(3, 1) = B(3, 2) = B(3, 3) = L[3]; break;
    }
}
static void macroblock(struct vp8 *s, struct bd *b, int mx, int my, const uint8_t *bm, uint8_t *nzl) {
    struct mb *m = &s->mb[my * s->mw + mx];
    int16_t c[25 * 16]; int n[25], i4 = m->ymode == B_PRED, first = 0, any = 0; uint8_t *nzt = s->nzt + mx * 9;
    const int (*dq)[2] = (const int (*)[2])s->dq[s->segon ? m->seg : 0];
    memset(c, 0, sizeof c); memset(n, 0, sizeof n);
    if (m->skip) { memset(nzt, 0, 8); memset(nzl, 0, 8); if (!i4) nzt[8] = nzl[8] = 0; }
    else {
        if (!i4) {
            int k = coeffs(b, s->prob[1], nzt[8] + nzl[8], 0, dq[1], c + 24 * 16);
            nzt[8] = nzl[8] = k > 0; any |= k > 0; first = 1;
            iwht(c + 24 * 16, c);
        }
        for (int i = 0; i < 16; i++) { uint8_t *t = &nzt[i & 3], *l = &nzl[i >> 2]; n[i] = coeffs(b, s->prob[i4 ? 3 : 0], *t + *l, first, dq[0], c + i * 16); *t = *l = n[i] > first; any |= n[i] > first; }
        for (int i = 16; i < 24; i++) { int p = i >= 20 ? 6 : 4; uint8_t *t = &nzt[p + (i & 1)], *l = &nzl[p + (i >> 1 & 1)]; n[i] = coeffs(b, s->prob[2], *t + *l, 0, dq[2], c + i * 16); *t = *l = n[i] > 0; any |= n[i] > 0; }
    }
    m->nocoef = !any && !i4;
    uint8_t *y = s->y + my * 16 * s->ys + mx * 16;
    if (!i4) { pred_block(y, s->ys, 16, m->ymode, mx, my); for (int i = 0; i < 16; i++) idct_add(c + i * 16, y + (i >> 2) * 4 * s->ys + (i & 3) * 4, s->ys); }
    else {
        uint8_t tr[4];
        for (int i = 0; i < 4; i++) tr[i] = !my ? 127 : mx + 1 < s->mw ? y[16 + i - s->ys] : y[15 - s->ys];
        for (int i = 0; i < 16; i++) {
            int r = i >> 2, q = i & 3; uint8_t *o = y + r * 4 * s->ys + q * 4, E[13];
            for (int k = 0; k < 4; k++) E[3 - k] = mx || q ? o[k * s->ys - 1] : 129;
            for (int k = -1; k < 4; k++) E[5 + k] = my || r ? (k < 0 && !mx && !q ? 129 : o[k - s->ys]) : 127;
            for (int k = 0; k < 4; k++) E[9 + k] = q == 3 ? tr[k] : my || r ? o[4 + k - s->ys] : 127;
            pred4(o, s->ys, bm[i], E);
            if (n[i]) idct_add(c + i * 16, o, s->ys);
        }
    }
    for (int p = 0; p < 2; p++) {
        uint8_t *o = (p ? s->v : s->u) + my * 8 * s->us + mx * 8;
        pred_block(o, s->us, 8, m->uvmode, mx, my);
        for (int i = 0; i < 4; i++) if (n[16 + p * 4 + i]) idct_add(c + (16 + p * 4 + i) * 16, o + (i >> 1) * 4 * s->us + (i & 1) * 4, s->us);
    }
}
/* ---- згладжування меж блоків ---- */
static int c8(int v) { return v < -128 ? -128 : v > 127 ? 127 : v; }
static int ab(int v) { return v < 0 ? -v : v; }
#define S(p) ((int)(p) - 128)
#define US(v) ((uint8_t)(c8(v) + 128))
static int adjust(int outer, uint8_t *p, int d) {
    int p1 = S(p[-2 * d]), p0 = S(p[-d]), q0 = S(p[0]), q1 = S(p[d]), a = c8((outer ? c8(p1 - q1) : 0) + 3 * (q0 - p0)), b = c8(a + 3) >> 3;
    a = c8(a + 4) >> 3;
    p[0] = US(q0 - a); p[-d] = US(p0 + b);
    return a;
}
static void edge(uint8_t *p, int d, int step, int n, int E, int I, int hev, int kind) {      /* kind: 0 проста, 1 між макроблоками, 2 між підблоками */
    for (; n--; p += step) {
        int p1 = p[-2 * d], p0 = p[-d], q0 = p[0], q1 = p[d];
        if (ab(p0 - q0) * 2 + ab(p1 - q1) / 2 > E) continue;
        if (!kind) { adjust(1, p, d); continue; }
        int p2 = p[-3 * d], p3 = p[-4 * d], q2 = p[2 * d], q3 = p[3 * d];
        if (ab(p3 - p2) > I || ab(p2 - p1) > I || ab(p1 - p0) > I || ab(q3 - q2) > I || ab(q2 - q1) > I || ab(q1 - q0) > I) continue;
        int hv = ab(p1 - p0) > hev || ab(q1 - q0) > hev;
        if (kind == 2) { int a = (adjust(hv, p, d) + 1) >> 1; if (!hv) { p[d] = US(S(q1) - a); p[-2 * d] = US(S(p1) + a); } continue; }
        if (hv) { adjust(1, p, d); continue; }
        int w = c8(c8(S(p1) - S(q1)) + 3 * (S(q0) - S(p0))), a = c8((27 * w + 63) >> 7);
        p[0] = US(S(q0) - a); p[-d] = US(S(p0) + a);
        a = c8((18 * w + 63) >> 7); p[d] = US(S(q1) - a); p[-2 * d] = US(S(p1) + a);
        a = c8((9 * w + 63) >> 7); p[2 * d] = US(S(q2) - a); p[-3 * d] = US(S(p2) + a);
    }
}
static void loop_filter(struct vp8 *s) {
    if (!s->level) return;
    for (int my = 0; my < s->mh; my++) for (int mx = 0; mx < s->mw; mx++) {
        const struct mb *m = &s->mb[my * s->mw + mx];
        int l = s->level;
        if (s->segon) l = s->segabs ? s->sl[m->seg] : l + s->sl[m->seg];
        l = l < 0 ? 0 : l > 63 ? 63 : l;
        if (s->adj) { l += s->refd; if (m->ymode == B_PRED) l += s->moded; l = l < 0 ? 0 : l > 63 ? 63 : l; }
        if (!l) continue;
        int I = l, hev = l >= 40 ? 2 : l >= 15;
        if (s->sharp) { I >>= s->sharp > 4 ? 2 : 1; if (I > 9 - s->sharp) I = 9 - s->sharp; }
        if (!I) I = 1;
        int em = (l + 2) * 2 + I, es = l * 2 + I, k = s->simple ? 0 : 1, ys = s->ys, us = s->us;
        uint8_t *y = s->y + my * 16 * ys + mx * 16, *c[2] = { s->u + my * 8 * us + mx * 8, s->v + my * 8 * us + mx * 8 };
        if (mx) { edge(y, 1, ys, 16, em, I, hev, k); if (k) for (int p = 0; p < 2; p++) edge(c[p], 1, us, 8, em, I, hev, 1); }
        if (!m->nocoef) { for (int i = 4; i < 16; i += 4) edge(y + i, 1, ys, 16, es, I, hev, k * 2); if (k) for (int p = 0; p < 2; p++) edge(c[p] + 4, 1, us, 8, es, I, hev, 2); }
        if (my) { edge(y, ys, 1, 16, em, I, hev, k); if (k) for (int p = 0; p < 2; p++) edge(c[p], us, 1, 8, em, I, hev, 1); }
        if (!m->nocoef) { for (int i = 4; i < 16; i += 4) edge(y + i * ys, ys, 1, 16, es, I, hev, k * 2); if (k) for (int p = 0; p < 2; p++) edge(c[p] + 4 * us, us, 1, 8, es, I, hev, 2); }
    }
}
static int bmode(struct bd *b, const uint8_t *p) {            /* 0 DC, 1 TM, 2 VE, 3 HE, 4 LD, 5 RD, 6 VR, 7 VL, 8 HD, 9 HU */
    if (!bit(b, p[0])) return 0;
    if (!bit(b, p[1])) return 1;
    if (!bit(b, p[2])) return 2;
    if (!bit(b, p[3])) return !bit(b, p[4]) ? 3 : !bit(b, p[5]) ? 5 : 6;
    if (!bit(b, p[6])) return 4;
    if (!bit(b, p[7])) return 7;
    return !bit(b, p[8]) ? 8 : 9;
}
static void vp8_free(struct vp8 *s) { if (!s) return; kfree(s->y); kfree(s->mb); kfree(s->atop); kfree(s); }
static struct vp8 *vp8_open(const uint8_t *d, uint32_t n) {   /* розпакувати ключовий кадр цілком */
    if (n < 10 || (d[0] & 1) || d[3] != 0x9D || d[4] != 1 || d[5] != 0x2A) return 0;
    uint32_t p0 = le24(d) >> 5;
    struct vp8 *s = kmalloc(sizeof *s);
    if (!s) return 0;
    memset(s, 0, sizeof *s);
    s->w = (int)(le16(d + 6) & 0x3FFF); s->h = (int)(le16(d + 8) & 0x3FFF);
    s->mw = (s->w + 15) >> 4; s->mh = (s->h + 15) >> 4;
    s->ys = s->mw * 16; s->us = s->mw * 8;
    const uint8_t *e = d + n, *q = d + 10;
    if (!s->w || !s->h || p0 > n - 10 || (uint32_t)s->ys * (uint32_t)s->mh * 16 > 2 * MAX_PX) { vp8_free(s); return 0; }
    uint32_t yn = (uint32_t)s->ys * (uint32_t)s->mh * 16;
    s->y = kmalloc(yn + yn / 2); s->mb = kmalloc((uint32_t)(s->mw * s->mh) * (uint32_t)sizeof *s->mb); s->atop = kmalloc((uint32_t)s->mw * 13);
    if (!s->y || !s->mb || !s->atop) { vp8_free(s); return 0; }
    s->u = s->y + yn; s->v = s->u + yn / 4; s->nzt = s->atop + s->mw * 4;
    memset(s->y, 128, yn + yn / 2); memset(s->mb, 0, (size_t)(s->mw * s->mh) * sizeof *s->mb); memset(s->atop, 0, (size_t)s->mw * 13);

    struct bd b, part[8];
    bd_init(&b, q, q + p0);
    lit(&b, 2);                                              /* простір кольорів, обмеження */
    s->segp[0] = s->segp[1] = s->segp[2] = 255;
    if ((s->segon = lit(&b, 1))) {
        s->segmap = lit(&b, 1);
        if (lit(&b, 1)) { s->segabs = lit(&b, 1); for (int i = 0; i < 4; i++) s->sq[i] = opt(&b, 7); for (int i = 0; i < 4; i++) s->sl[i] = opt(&b, 6); }
        if (s->segmap) for (int i = 0; i < 3; i++) if (lit(&b, 1)) s->segp[i] = lit(&b, 8);
    }
    s->simple = lit(&b, 1); s->level = lit(&b, 6); s->sharp = lit(&b, 3);
    if ((s->adj = lit(&b, 1)) && lit(&b, 1)) for (int i = 0; i < 8; i++) if (lit(&b, 1)) { int v = slit(&b, 6); if (i == 0) s->refd = v; if (i == 4) s->moded = v; }
    int np = 1 << lit(&b, 2), yac = lit(&b, 7), ydc = opt(&b, 4), y2dc = opt(&b, 4), y2ac = opt(&b, 4), uvdc = opt(&b, 4), uvac = opt(&b, 4);
#define QI(v) ((v) < 0 ? 0 : (v) > 127 ? 127 : (v))
    for (int i = 0; i < 4; i++) {
        int k = s->segon ? (s->segabs ? s->sq[i] : yac + s->sq[i]) : yac, (*t)[2] = s->dq[i];
        t[0][0] = dc_q[QI(k + ydc)]; t[0][1] = ac_q[QI(k)];
        t[1][0] = dc_q[QI(k + y2dc)] * 2; t[1][1] = ac_q[QI(k + y2ac)] * 155 / 100; if (t[1][1] < 8) t[1][1] = 8;
        t[2][0] = dc_q[QI(k + uvdc)]; if (t[2][0] > 132) t[2][0] = 132;
        t[2][1] = ac_q[QI(k + uvac)];
    }
    lit(&b, 1);
    for (int i = 0; i < 4; i++) for (int j = 0; j < 8; j++) for (int k = 0; k < 3; k++) for (int t = 0; t < 11; t++) s->prob[i][j][k][t] = bit(&b, coeff_update[i][j][k][t]) ? (uint8_t)lit(&b, 8) : coeff_default[i][j][k][t];
    int noskip = lit(&b, 1), pskip = noskip ? lit(&b, 8) : 0;

    q += p0;
    const uint8_t *data = q + 3 * (np - 1);
    if (data > e) { vp8_free(s); return 0; }
    for (int i = 0; i < np; i++) { uint32_t len = i + 1 < np ? le24(q + 3 * i) : (uint32_t)(e - data); if (len > (uint32_t)(e - data)) len = (uint32_t)(e - data); bd_init(&part[i], data, data + len); data += len; }

    for (int my = 0; my < s->mh; my++) {
        uint8_t left[4] = { 0, 0, 0, 0 }, nzl[9]; memset(nzl, 0, sizeof nzl);
        for (int mx = 0; mx < s->mw; mx++) {
            struct mb *m = &s->mb[my * s->mw + mx]; uint8_t bm[16], *top = s->atop + mx * 4;
            if (s->segmap) m->seg = (uint8_t)(!bit(&b, s->segp[0]) ? bit(&b, s->segp[1]) : 2 + bit(&b, s->segp[2]));
            m->skip = (uint8_t)(noskip ? bit(&b, pskip) : 0);
            if (!bit(&b, 145)) {
                m->ymode = B_PRED;
                for (int i = 0; i < 16; i++) top[i & 3] = left[i >> 2] = bm[i] = (uint8_t)bmode(&b, kf_bmode_prob[top[i & 3]][left[i >> 2]]);
            } else {
                static const uint8_t as[4] = { 0, 2, 3, 1 };      /* яким режимом підблока вважати 16x16 */
                m->ymode = (uint8_t)(!bit(&b, 156) ? (bit(&b, 163) ? V_PRED : DC_PRED) : bit(&b, 128) ? TM_PRED : H_PRED);
                memset(top, as[m->ymode], 4); memset(left, as[m->ymode], 4);
            }
            m->uvmode = (uint8_t)(!bit(&b, 142) ? DC_PRED : !bit(&b, 114) ? V_PRED : bit(&b, 183) ? TM_PRED : H_PRED);
            macroblock(s, &part[my & (np - 1)], mx, my, bm, nzl);
        }
    }
    loop_filter(s);
    return s;
}
static void vp8_row(const struct vp8 *s, int y, uint32_t *o) {      /* YUV -> RGB; колір збільшуємо згладжено (9-3-3-1) */
    const uint8_t *Y = s->y + y * s->ys; int ch_ = (s->h + 1) >> 1, cw = (s->w + 1) >> 1, near = y >> 1, far = y & 1 ? near + 1 : near - 1;
    if (far < 0) far = 0;
    if (far >= ch_) far = ch_ - 1;
    const uint8_t *un = s->u + near * s->us, *uf = s->u + far * s->us, *vn = s->v + near * s->us, *vf = s->v + far * s->us;
    for (int x = 0; x < s->w; x++) {
        int a = x >> 1, b = x & 1 ? a + 1 : a - 1;
        if (b < 0) b = 0;
        if (b >= cw) b = cw - 1;
        int u = (9 * un[a] + 3 * un[b] + 3 * uf[a] + uf[b] + 8) >> 4, v = (9 * vn[a] + 3 * vn[b] + 3 * vf[a] + vf[b] + 8) >> 4, l = (Y[x] * 19077) >> 8;
        int r = (l + ((v * 26149) >> 8) - 14234) >> 6, g = (l - ((u * 6419) >> 8) - ((v * 13320) >> 8) + 8708) >> 6, bl = (l + ((u * 33050) >> 8) - 17685) >> 6;
        o[x] = 0xFF000000u | (uint32_t)clamp(r) << 16 | (uint32_t)clamp(g) << 8 | clamp(bl);
    }
}

/* ================= контейнер ================= */
struct parts { const uint8_t *vp8, *vp8l, *alph; uint32_t nv, nl, na; };
static void chunks(const uint8_t *d, uint32_t n, struct parts *p, int depth) {
    for (uint32_t i = 0; i + 8 <= n;) {
        uint32_t len = le32(d + i + 4); const uint8_t *q = d + i + 8;
        if (len > n - i - 8) len = n - i - 8;                 /* обірваний файл */
        if (!memcmp(d + i, "VP8 ", 4) && !p->vp8) { p->vp8 = q; p->nv = len; return; }
        if (!memcmp(d + i, "VP8L", 4) && !p->vp8l) { p->vp8l = q; p->nl = len; return; }
        if (!memcmp(d + i, "ALPH", 4)) { p->alph = q; p->na = len; }
        if (!memcmp(d + i, "ANMF", 4) && len > 16 && !depth) { chunks(q + 16, len - 16, p, 1); return; }
        i += 8 + len + (len & 1);
        if (len > n) return;
    }
}
static int open_parts(const uint8_t *d, uint32_t n, struct parts *p, int *w, int *h) {
    memset(p, 0, sizeof *p);
    if (n < 30 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WEBP", 4)) return -1;
    chunks(d + 12, n - 12, p, 0);
    if (p->vp8 && p->nv >= 10) { *w = (int)(le16(p->vp8 + 6) & 0x3FFF); *h = (int)(le16(p->vp8 + 8) & 0x3FFF); }
    else if (p->vp8l && p->nl >= 5 && p->vp8l[0] == 0x2F) { uint32_t v = le32(p->vp8l + 1); *w = (int)(v & 0x3FFF) + 1; *h = (int)(v >> 14 & 0x3FFF) + 1; }
    else return -1;
    return *w > 0 && *h > 0 && (uint32_t)*w * (uint32_t)*h <= MAX_PX ? 0 : -1;
}
int webp_size(const uint8_t *d, uint32_t n, int *w, int *h) { struct parts p; return open_parts(d, n, &p, w, h); }

static uint8_t *alpha(const struct parts *p, int w, int h) {  /* канал прозорості; 0 = немає або пошкоджений */
    if (!p->alph || p->na < 2) return 0;
    uint32_t n = (uint32_t)w * (uint32_t)h; int f = p->alph[0] >> 2 & 3;
    uint8_t *a = kmalloc(n);
    if (!a) return 0;
    if ((p->alph[0] & 3) == 0) { uint32_t k = p->na - 1 < n ? p->na - 1 : n; memcpy(a, p->alph + 1, k); memset(a + k, 255, n - k); }
    else {
        struct br b = { p->alph + 1, p->alph + p->na, 0, 0, 0 };
        uint32_t *t = lossless(&b, w, h);
        if (!t) { kfree(a); return 0; }
        for (uint32_t i = 0; i < n; i++) a[i] = (uint8_t)(t[i] >> 8);
        kfree(t);
    }
    if (f) for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        uint8_t *q = a + (size_t)y * (size_t)w + x;
        int P = !x && !y ? 0 : !y ? q[-1] : !x ? q[-w] : f == 1 ? q[-1] : f == 2 ? q[-w] : clamp(q[-1] + q[-w] - q[-w - 1]);
        *q = (uint8_t)(*q + P);
    }
    return a;
}
int webp_decode(const uint8_t *d, uint32_t n, int (*open)(void *, int, int), void (*row)(void *, const uint32_t *), void *u) {
    struct parts p; int w, h, r = -1;
    if (open_parts(d, n, &p, &w, &h)) return -1;
    if (p.vp8l) {
        struct br b = { p.vp8l + 5, p.vp8l + p.nl, 0, 0, 0 };
        int op = !(p.vp8l[4] >> 4 & 1);                      /* прозорість не використано */
        uint32_t *px = lossless(&b, w, h);
        if (px && !open(u, w, h)) {
            for (int y = 0; y < h; y++) { uint32_t *q = px + (size_t)y * (size_t)w; if (op) for (int x = 0; x < w; x++) q[x] |= 0xFF000000u; row(u, q); }
            r = 0;
        }
        kfree(px);
        return r;
    }
    struct vp8 *s = vp8_open(p.vp8, p.nv);
    uint32_t *line = s ? kmalloc((uint32_t)w * 4) : 0;
    if (line && !open(u, w, h)) {
        uint8_t *a = alpha(&p, w, h);
        for (int y = 0; y < h; y++) {
            vp8_row(s, y, line);
            if (a) for (int x = 0; x < w; x++) line[x] = (line[x] & 0xFFFFFF) | (uint32_t)a[(size_t)y * (size_t)w + x] << 24;
            row(u, line);
        }
        kfree(a);
        r = 0;
    }
    kfree(line); vp8_free(s);
    return r;
}
