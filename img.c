/* Декодери картинок. Дані приходять з мережі, тож жодному полю файлу не віримо: усі індекси перевіряються,
 * а пошкоджений файл дає або частину картинки, або помилку. Лише цілі числа - ядро збирається без SSE. */
#include "img.h"
#include "inflate.h"
#include "webp.h"
#include "mem.h"
#include "klib.h"

#define MAX_PIXELS (3u * 1024 * 1024)                    /* стільки пікселів лишаємо від картинки в пам'яті */
#define MAX_RAW    (96u * 1024 * 1024)

/* ================= bitmap ================= */
struct bitmap *bm_new(int w, int h) {
    if (w < 1 || h < 1 || w > IMG_SIDE || h > IMG_SIDE || (uint64_t)w * (uint64_t)h > 32u * 1024 * 1024) return 0;
    uint32_t n = (uint32_t)w * (uint32_t)h * 4;
    struct bitmap *b = kmalloc((uint32_t)sizeof *b + n);
    if (!b) return 0;
    b->refs = 1; b->w = w; b->h = h;
    memset(b->px, 0, n);
    return b;
}
struct bitmap *bm_ref(struct bitmap *b) {
    uint32_t f = irq_save();
    if (b) b->refs++;
    irq_restore(f);
    return b;
}
void bm_unref(struct bitmap *b) {
    if (!b) return;
    uint32_t f = irq_save();
    int left = --b->refs;
    irq_restore(f);
    if (!left) kfree(b);
}
/* Зменшення - середнє по площі, збільшення - білінійне. Кольори зважуємо прозорістю. */
struct bitmap *bm_scale(struct bitmap *b, int w, int h) {
    if (w == b->w && h == b->h) return bm_ref(b);
    struct bitmap *o = bm_new(w, h);
    if (!o) return 0;
    for (int y = 0; y < h; y++) {
        uint32_t sy = (uint32_t)(((uint64_t)y * (uint64_t)b->h << 8) / (uint64_t)h), ey = (uint32_t)(((uint64_t)(y + 1) * (uint64_t)b->h << 8) / (uint64_t)h);
        if (ey - sy < 256) {                           /* збільшення: два сусідні рядки, центри пікселів збігаються */
            int64_t c = (int64_t)(sy + ey) / 2 - 128;
            if (c < 0) c = 0;
            if (c > (int64_t)(b->h - 1) << 8) c = (int64_t)(b->h - 1) << 8;
            sy = (uint32_t)c; ey = sy + 256;
        }
        for (int x = 0; x < w; x++) {
            uint32_t sx = (uint32_t)(((uint64_t)x * (uint64_t)b->w << 8) / (uint64_t)w), ex = (uint32_t)(((uint64_t)(x + 1) * (uint64_t)b->w << 8) / (uint64_t)w);
            if (ex - sx < 256) {
                int64_t c = (int64_t)(sx + ex) / 2 - 128;
                if (c < 0) c = 0;
                if (c > (int64_t)(b->w - 1) << 8) c = (int64_t)(b->w - 1) << 8;
                sx = (uint32_t)c; ex = sx + 256;
            }
            uint64_t a = 0, r = 0, g = 0, bl = 0, tot = 0;
            for (uint32_t j = sy >> 8; j << 8 < ey && j < (uint32_t)b->h; j++) {
                uint32_t y0 = j << 8 > sy ? j << 8 : sy, y1 = (j + 1) << 8 < ey ? (j + 1) << 8 : ey;
                const uint32_t *row = b->px + (size_t)j * (size_t)b->w;
                for (uint32_t i = sx >> 8; i << 8 < ex && i < (uint32_t)b->w; i++) {
                    uint32_t x0 = i << 8 > sx ? i << 8 : sx, x1 = (i + 1) << 8 < ex ? (i + 1) << 8 : ex, p = row[i];
                    uint64_t k = (uint64_t)(y1 - y0) * (x1 - x0), ka = k * (p >> 24);
                    tot += k; a += ka;
                    r += ka * ((p >> 16) & 255); g += ka * ((p >> 8) & 255); bl += ka * (p & 255);
                }
            }
            if (a) o->px[(size_t)y * (size_t)w + (size_t)x] = (uint32_t)(a / tot) << 24 | (uint32_t)(r / a) << 16 | (uint32_t)(g / a) << 8 | (uint32_t)(bl / a);
        }
    }
    return o;
}

/* ================= приймач рядків: зменшує великі картинки в k разів ================= */
struct sink { int w, h, k, y; struct bitmap *b; uint32_t *acc; };

static int want_w, want_h;                               /* до якого розміру картинку потім зменшать (декодери працюють в одній задачі) */
static int sink_open(struct sink *s, int w, int h) {
    memset(s, 0, sizeof *s);
    if (w < 1 || h < 1 || w > IMG_SIDE || h > IMG_SIDE) return -1;
    s->w = w; s->h = h; s->k = 1;
    while ((uint32_t)((w + s->k - 1) / s->k) * (uint32_t)((h + s->k - 1) / s->k) > MAX_PIXELS) s->k++;
    if (want_w > 0 && want_h > 0) while (w / (s->k + 1) >= want_w && h / (s->k + 1) >= want_h) s->k++;
    int ow = (w + s->k - 1) / s->k;
    s->b = bm_new(ow, (h + s->k - 1) / s->k);
    if (s->b && s->k > 1 && (s->acc = kmalloc((uint32_t)ow * 20))) memset(s->acc, 0, (size_t)ow * 20);
    if (!s->b || (s->k > 1 && !s->acc)) { bm_unref(s->b); s->b = 0; return -1; }
    return 0;
}
static void sink_row(struct sink *s, const uint32_t *row) {        /* рядки йдуть згори вниз */
    if (s->y >= s->h) return;
    int ow = s->b->w, oy = s->y / s->k;
    if (s->k == 1) memcpy(s->b->px + (size_t)oy * (size_t)ow, row, (size_t)ow * 4);
    else {
        for (int x = 0; x < s->w; x++) {
            uint32_t *c = s->acc + x / s->k * 5, p = row[x], a = p >> 24;
            c[0]++; c[1] += a; c[2] += a * ((p >> 16) & 255) / 255; c[3] += a * ((p >> 8) & 255) / 255; c[4] += a * (p & 255) / 255;
        }
        if (s->y % s->k == s->k - 1 || s->y == s->h - 1) {
            uint32_t *o = s->b->px + (size_t)oy * (size_t)ow;
            for (int x = 0; x < ow; x++) {
                uint32_t *c = s->acc + x * 5;
                if (c[1]) {
                    uint32_t v[3];
                    for (int i = 0; i < 3; i++) { v[i] = (uint32_t)((uint64_t)c[2 + i] * 255 / c[1]); if (v[i] > 255) v[i] = 255; }
                    o[x] = (c[1] / c[0]) << 24 | v[0] << 16 | v[1] << 8 | v[2];
                }
            }
            memset(s->acc, 0, (size_t)ow * 20);
        }
    }
    s->y++;
}
static int sink_done(struct sink *s, struct image *im) {
    kfree(s->acc);
    im->w = s->w; im->h = s->h; im->n = 1; im->fr[0] = s->b;
    if (s->y < s->h) im->truncated = 1;
    return 0;
}

/* ================= PNG ================= */
static int paeth(int a, int b, int c) {
    int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}
static void unfilter(int type, uint8_t *r, const uint8_t *up, uint32_t n, uint32_t bpp) {
    for (uint32_t i = 0; i < n; i++) {
        int a = i >= bpp ? r[i - bpp] : 0, b = up ? up[i] : 0, c = up && i >= bpp ? up[i - bpp] : 0;
        r[i] = (uint8_t)(r[i] + (type == 1 ? a : type == 2 ? b : type == 3 ? (a + b) / 2 : type == 4 ? paeth(a, b, c) : 0));
    }
}
struct png { int w, h, depth, color, inter, chans; uint32_t pal[256]; int trns; uint32_t key[3]; };

static uint32_t png_px(const struct png *p, const uint8_t *r, uint32_t x) {
    uint32_t v[4] = { 0, 0, 0, 0 };
    if (p->depth < 8) {
        uint32_t bit = x * (uint32_t)p->depth;
        v[0] = (uint32_t)(r[bit >> 3] >> (8 - p->depth - (int)(bit & 7))) & ((1u << p->depth) - 1);
    } else for (int c = 0; c < p->chans; c++) v[c] = p->depth == 8 ? r[x * (uint32_t)p->chans + (uint32_t)c] : get16(r + (x * (uint32_t)p->chans + (uint32_t)c) * 2);
    if (p->color == 3) return p->pal[v[0] & 255];
    uint32_t a = 255;
    if (p->trns && ((p->color == 0 && v[0] == p->key[0]) || (p->color == 2 && v[0] == p->key[0] && v[1] == p->key[1] && v[2] == p->key[2]))) a = 0;
    if (p->depth == 16) for (int c = 0; c < 4; c++) v[c] >>= 8;
    if (p->depth < 8) v[0] = v[0] * 255 / ((1u << p->depth) - 1);
    if (p->color == 4) a = v[1];
    if (p->color == 6) a = v[3];
    if (!(p->color & 2)) v[1] = v[2] = v[0];
    return a << 24 | v[0] << 16 | v[1] << 8 | v[2];
}
static int png_decode(const uint8_t *d, uint32_t n, struct image *im) {
    static const uint8_t chans[7] = { 1, 0, 3, 1, 2, 0, 4 };
    static const uint8_t ax0[7] = { 0, 4, 0, 2, 0, 1, 0 }, ay0[7] = { 0, 0, 4, 0, 2, 0, 1 }, adx[7] = { 8, 8, 4, 4, 2, 2, 1 }, ady[7] = { 8, 8, 8, 4, 4, 2, 2 };
    struct png *p = kmalloc(sizeof *p);
    uint8_t *z = kmalloc(n), *raw = 0;
    uint32_t *row = 0, zn = 0, i = 8;
    struct sink s; s.b = 0;
    int r = -1, have = 0, ok;
    if (!p || !z) goto out;
    memset(p, 0, sizeof *p);
    for (int k = 0; k < 256; k++) p->pal[k] = 0xFF000000u;
    while (n - i >= 12) {
        uint32_t len = get32(d + i);
        const uint8_t *t = d + i + 4, *b = d + i + 8;
        if (len > n - i - 12) len = n - i - 12;        /* обірваний файл: беремо, що є */
        if (!memcmp(t, "IHDR", 4) && len >= 13) {
            uint32_t w = get32(b), h = get32(b + 4);
            if (!w || !h || w > IMG_SIDE || h > IMG_SIDE || b[9] > 6 || !chans[b[9]] || b[12] > 1) goto out;
            p->w = (int)w; p->h = (int)h; p->depth = b[8]; p->color = b[9]; p->inter = b[12]; p->chans = chans[b[9]];
            int dp = p->depth;
            if (!(dp == 8 || (dp == 16 && p->color != 3) || ((dp == 1 || dp == 2 || dp == 4) && (p->color == 0 || p->color == 3)))) goto out;
            have = 1;
        } else if (!memcmp(t, "PLTE", 4)) { for (uint32_t k = 0; k < len / 3 && k < 256; k++) p->pal[k] = 0xFF000000u | (uint32_t)b[k * 3] << 16 | (uint32_t)b[k * 3 + 1] << 8 | b[k * 3 + 2]; }
        else if (!memcmp(t, "tRNS", 4)) {
            if (p->color == 3) for (uint32_t k = 0; k < len && k < 256; k++) p->pal[k] = (p->pal[k] & 0xFFFFFF) | (uint32_t)b[k] << 24;
            else { p->trns = 1; for (uint32_t k = 0; k < 3 && k * 2 + 1 < len; k++) p->key[k] = get16(b + k * 2); }
        } else if (!memcmp(t, "IDAT", 4)) { memcpy(z + zn, b, len); zn += len; }
        else if (!memcmp(t, "IEND", 4)) break;
        i += len + 12;
    }
    if (!have || !zn) goto out;
    uint32_t bits = (uint32_t)(p->depth * p->chans), bpp = bits < 8 ? 1 : bits / 8;
    uint64_t size = 0;
    for (int k = p->inter ? 0 : 6; k < 7; k++) {       /* без чергування - один прохід із кроком 1 */
        uint32_t pw = p->inter ? (uint32_t)(p->w - ax0[k] + adx[k] - 1) / adx[k] : (uint32_t)p->w, ph = p->inter ? (uint32_t)(p->h - ay0[k] + ady[k] - 1) / ady[k] : (uint32_t)p->h;
        if (p->inter && (p->w <= ax0[k] || p->h <= ay0[k])) continue;
        size += ((uint64_t)pw * bits + 7) / 8 * ph + ph;
    }
    if (size > MAX_RAW || !(raw = kmalloc((uint32_t)size)) || !(row = kmalloc((uint32_t)p->w * 4))) goto out;
    uint32_t got = inflate_zlib(z, zn, raw, (uint32_t)size, &ok);
    kfree(z); z = 0;
    if (!got || sink_open(&s, p->w, p->h)) goto out;
    if (!p->inter) {
        uint32_t rb = ((uint32_t)p->w * bits + 7) / 8;
        for (int y = 0; y < p->h && (uint64_t)(y + 1) * (rb + 1) <= got; y++) {
            uint8_t *q = raw + (size_t)y * (rb + 1);
            unfilter(q[0], q + 1, y ? q - rb : 0, rb, bpp);
            for (uint32_t x = 0; x < (uint32_t)p->w; x++) row[x] = png_px(p, q + 1, x);
            sink_row(&s, row);
        }
    } else {
        struct bitmap *full = bm_new(p->w, p->h);      /* чергування Adam7: збираємо цілу картинку */
        if (!full) { bm_unref(s.b); kfree(s.acc); s.b = 0; goto out; }
        uint32_t o = 0;
        for (int k = 0; k < 7; k++) {
            if (p->w <= ax0[k] || p->h <= ay0[k]) continue;
            uint32_t pw = (uint32_t)(p->w - ax0[k] + adx[k] - 1) / adx[k], rb = (pw * bits + 7) / 8;
            const uint8_t *up = 0;
            for (int y = ay0[k]; y < p->h && o + rb + 1 <= got; y += ady[k], o += rb + 1) {
                unfilter(raw[o], raw + o + 1, up, rb, bpp);
                up = raw + o + 1;
                for (uint32_t x = 0; x < pw; x++) full->px[(size_t)y * (size_t)p->w + ax0[k] + x * adx[k]] = png_px(p, up, x);
            }
        }
        for (int y = 0; y < p->h; y++) sink_row(&s, full->px + (size_t)y * (size_t)p->w);
        bm_unref(full);
    }
    r = sink_done(&s, im);
out:
    kfree(p); kfree(z); kfree(raw); kfree(row);
    return r;
}

/* ================= JPEG ================= */
struct jhuff { uint8_t look[256], lsym[256], sym[256]; int32_t max[18]; int off[17]; int ok; };
struct jcomp { int id, h, v, tq, td, ta, bw, bh, nx, ny, pred; int16_t *coef; uint8_t *pix; };
struct jpg {
    const uint8_t *p, *e;
    uint32_t acc; int nb, hit;                           /* біти; hit: дійшли до маркера */
    int w, h, nc, hm, vm, mx, my, prog, full, adobe, restart, eobrun;
    int ss, se, ah, al;
    uint16_t qt[4][64]; struct jhuff dc[4], ac[4]; struct jcomp c[4];
    uint32_t *row;
};
static const uint8_t zz[64 + 16] = {
    0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63,
    63,63,63,63,63,63,63,63,63,63,63,63,63,63,63,63 };

static void jfill(struct jpg *j) {
    while (j->nb <= 24) {
        uint32_t b = 0;
        if (!j->hit && j->p < j->e) {
            b = *j->p;
            if (b == 0xFF) {
                uint32_t m = j->p + 1 < j->e ? j->p[1] : 0xD9;
                if (m == 0) j->p += 2; else { j->hit = 1; b = 0; }
            } else j->p++;
        } else j->hit = 1;
        j->acc |= b << (24 - j->nb); j->nb += 8;
    }
}
static int jbits(struct jpg *j, int n) {
    if (!n) return 0;
    if (j->nb < n) jfill(j);
    int v = (int)(j->acc >> (32 - n));
    j->acc <<= n; j->nb -= n;
    return v;
}
static int jext(struct jpg *j, int n) { int v = jbits(j, n); return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v; }
static int jsym(struct jpg *j, const struct jhuff *h) {
    if (j->nb < 16) jfill(j);
    int l = h->look[j->acc >> 24];
    if (l) { int s = h->lsym[j->acc >> 24]; j->acc <<= l; j->nb -= l; return s; }
    for (l = 9; l <= 16; l++) if ((int32_t)(j->acc >> (32 - l)) <= h->max[l]) {
        int s = h->sym[((int)(j->acc >> (32 - l)) + h->off[l]) & 255];
        j->acc <<= l; j->nb -= l;
        return s;
    }
    j->acc <<= 16; j->nb -= 16;
    return 0;
}
static int jhuff_build(struct jhuff *h, const uint8_t *cnt, uint32_t left) {        /* скільки байтів символів, -1 = помилка */
    int code = 0, k = 0, total = 0;
    for (int l = 0; l < 16; l++) total += cnt[l];
    if (total > 256 || (uint32_t)total + 16 > left) return -1;
    memset(h, 0, sizeof *h);
    memcpy(h->sym, cnt + 16, (size_t)total);
    for (int l = 1; l <= 16; l++) {
        h->off[l] = k - code;
        for (int i = 0; i < cnt[l - 1]; i++, k++, code++) {
            if (code >= 1 << l) return -1;
            if (l <= 8) for (int f = 0; f < 1 << (8 - l); f++) { h->look[(code << (8 - l)) + f] = (uint8_t)l; h->lsym[(code << (8 - l)) + f] = h->sym[k]; }
        }
        h->max[l] = cnt[l - 1] ? code - 1 : -1;
        code <<= 1;
    }
    h->ok = 1;
    return total;
}
static int16_t clamp16(int v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

static void jblock(struct jpg *j, struct jcomp *c, int16_t *b) {      /* один блок поточного проходу */
    const struct jhuff *dc = &j->dc[c->td], *ac = &j->ac[c->ta];
    if (!j->prog) {
        c->pred += jext(j, jsym(j, dc) & 15);
        b[0] = clamp16(c->pred);
        for (int k = 1; k < 64;) {
            int s = jsym(j, ac), r = s >> 4;
            s &= 15;
            if (!s) { if (r < 15) break; k += 16; continue; }
            k += r;
            b[zz[k < 64 ? k : 63]] = (int16_t)jext(j, s); k++;
        }
        return;
    }
    if (j->ss == 0) {
        if (!j->ah) { c->pred += jext(j, jsym(j, dc) & 15); b[0] = clamp16(c->pred * (1 << j->al)); }
        else if (jbits(j, 1)) b[0] = (int16_t)(b[0] | (1 << j->al));
        return;
    }
    if (!j->ah) {
        if (j->eobrun) { j->eobrun--; return; }
        for (int k = j->ss; k <= j->se;) {
            int s = jsym(j, ac), r = s >> 4;
            s &= 15;
            if (!s) { if (r < 15) { j->eobrun = (1 << r) - 1 + jbits(j, r); break; } k += 16; continue; }
            k += r;
            b[zz[k < 64 ? k : 63]] = clamp16(jext(j, s) * (1 << j->al)); k++;
        }
        return;
    }
    int bit = 1 << j->al, k = j->ss;
    if (!j->eobrun) for (; k <= j->se; k++) {
        int s = jsym(j, ac), r = s >> 4, v = 0;
        if (s & 15) v = jbits(j, 1) ? bit : -bit;
        else if (r < 15) { j->eobrun = (1 << r) + jbits(j, r); break; }
        for (; k <= j->se; k++) {
            int16_t *q = &b[zz[k]];
            if (*q) { if (jbits(j, 1) && !(*q & bit)) *q = clamp16(*q > 0 ? *q + bit : *q - bit); }
            else { if (!r) { if (v) *q = (int16_t)v; break; } r--; }
        }
    }
    if (j->eobrun) {
        for (; k <= j->se; k++) { int16_t *q = &b[zz[k]]; if (*q && jbits(j, 1) && !(*q & bit)) *q = clamp16(*q > 0 ? *q + bit : *q - bit); }
        j->eobrun--;
    }
}

/* Обернене косинусне перетворення (цілочисельне, 12 біт дробу) */
#define FX(x) ((int32_t)((x) * 4096 + 0.5))
static void idct1(int32_t *s, int st, int round, int sh) {
    int32_t p2 = s[2 * st], p3 = s[6 * st], p1 = (p2 + p3) * FX(0.5411961), t2 = p1 - p3 * FX(1.847759065), t3 = p1 + p2 * FX(0.765366865);
    int32_t t0 = (s[0] + s[4 * st]) * 4096, t1 = (s[0] - s[4 * st]) * 4096;
    int32_t x0 = t0 + t3 + round, x3 = t0 - t3 + round, x1 = t1 + t2 + round, x2 = t1 - t2 + round;
    t0 = s[7 * st]; t1 = s[5 * st]; t2 = s[3 * st]; t3 = s[st];
    int32_t a3 = t0 + t2, a4 = t1 + t3, a1 = t0 + t3, a2 = t1 + t2, p5 = (a3 + a4) * FX(1.175875602);
    t0 *= FX(0.298631336); t1 *= FX(2.053119869); t2 *= FX(3.072711026); t3 *= FX(1.501321110);
    a1 = p5 - a1 * FX(0.899976223); a2 = p5 - a2 * FX(2.562915447); a3 *= -FX(1.961570560); a4 *= -FX(0.390180644);
    t3 += a1 + a4; t2 += a2 + a3; t1 += a2 + a4; t0 += a1 + a3;
    s[0] = (x0 + t3) >> sh; s[7 * st] = (x0 - t3) >> sh; s[st] = (x1 + t2) >> sh; s[6 * st] = (x1 - t2) >> sh;
    s[2 * st] = (x2 + t1) >> sh; s[5 * st] = (x2 - t1) >> sh; s[3 * st] = (x3 + t0) >> sh; s[4 * st] = (x3 - t0) >> sh;
}
static void idct(const int16_t *b, const uint16_t *q, uint8_t *o, int stride) {
    int32_t v[64];
    for (int i = 0; i < 64; i++) {                     /* межі: інакше биті файли переповнили б int32 */
        int32_t x = b[i] * (int32_t)q[i];
        v[i] = x > 16383 ? 16383 : x < -16384 ? -16384 : x;
    }
    for (int i = 0; i < 8; i++) idct1(v + i, 8, 512, 10);
    for (int i = 0; i < 64; i++) v[i] = v[i] > 16383 ? 16383 : v[i] < -16384 ? -16384 : v[i];
    for (int i = 0; i < 8; i++) {
        idct1(v + i * 8, 1, 65536 + (128 << 17), 17);
        for (int x = 0; x < 8; x++) { int32_t p = v[i * 8 + x]; o[i * stride + x] = (uint8_t)(p < 0 ? 0 : p > 255 ? 255 : p); }
    }
}
static uint32_t clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v; }

static void jemit(struct jpg *j, struct sink *s, int row) {           /* готовий ряд MCU -> рядки пікселів */
    for (int ci = 0; ci < j->nc; ci++) {
        struct jcomp *c = &j->c[ci];
        int st = c->bw * 8;
        for (int y = 0; y < c->v; y++)
            for (int x = 0; x < c->bw; x++)
                idct(c->coef + ((size_t)((j->full ? row * c->v : 0) + y) * (size_t)c->bw + (size_t)x) * 64, j->qt[c->tq], c->pix + y * 8 * st + x * 8, st);
    }
    for (int y = 0; y < j->vm * 8 && row * j->vm * 8 + y < j->h; y++) {
        const uint8_t *l[4] = { 0, 0, 0, 0 };
        for (int ci = 0; ci < j->nc; ci++) l[ci] = j->c[ci].pix + y * j->c[ci].v / j->vm * j->c[ci].bw * 8;
        for (int x = 0; x < j->w; x++) {
            int v[4] = { 0, 128, 128, 255 };
            for (int ci = 0; ci < j->nc; ci++) v[ci] = l[ci][x * j->c[ci].h / j->hm];
            uint32_t r, g, b;
            if (j->nc == 1) r = g = b = (uint32_t)v[0];
            else if ((j->nc == 3 && j->adobe == 0) || (j->nc == 4 && j->adobe != 2)) { r = (uint32_t)v[0]; g = (uint32_t)v[1]; b = (uint32_t)v[2]; }
            else {
                int Y = v[0] * 65536 + 32768, cb = v[1] - 128, cr = v[2] - 128;
                r = clamp8((Y + 91881 * cr) >> 16); g = clamp8((Y - 22554 * cb - 46802 * cr) >> 16); b = clamp8((Y + 116130 * cb) >> 16);
            }
            if (j->nc == 4) {                          /* CMYK; Adobe зберігає його перевернутим */
                uint32_t k = (uint32_t)v[3];
                if (j->adobe < 0) { r = 255 - r; g = 255 - g; b = 255 - b; k = 255 - k; }
                r = r * k / 255; g = g * k / 255; b = b * k / 255;
            }
            j->row[x] = 0xFF000000u | r << 16 | g << 8 | b;
        }
        sink_row(s, j->row);
    }
}
static int jrestart(struct jpg *j) {                   /* наступний RSTn; 0 = немає, дані скінчились */
    j->nb = 0; j->acc = 0; j->hit = 0; j->eobrun = 0;
    for (int i = 0; i < 4; i++) j->c[i].pred = 0;
    while (j->p + 1 < j->e && !(j->p[0] == 0xFF && j->p[1] != 0 && j->p[1] != 0xFF)) j->p++;
    if (j->p + 1 >= j->e || j->p[1] < 0xD0 || j->p[1] > 0xD7) return 0;
    j->p += 2;
    return 1;
}
static void jscan(struct jpg *j, struct sink *s, struct jcomp **sc, int n) {
    int left = j->restart;
    j->nb = 0; j->acc = 0; j->hit = 0; j->eobrun = 0;
    for (int i = 0; i < 4; i++) j->c[i].pred = 0;
    int one = n == 1 && j->full, W = one ? sc[0]->nx : j->mx, H = one ? sc[0]->ny : j->my;
    for (int y = 0; y < H; y++) {
        if (!j->full) for (int i = 0; i < j->nc; i++) memset(j->c[i].coef, 0, (size_t)j->c[i].bw * (size_t)j->c[i].v * 128);
        for (int x = 0; x < W; x++) {
            if (j->restart && left-- == 0) { if (!jrestart(j)) return; left = j->restart - 1; }
            if (one) jblock(j, sc[0], sc[0]->coef + ((size_t)y * (size_t)sc[0]->bw + (size_t)x) * 64);
            else for (int i = 0; i < n; i++) for (int v = 0; v < sc[i]->v; v++) for (int h = 0; h < sc[i]->h; h++)
                jblock(j, sc[i], sc[i]->coef + ((size_t)((j->full ? y * sc[i]->v : 0) + v) * (size_t)sc[i]->bw + (size_t)(x * sc[i]->h + h)) * 64);
            if (j->hit && j->nb <= 0 && j->p >= j->e) { if (!j->full) jemit(j, s, y); return; }
        }
        if (!j->full) jemit(j, s, y);
    }
}
static int jpg_decode(const uint8_t *d, uint32_t n, struct image *im) {
    struct jpg *j = kmalloc(sizeof *j);
    struct sink s; memset(&s, 0, sizeof s);
    int r = -1, frame = 0, scans = 0;
    if (!j) return -1;
    memset(j, 0, sizeof *j);
    j->p = d + 2; j->e = d + n; j->adobe = -1;
    while (j->e - j->p >= 4) {
        if (j->p[0] != 0xFF || j->p[1] == 0xFF || j->p[1] == 0) { j->p++; continue; }
        int m = j->p[1];
        j->p += 2;
        if (m == 0xD9) break;
        if (m == 0xD8 || m == 1 || (m >= 0xD0 && m <= 0xD7)) continue;
        uint32_t len = get16(j->p);
        const uint8_t *b = j->p + 2, *e = j->p + len;
        if (len < 2 || len > (uint32_t)(j->e - j->p)) break;
        j->p = e;
        if (m == 0xDB) while (b < e) {
            int w16 = b[0] >> 4, t = b[0] & 15;
            b++;
            if (t > 3 || w16 > 1 || e - b < 64 * (w16 + 1)) goto out;
            for (int k = 0; k < 64; k++, b += w16 + 1) j->qt[t][zz[k]] = (uint16_t)(w16 ? get16(b) : b[0]);
        } else if (m == 0xC4) while (e - b >= 17) {
            int t = b[0] & 15, a = b[0] >> 4;
            if (t > 3 || a > 1) goto out;
            int k = jhuff_build(a ? &j->ac[t] : &j->dc[t], b + 1, (uint32_t)(e - b - 1));
            if (k < 0) goto out;
            b += 17 + k;
        } else if (m == 0xDD && len >= 4) j->restart = (int)get16(b);
        else if (m == 0xEE && len >= 14 && !memcmp(b, "Adobe", 5)) j->adobe = b[11];
        else if (m == 0xC0 || m == 0xC1 || m == 0xC2) {
            if (frame || len < 11 || b[0] != 8) goto out;
            j->prog = m == 0xC2; j->h = (int)get16(b + 1); j->w = (int)get16(b + 3); j->nc = b[5];
            if (!j->w || !j->h || j->w > IMG_SIDE || j->h > IMG_SIDE || (j->nc != 1 && j->nc != 3 && j->nc != 4) || len < 8 + 3u * (uint32_t)j->nc) goto out;
            j->hm = j->vm = 1;
            for (int i = 0; i < j->nc; i++) {
                struct jcomp *c = &j->c[i];
                c->id = b[6 + i * 3]; c->h = b[7 + i * 3] >> 4; c->v = b[7 + i * 3] & 15; c->tq = b[8 + i * 3];
                if (j->nc == 1) c->h = c->v = 1;
                if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4 || c->tq > 3) goto out;
                if (c->h > j->hm) j->hm = c->h;
                if (c->v > j->vm) j->vm = c->v;
            }
            j->mx = (j->w + 8 * j->hm - 1) / (8 * j->hm); j->my = (j->h + 8 * j->vm - 1) / (8 * j->vm);
            for (int i = 0; i < j->nc; i++) {
                struct jcomp *c = &j->c[i];
                c->bw = j->mx * c->h; c->bh = j->my * c->v;
                c->nx = ((j->w * c->h + j->hm - 1) / j->hm + 7) / 8; c->ny = ((j->h * c->v + j->vm - 1) / j->vm + 7) / 8;
            }
            frame = 1;
        } else if (m > 0xC2 && m <= 0xCF && m != 0xC8 && m != 0xCC) goto out;     /* без втрат, арифметичне кодування */
        else if (m == 0xDA) {
            int k = len >= 3 ? b[0] : 0;
            struct jcomp *sc[4];
            if (!frame || k < 1 || k > j->nc || len < 6 + 2u * (uint32_t)k) goto out;
            for (int i = 0; i < k; i++) {
                sc[i] = 0;
                for (int q = 0; q < j->nc; q++) if (j->c[q].id == b[1 + i * 2]) sc[i] = &j->c[q];
                if (!sc[i]) goto out;
                sc[i]->td = b[2 + i * 2] >> 4; sc[i]->ta = b[2 + i * 2] & 15;
                if (sc[i]->td > 3 || sc[i]->ta > 3) goto out;
            }
            j->ss = b[1 + k * 2]; j->se = b[2 + k * 2]; j->ah = b[3 + k * 2] >> 4; j->al = b[3 + k * 2] & 15;
            if (j->prog && (j->ss > j->se || j->se > 63 || j->al > 13 || (j->ss == 0 && j->se != 0) || (j->ss && k != 1))) goto out;
            if (!s.b) {
                j->full = j->prog || k != j->nc;       /* коефіцієнти всієї картинки чи лише одного ряду MCU */
                if (sink_open(&s, j->w, j->h) || !(j->row = kmalloc((uint32_t)j->w * 4))) goto out;
                for (int i = 0; i < j->nc; i++) {
                    struct jcomp *c = &j->c[i];
                    uint64_t cn = (uint64_t)c->bw * (uint64_t)(j->full ? c->bh : c->v) * 128;
                    if (cn > MAX_RAW || !(c->coef = kmalloc((uint32_t)cn)) || !(c->pix = kmalloc((uint32_t)(c->bw * c->v) * 64))) goto out;
                    memset(c->coef, 0, cn);
                }
            }
            if (!j->full && (scans || k != j->nc)) break;
            jscan(j, &s, sc, k);
            if (++scans > 100) break;
        }
    }
    if (s.b && scans) {
        if (j->full) for (int y = 0; y < j->my; y++) jemit(j, &s, y);
        r = sink_done(&s, im);
        s.b = 0; s.acc = 0;
    }
out:
    bm_unref(s.b); kfree(s.acc); kfree(j->row);
    for (int i = 0; i < 4; i++) { kfree(j->c[i].coef); kfree(j->c[i].pix); }
    kfree(j);
    return r;
}

/* ================= GIF ================= */
struct gif { const uint8_t *d; uint32_t n, i; uint16_t pre[4096]; uint8_t suf[4096], len8[4096 + 1]; };

static uint32_t gif_skip(const uint8_t *d, uint32_t n, uint32_t i) {      /* ланцюжок підблоків */
    while (i < n && d[i]) i += d[i] + 1u;
    return i + 1;
}
/* LZW -> номери кольорів у out. Повертає, скільки пікселів вийшло */
static uint32_t gif_lzw(struct gif *g, uint8_t *out, uint32_t max) {
    const uint8_t *d = g->d;
    uint32_t i = g->i, acc = 0, w = 0, left = 0;
    int nb = 0, min = i < g->n ? d[i++] : 0, size = min + 1, clear = min <= 8 ? 1 << min : 0, next = clear + 2, prev = -1;
    uint8_t first = 0, stack[4097];
    if (min < 1 || min > 8) return 0;
    for (int k = 0; k < clear; k++) { g->pre[k] = 0; g->suf[k] = (uint8_t)k; }
    for (;;) {
        while (nb < size) {
            if (!left) { if (i >= g->n || !d[i]) return w; left = d[i++]; }
            if (i >= g->n) return w;
            acc |= (uint32_t)d[i++] << nb; nb += 8; left--;
        }
        int code = (int)(acc & ((1u << size) - 1)), c = code, sp = 0;
        acc >>= size; nb -= size;
        if (code == clear) { size = min + 1; next = clear + 2; prev = -1; continue; }
        if (code == clear + 1) return w;
        if (prev < 0) { if (code >= clear) return w; if (w < max) out[w++] = first = (uint8_t)code; prev = code; continue; }
        if (code > next || (code == next && next >= 4096)) return w;
        if (code == next) { stack[sp++] = first; c = prev; }
        while (c >= clear) { if (sp >= 4096) return w; stack[sp++] = g->suf[c]; c = g->pre[c]; }
        first = g->suf[c]; stack[sp++] = first;
        if (next < 4096) { g->pre[next] = (uint16_t)prev; g->suf[next] = first; next++; if (next == 1 << size && size < 12) size++; }
        prev = code;
        while (sp && w < max) out[w++] = stack[--sp];
        if (w >= max) return w;
    }
}
static int gif_decode(const uint8_t *d, uint32_t n, struct image *im) {
    if (n < 13) return -1;
    int w = d[6] | d[7] << 8, h = d[8] | d[9] << 8, trans = -1, dispose = 0, delay = 10, r = -1;
    uint32_t i = 13, gpal = 0, gn = 0, total = 0;
    struct gif *g = kmalloc(sizeof *g);
    struct bitmap *cv = bm_new(w, h), *save = 0;
    uint8_t *px = 0;
    if (!g || !cv) goto out;
    if (d[10] & 0x80) { gpal = i; gn = 2u << (d[10] & 7); i += gn * 3; }
    im->w = w; im->h = h; im->n = 0;
    while (i < n && im->n < IMG_FRAMES) {
        uint8_t t = d[i++];
        if (t == 0x3B) break;
        if (t == 0x21) {
            if (i + 6 < n && d[i] == 0xF9 && d[i + 1] == 4) {
                dispose = (d[i + 2] >> 2) & 7; trans = d[i + 2] & 1 ? d[i + 5] : -1;
                delay = d[i + 3] | d[i + 4] << 8;
                if (delay < 2) delay = 10;             /* як у браузерах: "0" означає 0.1 с */
            }
            i = gif_skip(d, n, i + 1);
            continue;
        }
        if (t != 0x2C || n - i < 10 || i >= n) break;
        int fx = d[i] | d[i + 1] << 8, fy = d[i + 2] | d[i + 3] << 8, fw = d[i + 4] | d[i + 5] << 8, fh = d[i + 6] | d[i + 7] << 8, fl = d[i + 8];
        uint32_t pal = gpal, pn = gn;
        i += 9;
        if (fl & 0x80) { pal = i; pn = 2u << (fl & 7); i += pn * 3; }
        if (i >= n || (uint64_t)pal + pn * 3 > n || !pn || !fw || !fh || (uint64_t)fw * (uint64_t)fh > 16u * 1024 * 1024) break;
        kfree(px);
        if (!(px = kmalloc((uint32_t)fw * (uint32_t)fh))) break;
        g->d = d; g->n = n; g->i = i;
        uint32_t got = gif_lzw(g, px, (uint32_t)fw * (uint32_t)fh);
        i = gif_skip(d, n, i + 1);
        if (dispose == 3) { bm_unref(save); if ((save = bm_new(w, h))) memcpy(save->px, cv->px, (size_t)w * (size_t)h * 4); }
        for (uint32_t k = 0, y = 0, pass = 0; k < (uint32_t)fh; k++) {
            if (!(fl & 0x40)) y = k;
            else {                                     /* чергування рядків: 0,8.. 4,12.. 2,6.. 1,3.. */
                static const uint8_t st[4] = { 0, 4, 2, 1 }, dy[4] = { 8, 8, 4, 2 };
                if (k) { y += dy[pass]; while (y >= (uint32_t)fh && pass < 3) y = st[++pass]; }
            }
            for (uint32_t x = 0; x < (uint32_t)fw; x++) {
                uint32_t o = k * (uint32_t)fw + x;
                if (o >= got || px[o] == trans || px[o] >= pn || (uint32_t)fx + x >= (uint32_t)w || (uint32_t)fy + y >= (uint32_t)h) continue;
                const uint8_t *c = d + pal + px[o] * 3u;
                cv->px[((size_t)fy + y) * (size_t)w + (size_t)fx + x] = 0xFF000000u | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
            }
        }
        struct bitmap *f = bm_new(w, h);
        if (!f) break;
        memcpy(f->px, cv->px, (size_t)w * (size_t)h * 4);
        im->delay[im->n] = (uint16_t)delay; im->fr[im->n++] = f;
        total += (uint32_t)w * (uint32_t)h;
        if (total > 2 * MAX_PIXELS) break;             /* далі анімація коштувала б забагато пам'яті */
        if (dispose == 2) {
            for (int y = fy; y < fy + fh && y < h; y++) for (int x = fx; x < fx + fw && x < w; x++) cv->px[(size_t)y * (size_t)w + (size_t)x] = 0;
        } else if (dispose == 3 && save) memcpy(cv->px, save->px, (size_t)w * (size_t)h * 4);
        trans = -1; dispose = 0;
    }
    r = im->n ? 0 : -1;
out:
    kfree(g); kfree(px); bm_unref(cv); bm_unref(save);
    return r;
}

/* ================= BMP ================= */
static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int bmp_decode(const uint8_t *d, uint32_t n, struct image *im) {
    if (n < 54) return -1;
    uint32_t off = le32(d + 10), hs = le32(d + 14), bpp = d[28] | (uint32_t)d[29] << 8, comp = le32(d + 30), used = le32(d + 46);
    int32_t w = (int32_t)le32(d + 18), h = (int32_t)le32(d + 22);
    int down = h < 0;
    if (hs < 40 || hs > 200 || (comp && comp != 3) || (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32) || w < 1 || w > IMG_SIDE || h == 0 || h < -IMG_SIDE || h > IMG_SIDE) return -1;
    if (down) h = -h;
    uint32_t st = ((uint32_t)w * bpp + 31) / 32 * 4, pal = 14 + hs, pn = bpp <= 8 ? (used && used <= 256 ? used : 1u << bpp) : 0;
    if (off > n || (uint64_t)pal + pn * 4 > n || (uint64_t)off + (uint64_t)st * (uint32_t)h > n) return -1;
    struct sink s;
    uint32_t *row = kmalloc((uint32_t)w * 4);
    if (!row) return -1;
    if (sink_open(&s, w, h)) { kfree(row); return -1; }
    for (int y = 0; y < h; y++) {
        const uint8_t *p = d + off + (size_t)(down ? y : h - 1 - y) * st;
        for (uint32_t x = 0; x < (uint32_t)w; x++) {
            if (bpp >= 24) { const uint8_t *q = p + x * (bpp / 8); row[x] = 0xFF000000u | (uint32_t)q[2] << 16 | (uint32_t)q[1] << 8 | q[0]; }
            else {
                uint32_t v = (uint32_t)(p[x * bpp / 8] >> (8 - bpp - x * bpp % 8)) & ((1u << bpp) - 1);
                row[x] = 0xFF000000u | (v < pn ? le32(d + pal + v * 4) & 0xFFFFFF : 0);
            }
        }
        sink_row(&s, row);
    }
    kfree(row);
    return sink_done(&s, im);
}

/* ================= WebP і ICO ================= */
static int wp_open(void *u, int w, int h) { return sink_open(u, w, h); }
static void wp_row(void *u, const uint32_t *px) { sink_row(u, px); }
static int wp_decode(const uint8_t *d, uint32_t n, struct image *im) {
    struct sink s; memset(&s, 0, sizeof s);
    if (webp_decode(d, n, wp_open, wp_row, &s)) { bm_unref(s.b); kfree(s.acc); return -1; }
    return sink_done(&s, im);
}
static uint32_t ico_best(const uint8_t *d, uint32_t n) {     /* зміщення запису найбільшого значка; 0 = не ICO */
    uint32_t cnt = n > 22 && !d[0] && !d[1] && d[2] == 1 && !d[3] ? d[4] | (uint32_t)d[5] << 8 : 0, best = 0; int bw = 0;
    for (uint32_t i = 0; i < cnt && i < 64 && 6 + (i + 1) * 16 <= n; i++) {
        const uint8_t *e = d + 6 + i * 16; uint32_t sz = le32(e + 8), off = le32(e + 12); int w = e[0] ? e[0] : 256;
        if (off < n && sz <= n - off && sz > 40 && w >= bw) { best = 6 + i * 16; bw = w; }
    }
    return best;
}
static int ico_decode(const uint8_t *d, uint32_t n, struct image *im) {
    uint32_t b = ico_best(d, n);
    if (!b) return -1;
    uint32_t sz = le32(d + b + 8); const uint8_t *q = d + le32(d + b + 12);
    if (!memcmp(q, "\x89PNG", 4)) return png_decode(q, sz, im);
    uint32_t hs = le32(q), w = le32(q + 4), h = le32(q + 8) / 2, bpp = q[14] | (uint32_t)q[15] << 8, pn = bpp <= 8 ? 1u << bpp : 0;      /* BMP без заголовка файлу; під ним - маска прозорості */
    if (hs < 40 || hs > 200 || !w || !h || w > 256 || h > 256 || (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32)) return -1;
    uint32_t st = (w * bpp + 31) / 32 * 4, ms = (w + 31) / 32 * 4, at = hs + pn * 4, mask = at + st * h;
    if (mask > sz) return -1;
    struct bitmap *o = bm_new((int)w, (int)h);
    if (!o) return -1;
    int any = 0;
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) {
        const uint8_t *r = q + at + (h - 1 - y) * st; uint32_t c;
        if (bpp >= 24) { r += x * (bpp / 8); c = (bpp == 32 ? (uint32_t)r[3] << 24 : 0) | (uint32_t)r[2] << 16 | (uint32_t)r[1] << 8 | r[0]; any |= c >> 24 != 0; }
        else c = le32(q + hs + ((uint32_t)(r[x * bpp / 8] >> (8 - bpp - x * bpp % 8)) & (pn - 1)) * 4) & 0xFFFFFF;
        o->px[y * w + x] = c;
    }
    if (!any) for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) { uint32_t m = mask + (h - 1 - y) * ms + x / 8; if (m >= sz || !(q[m] >> (7 - x % 8) & 1)) o->px[y * w + x] |= 0xFF000000u; }
    im->w = (int)w; im->h = (int)h; im->n = 1; im->fr[0] = o;
    return 0;
}

/* ================= вхід ================= */
int img_size(const uint8_t *d, uint32_t n, int *w, int *h) {
    *w = *h = 0;
    if (n > 24 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8)) { *w = (int)(get32(d + 16) & 0x7FFFFFFF); *h = (int)(get32(d + 20) & 0x7FFFFFFF); }
    else if (n > 10 && !memcmp(d, "GIF8", 4)) { *w = d[6] | d[7] << 8; *h = d[8] | d[9] << 8; }
    else if (n > 26 && d[0] == 'B' && d[1] == 'M') { *w = (int)(le32(d + 18) & 0x7FFFFFFF); int v = (int)le32(d + 22); *h = v < 0 ? -(v + 1) + 1 : v; }
    else if (n > 30 && !memcmp(d, "RIFF", 4)) { if (webp_size(d, n, w, h)) return -1; }
    else if (n > 4 && d[0] == 0xFF && d[1] == 0xD8) {
        for (uint32_t i = 2; i + 9 < n;) {
            if (d[i] != 0xFF || d[i + 1] == 0xFF) { i++; continue; }
            int m = d[i + 1];
            if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) { *h = (int)get16(d + i + 5); *w = (int)get16(d + i + 7); break; }
            i += m == 0 || m == 1 || (m >= 0xD0 && m <= 0xD8) ? 2 : 2 + get16(d + i + 2);
        }
    } else { uint32_t b = ico_best(d, n); if (b) { *w = d[b] ? d[b] : 256; *h = d[b + 1] ? d[b + 1] : 256; } }
    return *w > 0 && *h > 0 && *w <= IMG_SIDE && *h <= IMG_SIDE ? 0 : -1;
}
int img_decode(const uint8_t *d, uint32_t n, int ww, int wh, struct image *im) {
    int r = -1;
    want_w = ww; want_h = wh;
    memset(im, 0, sizeof *im);
    if (n > 24 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8)) r = png_decode(d, n, im);
    else if (n > 4 && d[0] == 0xFF && d[1] == 0xD8) r = jpg_decode(d, n, im);
    else if (n > 6 && !memcmp(d, "GIF8", 4)) r = gif_decode(d, n, im);
    else if (n > 2 && d[0] == 'B' && d[1] == 'M') r = bmp_decode(d, n, im);
    else if (n > 30 && !memcmp(d, "RIFF", 4)) r = wp_decode(d, n, im);
    else r = ico_decode(d, n, im);
    if (r) img_free(im);
    return r;
}
void img_free(struct image *im) {
    for (int i = 0; i < im->n && i < IMG_FRAMES; i++) bm_unref(im->fr[i]);
    memset(im, 0, sizeof *im);
}
