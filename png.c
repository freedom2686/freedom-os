/* PNG: фільтри None/Sub/Up на рядок, один блок deflate з фіксованими кодами, збіги шукаємо за хешем трьох байтів. */
#include "png.h"
#include "klib.h"
#include "mem.h"

struct out { uint8_t *p; uint32_t n, cap; uint64_t acc; int nb, oom; };
static void byte(struct out *o, uint8_t b) {
    if (o->n == o->cap) {
        uint8_t *q = o->oom || o->cap > 32u << 20 ? 0 : kmalloc(o->cap * 2);
        if (!q) { o->oom = 1; o->n = 0; }
        else { memcpy(q, o->p, o->n); kfree(o->p); o->p = q; o->cap *= 2; }
    }
    o->p[o->n++] = b;
}
static void be32(struct out *o, uint32_t v) { for (int i = 24; i >= 0; i -= 8) byte(o, (uint8_t)(v >> i)); }
static void bits(struct out *o, uint32_t v, int n) { o->acc |= (uint64_t)v << o->nb; o->nb += n; while (o->nb >= 8) { byte(o, (uint8_t)o->acc); o->acc >>= 8; o->nb -= 8; } }
static void code(struct out *o, uint32_t v, int n) { uint32_t r = 0; for (int i = 0; i < n; i++) r |= (v >> i & 1) << (n - 1 - i); bits(o, r, n); }      /* коди Гаффмана - від старшого біта */
static void lit(struct out *o, int s) {
    if (s < 144) code(o, (uint32_t)(0x30 + s), 8); else if (s < 256) code(o, (uint32_t)(0x190 + s - 144), 9); else if (s < 280) code(o, (uint32_t)(s - 256), 7); else code(o, (uint32_t)(0xC0 + s - 280), 8);
}
static void match(struct out *o, uint32_t len, uint32_t dist) {
    if (len == 258) lit(o, 285);
    else if (len < 11) lit(o, (int)(254 + len));
    else { uint32_t l = len - 3; int e = 0; while (l >> (e + 3)) e++; lit(o, 257 + e * 4 + 4 + (int)(l >> e) - 4); bits(o, l & ((1u << e) - 1), e); }
    uint32_t d = dist - 1;
    if (d < 4) { code(o, d, 5); return; }
    int e = 0;
    while (d >> (e + 2)) e++;
    code(o, (uint32_t)(e * 2 + 2) + (d >> e & 1), 5); bits(o, d & ((1u << e) - 1), e);
}
static uint32_t hash(const uint8_t *p) { return ((uint32_t)p[0] << 16 ^ (uint32_t)p[1] << 8 ^ p[2]) * 2654435761u >> 17; }
static void deflate(struct out *o, const uint8_t *d, uint32_t n, int32_t *head, int32_t *prev) {
    for (int i = 0; i < 32768; i++) head[i] = -1;
    bits(o, 1, 1); bits(o, 1, 2);
    for (uint32_t i = 0; i < n;) {
        uint32_t best = 0, at = 0, lim = n - i < 258 ? n - i : 258;
        if (lim >= 3) for (int32_t q = head[hash(d + i)], t = 48; q >= 0 && t && i - (uint32_t)q <= 32768; q = prev[q & 32767], t--) {
            uint32_t k = 0;
            while (k < lim && d[(uint32_t)q + k] == d[i + k]) k++;
            if (k > best) { best = k; at = i - (uint32_t)q; if (k == lim) break; }
        }
        uint32_t step = best >= 4 || (best == 3 && at < 4096) ? best : 1;
        if (step > 1) match(o, best, at); else lit(o, d[i]);
        for (; step; step--, i++) if (i + 3 <= n) { uint32_t h = hash(d + i); prev[i & 32767] = head[h]; head[h] = (int32_t)i; }
    }
    lit(o, 256);
    if (o->nb) bits(o, 0, 8 - o->nb);
}
static uint32_t crc(const uint8_t *p, uint32_t n) { uint32_t c = 0xFFFFFFFFu; while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1; } return ~c; }
static uint32_t chunk(struct out *o, const char *t) { uint32_t at = o->n; be32(o, 0); for (int i = 0; i < 4; i++) byte(o, (uint8_t)t[i]); return at; }
static void end(struct out *o, uint32_t at) { if (o->oom) return; uint32_t n = o->n - at - 8; put32(o->p + at, n); be32(o, crc(o->p + at + 4, n + 4)); }

uint8_t *png_encode(const uint32_t *px, int w, int h, uint32_t *len) {
    struct out o; memset(&o, 0, sizeof o);
    uint32_t rb = (uint32_t)w * 3 + 1, rn = rb * (uint32_t)h, a = 1, b = 0;
    uint8_t *raw = kmalloc(rn); int32_t *tab = kmalloc(2 * 32768 * 4);
    o.cap = 65536; o.p = kmalloc(o.cap);
    if (!raw || !tab || !o.p) { kfree(raw); kfree(tab); kfree(o.p); return 0; }
    for (int y = 0; y < h; y++) {                             /* фільтр - той, після якого менше ненульових байтів */
        const uint32_t *r = px + (size_t)y * (size_t)w, *u = y ? r - w : 0; uint8_t *q = raw + (uint32_t)y * rb; uint32_t cost[3] = { 0, 0, 0 }; int f = 0;
#define CH(p, s) ((uint8_t)((p) >> (s)))
        for (int x = 0; x < w; x++) for (int s = 0; s < 24; s += 8) { uint8_t v = CH(r[x], s); cost[0] += v && v != 255; cost[1] += v != (x ? CH(r[x - 1], s) : 0); cost[2] += v != (u ? CH(u[x], s) : 0); }
        if (cost[1] < cost[f]) f = 1;
        if (cost[2] < cost[f]) f = 2;
        *q++ = (uint8_t)f;
        for (int x = 0; x < w; x++) for (int s = 16; s >= 0; s -= 8) *q++ = (uint8_t)(CH(r[x], s) - (f == 1 ? (x ? CH(r[x - 1], s) : 0) : f == 2 ? (u ? CH(u[x], s) : 0) : 0));
    }
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    for (int i = 0; i < 8; i++) byte(&o, sig[i]);
    uint32_t at = chunk(&o, "IHDR");
    be32(&o, (uint32_t)w); be32(&o, (uint32_t)h); byte(&o, 8); byte(&o, 2); byte(&o, 0); byte(&o, 0); byte(&o, 0);
    end(&o, at);
    at = chunk(&o, "IDAT");
    byte(&o, 0x78); byte(&o, 0x01);
    deflate(&o, raw, rn, tab, tab + 32768);
    for (uint32_t i = 0; i < rn; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
    be32(&o, b << 16 | a);
    end(&o, at);
    at = chunk(&o, "IEND"); end(&o, at);
    kfree(raw); kfree(tab);
    if (o.oom) { kfree(o.p); return 0; }
    *len = o.n;
    return o.p;
}
