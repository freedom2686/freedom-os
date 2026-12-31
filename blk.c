/* Блоковий пристрій з кешем (див. blk.h) */
#include "blk.h"
#include "mem.h"
#include "klib.h"

#define LINE  8u                                  /* секторів у рядку кешу: 4 КБ */
#define SETS  128u
#define WAYS  4u
static struct { uint64_t tag; uint32_t used; int id; } dir[SETS * WAYS];      /* used = 0 - рядок порожній */
static uint8_t *lines;                            /* 0 - пам'яті не вистачило, працюємо без кешу */
static uint32_t tick;

static uint32_t set_of(int id, uint64_t tag) { return (uint32_t)(tag ^ (tag >> 7) ^ (uint32_t)id * 37u) % SETS * WAYS; }
static int find(int id, uint64_t tag) {
    uint32_t s = set_of(id, tag);
    for (uint32_t w = s; w < s + WAYS; w++) if (dir[w].used && dir[w].id == id && dir[w].tag == tag) { dir[w].used = ++tick; return (int)w; }
    return -1;
}
static int inside(const struct blk *b, uint64_t lba, uint64_t n) { return lba <= b->count && n <= b->count - lba && b->start + b->count <= b->d->sectors; }
void blk_forget(int id) { for (uint32_t i = 0; i < SETS * WAYS; i++) if (dir[i].id == id) dir[i].used = 0; }

int blk_read(const struct blk *b, uint64_t lba, uint32_t n, void *buf) {
    if (!inside(b, lba, n)) return -1;
    uint8_t *o = buf;
    lba += b->start;
    if (!lines) lines = kmalloc(SETS * WAYS * LINE * 512);
    if (!lines || n > 2 * LINE) return b->d->rd(b->d->u, lba, n, o);
    while (n) {
        uint64_t tag = lba / LINE;
        uint32_t in = (uint32_t)(lba % LINE), k = LINE - in < n ? LINE - in : n;
        if ((tag + 1) * LINE > b->d->sectors) {       /* хвіст диска, коротший за рядок */
            if (b->d->rd(b->d->u, lba, k, o)) return -1;
        } else {
            int w = find(b->d->id, tag);
            if (w < 0) {
                uint32_t s = set_of(b->d->id, tag), v = s;
                for (uint32_t i = s; i < s + WAYS; i++) if (dir[i].used < dir[v].used) v = i;      /* порожній або найдавніший */
                dir[v].used = 0;
                if (b->d->rd(b->d->u, tag * LINE, LINE, lines + v * LINE * 512)) return -1;
                dir[v].tag = tag; dir[v].id = b->d->id; dir[v].used = ++tick;
                w = (int)v;
            }
            memcpy(o, lines + ((uint32_t)w * LINE + in) * 512, k * 512);
        }
        o += k * 512; lba += k; n -= k;
    }
    return 0;
}
int blk_write(const struct blk *b, uint64_t lba, uint32_t n, const void *buf) {
    if (!inside(b, lba, n)) return -1;
    lba += b->start;
    int r = b->d->wr(b->d->u, lba, n, buf);
    if (!lines) return r;
    for (uint64_t tag = lba / LINE; tag * LINE < lba + n; tag++) {
        int w = find(b->d->id, tag);
        if (w < 0) continue;
        if (r) { dir[w].used = 0; continue; }         /* що саме записалось, невідомо */
        uint64_t a = tag * LINE > lba ? tag * LINE : lba, e = (tag + 1) * LINE < lba + n ? (tag + 1) * LINE : lba + n;
        memcpy(lines + ((uint32_t)w * LINE + (uint32_t)(a % LINE)) * 512, (const uint8_t *)buf + (a - lba) * 512, (uint32_t)(e - a) * 512);
    }
    return r;
}
int blk_flush(const struct blk *b) { return b->d->flush ? b->d->flush(b->d->u) : 0; }

int blk_bytes(const struct blk *b, uint64_t off, void *buf, uint32_t n) {
    uint8_t s[512], *o = buf;
    while (n) {
        uint32_t in = (uint32_t)(off % 512);
        if (!in && n >= 512) {
            uint32_t k = n / 512;
            if (blk_read(b, off / 512, k, o)) return -1;
            o += k * 512; off += k * 512; n -= k * 512;
            continue;
        }
        uint32_t k = 512 - in < n ? 512 - in : n;
        if (blk_read(b, off / 512, 1, s)) return -1;
        memcpy(o, s + in, k);
        o += k; off += k; n -= k;
    }
    return 0;
}
int blk_put(const struct blk *b, uint64_t off, const void *buf, uint32_t n) {
    uint8_t s[512]; const uint8_t *p = buf;
    while (n) {
        uint32_t in = (uint32_t)(off % 512);
        if (!in && n >= 512) {
            uint32_t k = n / 512;
            if (blk_write(b, off / 512, k, p)) return -1;
            p += k * 512; off += k * 512; n -= k * 512;
            continue;
        }
        uint32_t k = 512 - in < n ? 512 - in : n;
        if (blk_read(b, off / 512, 1, s)) return -1;
        memcpy(s + in, p, k);
        if (blk_write(b, off / 512, 1, s)) return -1;
        p += k; off += k; n -= k;
    }
    return 0;
}
int blk_zero(const struct blk *b, uint64_t lba, uint64_t n) {
    uint32_t c = n > 2048 ? 2048 : (uint32_t)n;
    if (!n) return 0;
    uint8_t *z = kmalloc(c * 512);
    if (!z) return -1;
    memset(z, 0, c * 512);
    int r = 0;
    for (; n && !r; lba += c, n -= c) { if (c > n) c = (uint32_t)n; r = blk_write(b, lba, c, z); }
    kfree(z);
    return r;
}

/* ---- Unicode ---- */
int u16_to_utf8(const uint8_t *s, int n, char *o, int max) {
    int k = 0;
    for (int i = 0; i < n; i++) {
        uint32_t c = le16(s + 2 * i);
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && (le16(s + 2 * i + 2) & 0xFC00) == 0xDC00) c = 0x10000 + ((c & 0x3FF) << 10) + (le16(s + 2 * ++i) & 0x3FF);
        else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;      /* половинка сурогатної пари */
        int l = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (k + l >= max) { o[k] = 0; return -1; }
        if (l == 1) o[k++] = (char)c;
        else {
            o[k++] = (char)((l == 2 ? 0xC0 : l == 3 ? 0xE0 : 0xF0) | c >> 6 * (l - 1));
            for (int q = l - 2; q >= 0; q--) o[k++] = (char)(0x80 | (c >> 6 * q & 63));
        }
    }
    o[k] = 0;
    return k;
}
int utf8_to_u16(const char *s, uint16_t *o, int max) {
    int k = 0;
    while (*s) {
        uint8_t b = (uint8_t)*s++;
        int more = b < 0x80 ? 0 : b >= 0xC2 && b < 0xE0 ? 1 : b >= 0xE0 && b < 0xF0 ? 2 : b >= 0xF0 && b < 0xF5 ? 3 : -1;
        if (more < 0) return -1;
        uint32_t c = more == 0 ? b : more == 1 ? b & 31u : more == 2 ? b & 15u : b & 7u;
        for (int i = 0; i < more; i++) { if (((uint8_t)*s & 0xC0) != 0x80) return -1; c = c << 6 | ((uint8_t)*s++ & 63); }
        if ((more == 2 && c < 0x800) || (more == 3 && (c < 0x10000 || c > 0x10FFFF)) || (c >= 0xD800 && c < 0xE000)) return -1;
        if (k + (c > 0xFFFF) >= max) return -1;
        if (c > 0xFFFF) { o[k++] = (uint16_t)(0xD800 + ((c - 0x10000) >> 10)); o[k++] = (uint16_t)(0xDC00 + ((c - 0x10000) & 0x3FF)); }
        else o[k++] = (uint16_t)c;
    }
    return k;
}
uint16_t u16_upper(uint16_t c) {
    if (c < 0x80) return c >= 'a' && c <= 'z' ? (uint16_t)(c - 32) : c;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return (uint16_t)(c - 32);
    if (c == 0xFF) return 0x178;
    if ((c >= 0x100 && c < 0x138) || (c >= 0x14A && c < 0x178)) return c == 0x131 ? 'I' : c & 1 ? (uint16_t)(c - 1) : c;
    if ((c >= 0x139 && c < 0x149) || (c >= 0x179 && c < 0x17F)) return c & 1 ? c : (uint16_t)(c - 1);
    if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) return (uint16_t)(c - 32);
    if (c >= 0x430 && c < 0x450) return (uint16_t)(c - 32);
    if (c >= 0x450 && c < 0x460) return (uint16_t)(c - 80);
    if ((c >= 0x460 && c < 0x482) || (c >= 0x48A && c < 0x4C0) || (c >= 0x4D0 && c < 0x530)) return c & 1 ? (uint16_t)(c - 1) : c;      /* ґ -> Ґ */
    return c;
}
