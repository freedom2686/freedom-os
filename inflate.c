/* Розпакування DEFLATE / zlib / gzip. */
#include "inflate.h"
#include "mem.h"
#include "klib.h"

struct bits { const uint8_t *p, *e; uint32_t acc; int n; int over; };
struct huff { uint16_t count[16], sym[288]; };

static uint32_t take(struct bits *b, int n) {
    while (b->n < n) {
        if (b->p < b->e) b->acc |= (uint32_t)*b->p++ << b->n;
        else b->over = 1;                              /* дані скінчились: далі - нулі */
        b->n += 8;
    }
    uint32_t v = b->acc & ((1u << n) - 1);
    b->acc >>= n; b->n -= n;
    return v;
}
/* Таблиця канонічного коду. 0 = ok, інакше код неможливий */
static int build(struct huff *h, const uint8_t *len, int n) {
    uint16_t offs[16];
    int left = 1;
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    for (int i = 1; i < 16; i++) { left = left * 2 - h->count[i]; if (left < 0) return -1; }
    offs[1] = 0;
    for (int i = 1; i < 15; i++) offs[i + 1] = (uint16_t)(offs[i] + h->count[i]);
    for (int i = 0; i < n; i++) if (len[i]) h->sym[offs[len[i]]++] = (uint16_t)i;
    return 0;
}
static int decode(struct bits *b, const struct huff *h) {
    int code = 0, first = 0, idx = 0;
    for (int l = 1; l < 16; l++) {
        code |= (int)take(b, 1);
        int c = h->count[l];
        if (code - c < first) return h->sym[idx + (code - first)];
        idx += c; first = (first + c) << 1; code <<= 1;
    }
    return -1;
}

uint32_t inflate_raw(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t max, int *ok) {
    static const uint16_t lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
    static const uint8_t  lext[29]  = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static const uint16_t dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    static const uint8_t  dext[30]  = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    static const uint8_t  order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    struct bits b = { in, in + n, 0, 0, 0 };
    struct huff *h = kmalloc(2 * sizeof *h);
    uint32_t w = 0;
    int last = 0;
    *ok = 0;
    if (!h) return 0;
    while (!last && !b.over) {
        last = (int)take(&b, 1);
        uint32_t type = take(&b, 2);
        if (type == 0) {
            b.acc = 0; b.n = 0;                        /* далі - з цілого байта */
            if (b.e - b.p < 4) goto done;
            uint32_t len = b.p[0] | (uint32_t)b.p[1] << 8;
            b.p += 4;
            if (len > (uint32_t)(b.e - b.p)) { len = (uint32_t)(b.e - b.p); b.over = 1; }
            if (len > max - w) { len = max - w; b.over = 1; }
            memcpy(out + w, b.p, len);
            w += len; b.p += len;
            continue;
        }
        uint8_t len[320];
        if (type == 1) {
            int i = 0;
            for (; i < 144; i++) len[i] = 8;
            for (; i < 256; i++) len[i] = 9;
            for (; i < 280; i++) len[i] = 7;
            for (; i < 288; i++) len[i] = 8;
            build(&h[0], len, 288);
            memset(len, 5, 30); build(&h[1], len, 30);
        } else if (type == 2) {
            int nl = (int)take(&b, 5) + 257, nd = (int)take(&b, 5) + 1, nc = (int)take(&b, 4) + 4, i = 0;
            if (nl > 286 || nd > 30) goto done;
            memset(len, 0, 19);
            for (int k = 0; k < nc; k++) len[order[k]] = (uint8_t)take(&b, 3);
            if (build(&h[0], len, 19)) goto done;
            while (i < nl + nd) {
                int s = decode(&b, &h[0]), rep, v = 0;
                if (s < 0 || b.over) goto done;
                if (s < 16) { len[i++] = (uint8_t)s; continue; }
                if (s == 16) { if (!i) goto done; v = len[i - 1]; rep = 3 + (int)take(&b, 2); }
                else rep = s == 17 ? 3 + (int)take(&b, 3) : 11 + (int)take(&b, 7);
                if (i + rep > nl + nd) goto done;
                while (rep--) len[i++] = (uint8_t)v;
            }
            if (build(&h[0], len, nl) || build(&h[1], len + nl, nd)) goto done;
        } else goto done;
        for (;;) {
            int s = decode(&b, &h[0]);
            if (s < 0 || b.over) goto done;
            if (s < 256) { if (w >= max) goto done; out[w++] = (uint8_t)s; continue; }
            if (s == 256) break;
            if ((s -= 257) >= 29) goto done;
            uint32_t l = lbase[s] + take(&b, lext[s]);
            int d = decode(&b, &h[1]);
            if (d < 0 || d >= 30) goto done;
            uint32_t dist = dbase[d] + take(&b, dext[d]);
            if (dist > w) goto done;
            if (l > max - w) { l = max - w; b.over = 1; }
            for (; l; l--, w++) out[w] = out[w - dist];
        }
    }
    *ok = last && !b.over;
done:
    kfree(h);
    return w;
}
uint32_t inflate_zlib(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t max, int *ok) {
    *ok = 0;
    if (n < 2 || (in[0] & 15) != 8 || (in[1] & 0x20)) return 0;
    return inflate_raw(in + 2, n - 2, out, max, ok);
}
uint8_t *gunzip(const uint8_t *in, uint32_t n, uint32_t max, uint32_t *len) {
    if (n < 18 || in[0] != 0x1F || in[1] != 0x8B || in[2] != 8) return 0;
    uint32_t i = 10, fl = in[3];
    if (fl & 4) i += 2 + (in[10] | (uint32_t)in[11] << 8);
    for (int k = 0; k < 2; k++) if (fl & (k ? 16 : 8)) { while (i < n && in[i]) i++; i++; }     /* ім'я файлу, коментар */
    if (fl & 2) i += 2;
    if (i + 8 > n) return 0;
    uint32_t size = in[n - 4] | (uint32_t)in[n - 3] << 8 | (uint32_t)in[n - 2] << 16 | (uint32_t)in[n - 1] << 24;
    if (!size || size > max || size / 1100 > n) size = max;      /* обірваний файл: справжній розмір невідомий */
    uint8_t *o = kmalloc(size);
    int ok;
    if (!o) return 0;
    *len = inflate_raw(in + i, n - i, o, size, &ok);
    if (!*len) { kfree(o); return 0; }
    return o;
}
