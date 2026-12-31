/* Таблиці розділів MBR і GPT (див. part.h) */
#include "part.h"
#include "mem.h"
#include "klib.h"

#define GPT_ENTS  128u                            /* записів у новій таблиці */
#define GPT_ESZ   128u

static const struct { uint8_t mbr, guid[16]; const char *name; } kinds[] = {      /* порядок PK_*, далі - лише для показу. GUID - у порядку байтів на диску */
    { 0x0C, { 0xA2,0xA0,0xD0,0xEB,0xE5,0xB9,0x33,0x44,0x87,0xC0,0x68,0xB6,0xB7,0x26,0x99,0xC7 }, "Basic data" },
    { 0x07, { 0xA2,0xA0,0xD0,0xEB,0xE5,0xB9,0x33,0x44,0x87,0xC0,0x68,0xB6,0xB7,0x26,0x99,0xC7 }, "Basic data" },
    { 0x7F, { 0x52,0x3C,0x1F,0x7B,0x0D,0x9E,0x6B,0x4A,0x8C,0x41,0x5D,0x2E,0x6F,0x0A,0x9B,0x37 }, "Freedom OS" },
    { 0x83, { 0xAF,0x3D,0xC6,0x0F,0x83,0x84,0x72,0x47,0x8E,0x79,0x3D,0x69,0xD8,0x47,0x7D,0xE4 }, "Linux" },
    { 0xEF, { 0x28,0x73,0x2A,0xC1,0x1F,0xF8,0xD2,0x11,0xBA,0x4B,0x00,0xA0,0xC9,0x3E,0xC9,0x3B }, "EFI system" },
    { 0x00, { 0x16,0xE3,0xC9,0xE3,0x5C,0x0B,0xB8,0x4D,0x81,0x7D,0xF9,0x2D,0xF0,0x02,0x15,0xAE }, "Microsoft reserved" },
    { 0x27, { 0xA4,0xBB,0x94,0xDE,0xD1,0x06,0x40,0x4D,0xA1,0x6A,0xBF,0xD5,0x01,0x79,0xD6,0xAC }, "Windows recovery" },
    { 0x00, { 0x48,0x61,0x68,0x21,0x49,0x64,0x6F,0x6E,0x74,0x4E,0x65,0x65,0x64,0x45,0x46,0x49 }, "BIOS boot" },
    { 0x82, { 0x6D,0xFD,0x57,0x06,0xAB,0xA4,0xC4,0x43,0x84,0xE5,0x09,0x33,0xC8,0x4B,0x4F,0x4F }, "Linux swap" },
    { 0x8E, { 0x79,0xD3,0xD6,0xE6,0x07,0xF5,0xC2,0x44,0xA2,0x3C,0x23,0x8F,0x2A,0x3D,0xF9,0x28 }, "Linux LVM" },
};
#define NKINDS (sizeof kinds / sizeof kinds[0])

static uint32_t crc32(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ ((c & 1) ? 0xEDB88320u : 0); }
    return ~c;
}
static uint32_t rnd(uint32_t *s) { uint32_t x = *s ? *s : 0x2545F491u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return *s = x; }
static void new_guid(uint8_t *g, uint32_t *s) { for (int i = 0; i < 4; i++) wle32(g + 4 * i, rnd(s)); g[7] = (uint8_t)((g[7] & 0x0F) | 0x40); g[8] = (uint8_t)((g[8] & 0x3F) | 0x80); }
static int zero(const uint8_t *p, uint32_t n) { while (n--) if (*p++) return 0; return 1; }

/* ================= MBR ================= */
static int is_ext(uint8_t t) { return t == 0x05 || t == 0x0F || t == 0x85; }
static int fs_boot(const uint8_t *s) {            /* диск без розділів: у секторі 0 - файлова система, а не таблиця */
    uint32_t bps = le16(s + 11);
    if (!memcmp(s + 3, "NTFS    ", 8) || !memcmp(s + 3, "EXFAT   ", 8) || !memcmp(s + 3, "-FVE-FS-", 8)) return 1;
    return (bps == 512 || bps == 1024 || bps == 2048 || bps == 4096) && (!memcmp(s + 54, "FAT", 3) || !memcmp(s + 82, "FAT32", 5));
}
static int mbr_valid(const uint8_t *s) {
    if (s[510] != 0x55 || s[511] != 0xAA || fs_boot(s)) return 0;
    for (int i = 0; i < 4; i++) if (s[446 + 16 * i] & 0x7F) return 0;
    return 1;
}
static void put_entry(uint8_t *e, uint8_t boot, uint8_t type, uint32_t start, uint32_t count) {
    e[0] = boot; e[4] = type;
    for (int k = 0; k < 2; k++) {                 /* застаріла адреса "циліндр-головка-сектор": 255 головок, 63 сектори */
        uint32_t l = k ? start + count - 1 : start, c = l / (255 * 63), h = l / 63 % 255, s = l % 63 + 1;
        uint8_t *q = e + (k ? 5 : 1);
        if (c > 1023) { q[0] = 0xFE; q[1] = 0xFF; q[2] = 0xFF; } else { q[0] = (uint8_t)h; q[1] = (uint8_t)(s | (c >> 2 & 0xC0)); q[2] = (uint8_t)c; }
    }
    wle32(e + 8, start); wle32(e + 12, count);
}
static void add(struct ptable *t, struct part *p, uint64_t limit) {      /* вставити за зростанням початку */
    if (t->n >= PART_MAX || p->start >= limit || !p->count) return;
    if (p->count > limit - p->start) p->count = limit - p->start;
    int i = t->n++;
    for (; i > 0 && (t->p[i - 1].start > p->start || (t->p[i - 1].start == p->start && p->container)); i--) t->p[i] = t->p[i - 1];
    t->p[i] = *p;
}
/* Ланцюжок логічних розділів. f отримує сектор EBR, його адресу й порядковий номер розділу (-1 - запис порожній); 1 = досить */
static int walk_ebr(const struct blk *d, uint64_t ext, uint64_t len, int (*f)(void *u, uint8_t *s, uint64_t lba, int num), void *u) {
    uint8_t s[512];
    uint64_t at = ext;
    for (int k = 0, num = 5; k < PART_MAX; k++) {
        if (blk_read(d, at, 1, s)) return PE_IO;
        if (s[510] != 0x55 || s[511] != 0xAA) return PE_OK;
        int used = s[446 + 4] && le32(s + 446 + 12);
        if (f(u, s, at, used ? num : -1)) return PE_OK;
        num += used;
        uint32_t nx = le32(s + 462 + 8);
        if (!is_ext(s[462 + 4]) || !nx || nx >= len) return PE_OK;
        at = ext + nx;
    }
    return PE_OK;
}
struct scan { struct ptable *t; uint64_t limit; };
static int scan_ebr(void *u, uint8_t *s, uint64_t lba, int num) {
    struct scan *c = u; struct part p; const uint8_t *e = s + 446;
    if (num < 0) return 0;
    memset(&p, 0, sizeof p);
    p.num = num; p.type = e[4]; p.boot = e[0] >> 7; p.start = lba + le32(e + 8); p.count = le32(e + 12);
    add(c->t, &p, c->limit);
    return 0;
}

/* ================= GPT ================= */
struct gpt { uint8_t h[512]; uint8_t *e; uint32_t n, esz, bytes; };      /* e - усі записи: зміни торкаються лише потрібного, решта лишається як була */
static uint32_t ent_sectors(const struct gpt *g) { return (g->bytes + 511) / 512; }

static int gpt_try(const struct blk *d, uint64_t lba, struct gpt *g) {      /* 0 = копія справна */
    if (lba >= d->count || blk_read(d, lba, 1, g->h)) return -1;
    uint8_t *h = g->h; uint32_t hs = le32(h + 12), crc = le32(h + 16);
    if (memcmp(h, "EFI PART", 8) || hs < 92 || hs > 512 || le64(h + 24) != lba) return -1;
    wle32(h + 16, 0);
    uint32_t real = crc32(h, hs);
    wle32(h + 16, crc);
    g->n = le32(h + 80); g->esz = le32(h + 84); g->bytes = g->n * g->esz;
    uint64_t first = le64(h + 40), last = le64(h + 48), at = le64(h + 72);
    if (real != crc || g->esz < 128 || g->esz > 4096 || (g->esz & 7) || !g->n || g->n > 1024 || first > last || last >= d->count || at >= d->count) return -1;
    if (!(g->e = kmalloc(ent_sectors(g) * 512))) return -1;
    if (blk_read(d, at, ent_sectors(g), g->e) || crc32(g->e, g->bytes) != le32(h + 88)) { kfree(g->e); g->e = 0; return -1; }
    return 0;
}
static int gpt_load(const struct blk *d, struct gpt *g, int *damaged) {
    struct gpt b;
    memset(g, 0, sizeof *g); memset(&b, 0, sizeof b);
    *damaged = 0;
    if (!gpt_try(d, 1, g)) {
        if (le64(g->h + 32) != d->count - 1 || gpt_try(d, d->count - 1, &b)) *damaged = 2;      /* також коли диск збільшили: запасна копія вже не в кінці */
        kfree(b.e);
        return 0;
    }
    if (gpt_try(d, d->count - 1, g)) return -1;
    *damaged = 1;
    return 0;
}
static void gpt_seal(const struct blk *d, struct gpt *g, int backup) {      /* заголовок для однієї з копій */
    uint64_t end = d->count - 1;
    uint8_t *h = g->h;
    wle64(h + 24, backup ? end : 1); wle64(h + 32, backup ? 1 : end); wle64(h + 72, backup ? end - ent_sectors(g) : 2);
    wle64(h + 48, end - ent_sectors(g) - 1);
    if (le64(h + 40) < 2 + ent_sectors(g)) wle64(h + 40, 2 + ent_sectors(g));
    wle32(h + 88, crc32(g->e, g->bytes));
    wle32(h + 16, 0); wle32(h + 16, crc32(h, le32(h + 12)));
}
static int gpt_save(const struct blk *d, struct gpt *g) {      /* спершу запасна копія, потім головна: одна завжди ціла */
    uint8_t m[512];
    uint32_t es = ent_sectors(g);
    if (blk_read(d, 0, 1, m)) return PE_IO;
    for (int copy = 1; copy >= 0; copy--) {
        gpt_seal(d, g, copy);
        if (blk_write(d, le64(g->h + 72), es, g->e) || blk_write(d, copy ? d->count - 1 : 1, 1, g->h) || blk_flush(d)) return PE_IO;
    }
    int ee = 0;                                               /* захисний MBR: старі програми бачать один зайнятий розділ */
    if (m[510] == 0x55 && m[511] == 0xAA) for (int i = 0; i < 4; i++) if (m[446 + 16 * i + 4] == 0xEE) {
        ee = 1;
        if (zero(m + 446, 16 * (uint32_t)i) && zero(m + 446 + 16 * (i + 1), 16 * (3 - (uint32_t)i))) ee = 0;      /* звичайний, не гібридний: оновити розмір */
    }
    if (!ee) {
        memset(m + 446, 0, 64);
        put_entry(m + 446, 0, 0xEE, 1, d->count - 1 > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)(d->count - 1));
        m[446 + 1] = 0; m[446 + 2] = 2; m[446 + 3] = 0;
        m[510] = 0x55; m[511] = 0xAA;
        if (blk_write(d, 0, 1, m) || blk_flush(d)) return PE_IO;
    }
    return PE_OK;
}

/* ================= спільне ================= */
int part_scan(const struct blk *d, struct ptable *t) {
    uint8_t s[512]; struct part p; int gpt = 0;
    memset(t, 0, sizeof *t);
    if (d->count < 2 || blk_read(d, 0, 1, s)) return PE_IO;
    int mbr = mbr_valid(s);
    if (mbr) for (int i = 0; i < 4; i++) if (s[446 + 16 * i + 4] == 0xEE) gpt = 1;
    if (gpt) {
        struct gpt g;
        if (!gpt_load(d, &g, &t->damaged)) {
            t->kind = PT_GPT; t->first = le64(g.h + 40); t->last = le64(g.h + 48);
            for (uint32_t i = 0; i < g.n; i++) {
                const uint8_t *e = g.e + i * g.esz;
                uint64_t a = le64(e + 32), b = le64(e + 40);
                if (zero(e, 16) || a > b) continue;
                memset(&p, 0, sizeof p);
                p.num = (int)i + 1; p.start = a; p.count = b - a + 1; memcpy(p.guid, e, 16);
                int len = 0;
                while (len < 36 && le16(e + 56 + 2 * len)) len++;
                u16_to_utf8(e + 56, len, p.name, sizeof p.name);
                add(t, &p, d->count);
            }
            kfree(g.e);
            return PE_OK;
        }
        t->damaged = 1;                                       /* обидві копії зіпсовані: показуємо, що є в MBR */
    }
    if (!mbr) return PE_OK;
    t->kind = PT_MBR; t->first = 1; t->last = d->count - 1 > 0xFFFFFFFEu ? 0xFFFFFFFEu : d->count - 1;
    for (int i = 0; i < 4; i++) {
        const uint8_t *e = s + 446 + 16 * i;
        memset(&p, 0, sizeof p);
        p.num = i + 1; p.type = e[4]; p.boot = e[0] >> 7; p.start = le32(e + 8); p.count = le32(e + 12); p.container = (uint8_t)is_ext(e[4]);
        if (!p.type || !p.count || !p.start) continue;
        add(t, &p, d->count);
        if (p.container) { struct scan c = { t, d->count }; if (walk_ebr(d, p.start, p.count, scan_ebr, &c)) return PE_IO; }
    }
    return PE_OK;
}

int part_gap(const struct ptable *t, int i, uint64_t *start, uint64_t *count) {
    uint64_t at = t->first;
    for (int k = 0; k <= t->n; k++) {
        const struct part *p = k < t->n ? &t->p[k] : 0;
        if (p && t->kind == PT_MBR && p->num > 4) continue;   /* логічні - усередині розширеного */
        uint64_t end = p ? p->start : t->last + 1, a = (at + PART_ALIGN - 1) / PART_ALIGN * PART_ALIGN, b = end / PART_ALIGN * PART_ALIGN;
        if (b > a && !i--) { *start = a; *count = b - a; return 1; }
        if (p && p->start + p->count > at) at = p->start + p->count;
    }
    return 0;
}

int part_new(const struct blk *d, int kind, uint32_t seed) {
    if (kind != PT_MBR && kind != PT_GPT) return PE_INVAL;
    if (d->count < 4 * PART_ALIGN) return PE_NOSPACE;
    if (blk_zero(d, 0, PART_ALIGN) || blk_zero(d, d->count - 64, 64)) return PE_IO;      /* стерти сліди обох таблиць */
    if (kind == PT_MBR) {
        uint8_t s[512];
        memset(s, 0, sizeof s);
        wle32(s + 440, rnd(&seed)); s[510] = 0x55; s[511] = 0xAA;
        return blk_write(d, 0, 1, s) || blk_flush(d) ? PE_IO : PE_OK;
    }
    struct gpt g;
    memset(&g, 0, sizeof g);
    g.n = GPT_ENTS; g.esz = GPT_ESZ; g.bytes = g.n * g.esz;
    if (!(g.e = kmalloc(g.bytes))) return PE_NOMEM;
    memset(g.e, 0, g.bytes);
    memcpy(g.h, "EFI PART", 8); wle32(g.h + 8, 0x10000); wle32(g.h + 12, 92); wle32(g.h + 80, g.n); wle32(g.h + 84, g.esz);
    new_guid(g.h + 56, &seed);
    int r = gpt_save(d, &g);
    kfree(g.e);
    return r;
}

/* Таблиця, у яку безпечно писати: обидві зіпсовані копії GPT ми б лише добили */
static int writable(const struct blk *d, struct ptable *t) {
    int r = part_scan(d, t);
    if (r) return r;
    if (t->kind == PT_EMPTY || (t->kind == PT_MBR && t->damaged)) return PE_NOTABLE;
    return PE_OK;
}
static const struct part *by_num(const struct ptable *t, int num) { for (int i = 0; i < t->n; i++) if (t->p[i].num == num) return &t->p[i]; return 0; }

int part_add(const struct blk *d, int what, uint64_t at, uint64_t count, const char *name, uint32_t seed) {
    if (what < 0 || what >= PK_KINDS) return PE_INVAL;
    struct ptable *t = kmalloc(sizeof *t);
    if (!t) return PE_NOMEM;
    int r = writable(d, t), num = 0;
    uint64_t a, c, start = 0, have = 0;
    for (int i = 0; !r && part_gap(t, i, &a, &c); i++) if (at ? a == at : count ? c >= count && !have : c > have) { start = a; have = c; }      /* з розміром - перша придатна, без - найбільша */
    if (count) count = (count + PART_ALIGN - 1) / PART_ALIGN * PART_ALIGN;
    if (!r && (!have || count > have)) r = PE_NOSPACE;
    if (!count) count = have;
    if (!r && t->kind == PT_MBR) {
        uint8_t s[512];
        if (blk_read(d, 0, 1, s)) r = PE_IO;
        else {
            for (int i = 3; i >= 0; i--) if (!s[446 + 16 * i + 4]) num = i + 1;
            if (!num) r = PE_FULL;
            else {
                memset(s + 446 + 16 * (num - 1), 0, 16);
                put_entry(s + 446 + 16 * (num - 1), 0, kinds[what].mbr, (uint32_t)start, (uint32_t)count);
                if (blk_write(d, 0, 1, s) || blk_flush(d)) r = PE_IO;
            }
        }
    } else if (!r) {
        struct gpt g; int dm;
        if (gpt_load(d, &g, &dm)) r = PE_IO;
        else {
            for (uint32_t i = g.n; i-- > 0;) if (zero(g.e + i * g.esz, 16)) num = (int)i + 1;
            if (!num) r = PE_FULL;
            else {
                uint8_t *e = g.e + (uint32_t)(num - 1) * g.esz; uint16_t u[36]; int l = name && name[0] ? utf8_to_u16(name, u, 36) : 0;
                memset(e, 0, g.esz);
                memcpy(e, kinds[what].guid, 16);
                new_guid(e + 16, &seed);
                wle64(e + 32, start); wle64(e + 40, start + count - 1);
                for (int i = 0; i < l; i++) wle16(e + 56 + 2 * i, u[i]);
                r = gpt_save(d, &g);
            }
            kfree(g.e);
        }
    }
    kfree(t);
    return r ? r : num;
}

struct cut { int num, done; const struct blk *d; uint64_t prev; uint8_t ps[512]; };
static int cut_ebr(void *u, uint8_t *s, uint64_t lba, int num) {
    struct cut *c = u;
    if (num != c->num) { c->prev = lba; memcpy(c->ps, s, 512); return 0; }
    if (!c->prev) { memset(s + 446, 0, 16); c->done = blk_write(c->d, lba, 1, s) ? PE_IO : 1; }      /* перший EBR - початок ланцюжка, його лишаємо порожнім */
    else { memcpy(c->ps + 462, s + 462, 16); c->done = blk_write(c->d, c->prev, 1, c->ps) ? PE_IO : 1; }
    return 1;
}
int part_del(const struct blk *d, int num) {
    struct ptable *t = kmalloc(sizeof *t);
    if (!t) return PE_NOMEM;
    int r = writable(d, t);
    const struct part *p = r ? 0 : by_num(t, num), *ext = 0;
    if (!r && !p) r = PE_NOENT;
    if (!r && t->kind == PT_MBR) {
        for (int i = 0; i < t->n; i++) { if (t->p[i].container && num > 4) ext = &t->p[i]; if (p->container && t->p[i].num > 4) r = PE_BUSY; }
        uint8_t s[512];
        if (r) { }
        else if (num > 4) {
            struct cut c = { num, 0, d, 0, { 0 } };
            r = walk_ebr(d, ext->start, ext->count, cut_ebr, &c);
            if (!r && c.done != 1) r = c.done ? c.done : PE_NOENT;
            if (!r && blk_flush(d)) r = PE_IO;
        } else if (blk_read(d, 0, 1, s)) r = PE_IO;
        else { memset(s + 446 + 16 * (num - 1), 0, 16); if (blk_write(d, 0, 1, s) || blk_flush(d)) r = PE_IO; }
    } else if (!r) {
        struct gpt g; int dm;
        if (gpt_load(d, &g, &dm)) r = PE_IO;
        else { memset(g.e + (uint32_t)(num - 1) * g.esz, 0, g.esz); r = gpt_save(d, &g); kfree(g.e); }
    }
    kfree(t);
    return r;
}

struct ret { int num, done; const struct blk *d; uint8_t type; };
static int ret_ebr(void *u, uint8_t *s, uint64_t lba, int num) {
    struct ret *c = u;
    if (num != c->num) return 0;
    s[446 + 4] = c->type; c->done = blk_write(c->d, lba, 1, s) ? PE_IO : 1;
    return 1;
}
int part_retype(const struct blk *d, int num, int what) {
    struct ptable *t = kmalloc(sizeof *t);
    if (!t) return PE_NOMEM;
    int r = writable(d, t);
    const struct part *p = r ? 0 : by_num(t, num);
    if (!r && (!p || p->container)) r = PE_NOENT;
    if (!r && t->kind == PT_MBR) {
        uint8_t s[512];
        if (num > 4) {
            struct ret c = { num, 0, d, kinds[what].mbr };
            for (int i = 0; i < t->n; i++) if (t->p[i].container && !c.done) r = walk_ebr(d, t->p[i].start, t->p[i].count, ret_ebr, &c);
            if (!r && c.done != 1) r = PE_IO;
        } else if (blk_read(d, 0, 1, s)) r = PE_IO;
        else { s[446 + 16 * (num - 1) + 4] = kinds[what].mbr; if (blk_write(d, 0, 1, s)) r = PE_IO; }
        if (!r && blk_flush(d)) r = PE_IO;
    } else if (!r) {
        struct gpt g; int dm;
        if (gpt_load(d, &g, &dm)) r = PE_IO;
        else { memcpy(g.e + (uint32_t)(num - 1) * g.esz, kinds[what].guid, 16); r = gpt_save(d, &g); kfree(g.e); }
    }
    kfree(t);
    return r;
}

const char *part_type_name(const struct ptable *t, const struct part *p) {
    if (t->kind == PT_GPT) { for (uint32_t i = 0; i < NKINDS; i++) if (!memcmp(p->guid, kinds[i].guid, 16)) return kinds[i].name; return "Other"; }
    switch (p->type) {
    case 0x01: case 0x04: case 0x06: case 0x0E: return "FAT12/16";
    case 0x0B: case 0x0C: return "FAT32";
    case 0x07: return "NTFS/exFAT";
    case 0x05: case 0x0F: case 0x85: return "Extended";
    case 0xEE: return "GPT protective";
    }
    for (uint32_t i = 0; i < NKINDS; i++) if (kinds[i].mbr && kinds[i].mbr == p->type) return kinds[i].name;
    return "Other";
}
const char *part_strerror(int e) {
    switch (e) {
    case PE_OK: return "ok";
    case PE_IO: return "disk I/O error";
    case PE_FULL: return "no free slot in the partition table";
    case PE_NOSPACE: return "not enough free space";
    case PE_NOENT: return "no such partition";
    case PE_BUSY: return "the extended partition still has logical partitions";
    case PE_NOMEM: return "out of memory";
    case PE_NOTABLE: return "the disk has no (healthy) partition table";
    default: return "invalid argument";
    }
}
