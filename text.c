/* Шрифти TrueType: таблиці cmap, hmtx, glyf -> контури -> згладжені маски літер із кешем. Файли шрифтів вбудовані
 * в ядро (fonts.s) і перевірені, тож тут лише мінімальний захист від виходу за їхні межі. */
#include "text.h"
#include "raster.h"
#include "klib.h"
#include "mem.h"

extern const uint8_t font_sans[], font_sans_end[], font_bold[], font_bold_end[], font_mono[], font_mono_end[], font_fixel[], font_fixel_end[], font_fixelb[], font_fixelb_end[],
    font_arsenal[], font_arsenal_end[], font_arsenalb[], font_arsenalb_end[];

struct face { const uint8_t *d, *e; uint32_t glyf, loca, hmtx, cmap; int upem, asc, desc, gap, nh, ng, longloca; };
enum { F_SANS, F_BOLD, F_MONO, F_FIXEL, F_FIXELB, F_ARSENAL, F_ARSENALB, FACES };
static struct face faces[FACES];
static int ready;

static int s16(const uint8_t *p) { return (int16_t)get16(p); }
static uint32_t table(const struct face *f, const char *t) {
    for (uint32_t i = 0, n = get16(f->d + 4); i < n; i++) if (!memcmp(f->d + 12 + i * 16, t, 4)) return get32(f->d + 12 + i * 16 + 8);
    return 0;
}
static void open_face(struct face *f, const uint8_t *d, const uint8_t *e) {
    f->d = d; f->e = e;
    const uint8_t *head = d + table(f, "head"), *hhea = d + table(f, "hhea");
    f->upem = (int)get16(head + 18); f->longloca = (int)get16(head + 50);
    f->asc = s16(hhea + 4); f->desc = -s16(hhea + 6); f->gap = s16(hhea + 8); f->nh = (int)get16(hhea + 34);
    f->ng = (int)get16(d + table(f, "maxp") + 4);
    f->glyf = table(f, "glyf"); f->loca = table(f, "loca"); f->hmtx = table(f, "hmtx");
    uint32_t cm = table(f, "cmap");
    for (uint32_t i = 0, n = get16(d + cm + 2); i < n; i++) { uint32_t o = cm + get32(d + cm + 4 + i * 8 + 4); if (get16(d + o) == 4) f->cmap = o; }
}
static void init(void) {
    uint32_t f = irq_save();
    static const struct { const uint8_t *d, *e; } src[FACES] = { { font_sans, font_sans_end }, { font_bold, font_bold_end }, { font_mono, font_mono_end }, { font_fixel, font_fixel_end }, { font_fixelb, font_fixelb_end },
        { font_arsenal, font_arsenal_end }, { font_arsenalb, font_arsenalb_end } };
    if (!ready) { for (int i = 0; i < FACES; i++) open_face(&faces[i], src[i].d, src[i].e); ready = 1; }
    irq_restore(f);
}
static const struct face *face(int fl) { if (!ready) init(); int b = fl & TF_BOLD; return &faces[fl & TF_MONO ? F_MONO : fl & TF_FIXEL ? F_FIXEL + b : fl & TF_ARSENAL ? F_ARSENAL + b : F_SANS + b]; }

static int gid(const struct face *f, uint32_t cp) {          /* cmap, формат 4 */
    const uint8_t *t = f->d + f->cmap;
    if (cp > 0xFFFF || !f->cmap) return 0;
    uint32_t sc = get16(t + 6) / 2, lo = 0, hi = sc;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (get16(t + 14 + m * 2) < cp) lo = m + 1; else hi = m; }
    if (lo >= sc) return 0;
    uint32_t st = get16(t + 16 + sc * 2 + lo * 2), delta = get16(t + 16 + sc * 4 + lo * 2);
    const uint8_t *ro = t + 16 + sc * 6 + lo * 2;
    if (cp < st) return 0;
    if (!get16(ro)) return (int)((cp + delta) & 0xFFFF);
    const uint8_t *g = ro + get16(ro) + (cp - st) * 2;
    if (g + 2 > f->e || !get16(g)) return 0;
    return (int)((get16(g) + delta) & 0xFFFF);
}
static int adv_units(const struct face *f, int g) { if (g >= f->nh) g = f->nh - 1; return (int)get16(f->d + f->hmtx + (uint32_t)g * 4); }
/* Шрифт, у якому є цей символ: стрілки й рамки - лише в моноширинному */
static const struct face *pick(int fl, uint32_t cp, int *g) {
    const struct face *f = face(fl), *q = f;
    if ((*g = gid(f, cp))) return f;
    if (f != &faces[F_SANS + (fl & TF_BOLD)] && (*g = gid(q = &faces[F_SANS + (fl & TF_BOLD)], cp))) return q;
    if (f != &faces[2] && (*g = gid(q = &faces[2], cp))) return q;
    return f;
}
int txt_has(uint32_t cp) { int g; if (cp < 32) return 0; pick(0, cp, &g); return g != 0; }
int txt_adv(int fl, int size, uint32_t cp) {
    int g; const struct face *f = pick(fl, cp, &g);
    return (adv_units(f, g) * size * 64 + f->upem / 2) / f->upem;
}
static uint32_t next(const uint8_t **ps, const uint8_t *e) {
    const uint8_t *s = *ps; uint32_t c = *s++, k = c < 0xC0 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    if (k) c &= 0x3Fu >> k;
    while (k-- && s < e && (*s & 0xC0) == 0x80) c = c << 6 | (*s++ & 63);
    *ps = s;
    return c;
}
int txt_width(int fl, int size, const char *s, uint32_t n) {
    const uint8_t *p = (const uint8_t *)s, *e = p + n; int w = 0;
    while (p < e) w += txt_adv(fl, size, next(&p, e));
    return w;
}
void txt_metrics(int fl, int size, int *asc, int *desc, int *line) {
    const struct face *f = face(fl);
    *asc = (f->asc * size + f->upem / 2) / f->upem; *desc = (f->desc * size + f->upem / 2) / f->upem;
    *line = ((f->asc + f->desc + f->gap) * size + f->upem / 2) / f->upem;
}

/* ================= контур літери ================= */
struct xf { int64_t a, b, c, d, e, f; };                     /* 16.16; e, f - уже в пікселях 16.16 */
static void at(const struct xf *t, int x, int y, int32_t *ox, int32_t *oy) { *ox = (int32_t)(t->a * x + t->c * y + t->e); *oy = (int32_t)(t->b * x + t->d * y + t->f); }

static void outline(const struct face *f, int g, const struct xf *t, struct ras *r, int depth) {
    if (g < 0 || g >= f->ng || depth > 4) return;
    const uint8_t *l = f->d + f->loca;
    uint32_t o0 = f->longloca ? get32(l + g * 4) : get16(l + g * 2) * 2, o1 = f->longloca ? get32(l + g * 4 + 4) : get16(l + g * 2 + 2) * 2;
    const uint8_t *p = f->d + f->glyf + o0;
    if (o1 <= o0 || p + 10 > f->e) return;
    int nc = s16(p);
    p += 10;
    if (nc < 0) {                                            /* складена літера: й = и + дуга */
        for (uint32_t fl = 0x20; fl & 0x20;) {
            fl = get16(p); int cg = (int)get16(p + 2), dx, dy; int64_t m[4] = { RFX, 0, 0, RFX };
            p += 4;
            if (fl & 1) { dx = s16(p); dy = s16(p + 2); p += 4; } else { dx = (int8_t)p[0]; dy = (int8_t)p[1]; p += 2; }
            if (fl & 8) { m[0] = m[3] = s16(p) * 4; p += 2; } else if (fl & 0x40) { m[0] = s16(p) * 4; m[3] = s16(p + 2) * 4; p += 4; }
            else if (fl & 0x80) { for (int i = 0; i < 4; i++) m[i] = s16(p + i * 2) * 4; p += 8; }
            struct xf q = { (t->a * m[0] + t->c * m[1]) / RFX, (t->b * m[0] + t->d * m[1]) / RFX, (t->a * m[2] + t->c * m[3]) / RFX, (t->b * m[2] + t->d * m[3]) / RFX, t->e + t->a * dx + t->c * dy, t->f + t->b * dx + t->d * dy };
            outline(f, cg, &q, r, depth + 1);
        }
        return;
    }
    const uint8_t *ends = p; int np = nc ? (int)get16(ends + nc * 2 - 2) + 1 : 0;
    if (np < 1 || np > 1000) return;
    p += nc * 2; p += 2 + get16(p);
    uint8_t *fl = kmalloc((uint32_t)np * 9 + 4);
    if (!fl) return;
    int32_t *xy = (int32_t *)(void *)(fl + ((np + 3) & ~3));
    for (int i = 0; i < np;) { uint8_t v = *p++; int k = v & 8 ? *p++ + 1 : 1; while (k-- && i < np) fl[i++] = v; }
    for (int c = 0; c < 2; c++) {
        int v = 0, sh = c ? 4 : 2, same = c ? 0x20 : 0x10;
        for (int i = 0; i < np; i++) { if (fl[i] & sh) { int d = *p++; v += fl[i] & same ? d : -d; } else if (!(fl[i] & same)) { v += s16(p); p += 2; } xy[i * 2 + c] = v; }
    }
    for (int c = 0, s = 0; c < nc; c++) {
        int e = (int)get16(ends + c * 2), n = e - s + 1;
        if (n < 2 || e >= np) { s = e + 1; continue; }
#define PT(i) at(t, xy[(s + (i) % n) * 2], xy[(s + (i) % n) * 2 + 1], &px, &py)
        int32_t px, py, qx, qy, mx, my; int first = 0;
        while (first < n && !(fl[s + first] & 1)) first++;
        if (first == n) { PT(0); qx = px; qy = py; PT(n - 1); mx = (px + qx) / 2; my = (py + qy) / 2; first = 0; ras_move(r, mx, my); first = -1; }      /* жодної точки на кривій */
        else { PT(first); ras_move(r, px, py); mx = px; my = py; }
        int ctl = 0; int32_t cx = 0, cy = 0;
        for (int i = 1; i <= n; i++) {
            int k = first + i; if (first < 0) k = i - 1;
            PT(k);
            int on = fl[s + k % n] & 1;
            if (on) { if (ctl) ras_quad(r, cx, cy, px, py); else ras_line(r, px, py); ctl = 0; }
            else { if (ctl) ras_quad(r, cx, cy, (cx + px) / 2, (cy + py) / 2); cx = px; cy = py; ctl = 1; }
        }
        if (ctl) ras_quad(r, cx, cy, mx, my);
        ras_close(r);
        s = e + 1;
#undef PT
    }
    kfree(fl);
}

/* ================= кеш масок ================= */
struct glyph { struct glyph *next; uint32_t key; int16_t w, h, x, y; uint8_t m[]; };
#define GHASH 1024
static struct glyph *cache[GHASH];
static uint32_t cached;
void txt_flush(void) { for (int i = 0; i < GHASH; i++) { for (struct glyph *g = cache[i], *n; g; g = n) { n = g->next; kfree(g); } cache[i] = 0; } cached = 0; }

static struct glyph *get(uint32_t cp, int fl, int size, int sub) {      /* sub - зсув у чвертях пікселя */
    uint32_t key = cp | (uint32_t)size << 16 | (uint32_t)sub << 25 | (uint32_t)fl << 27, h = (key * 2654435761u) >> 22;
    for (struct glyph *g = cache[h]; g; g = g->next) if (g->key == key) return g;
    int g; const struct face *f = pick(fl, cp, &g);
    int asc = (f->asc * size + f->upem - 1) / f->upem + 2, H = asc + (f->desc * size + f->upem - 1) / f->upem + 2, W = adv_units(f, g) * size / f->upem + size / 2 + 6;
    struct ras r;
    if (cached > 6u * 1024 * 1024) txt_flush();
    if (ras_init(&r, W, H)) return 0;
    int64_t k = (int64_t)size * RFX / f->upem;
    struct xf t = { k, 0, fl & TF_ITALIC ? k / 5 : 0, -k, 2 * RFX + sub * (RFX / 4), (int64_t)asc * RFX };
    outline(f, g, &t, &r, 0);
    uint8_t *m = kmalloc((uint32_t)(W * H));
    if (!m) { ras_free(&r); return 0; }
    ras_done(&r, m, 0);
    ras_free(&r);
    if ((fl & TF_BOLD) && (fl & TF_MONO)) for (int y = 0; y < H; y++) for (int x = W - 1; x > 0; x--) { int v = m[y * W + x] + m[y * W + x - 1]; m[y * W + x] = (uint8_t)(v > 255 ? 255 : v); }      /* окремого жирного моноширинного немає */
    int x0 = W, x1 = 0, y0 = H, y1 = 0;                      /* обрізати порожні краї */
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (m[y * W + x]) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; y1 = y; }
    int w = x1 >= x0 ? x1 - x0 + 1 : 0, hh = w ? y1 - y0 + 1 : 0;
    struct glyph *q = kmalloc((uint32_t)sizeof *q + (uint32_t)(w * hh) + 1);
    if (!q) { kfree(m); return 0; }
    q->key = key; q->w = (int16_t)w; q->h = (int16_t)hh; q->x = (int16_t)(x0 - 2); q->y = (int16_t)(y0 - asc);
    for (int y = 0; y < hh; y++) for (int x = 0; x < w; x++) {
        int v = m[(y0 + y) * W + x0 + x];
        if (size < 24) v += v * (255 - v) / 700;             /* дрібний текст трохи насичуємо, інакше тонкі штрихи бліднуть */
        q->m[y * w + x] = (uint8_t)(v > 255 ? 255 : v);
    }
    kfree(m);
    q->next = cache[h]; cache[h] = q; cached += (uint32_t)(w * hh) + 40;
    return q;
}
int txt_draw(int x, int base, const char *s, uint32_t n, int fl, int size, int spacing, int words, txt_put put, void *u) {
    const uint8_t *p = (const uint8_t *)s, *e = p + n; int pen = x * 64;
    if (size > 400) size = 400;
    while (p < e) {
        uint32_t cp = next(&p, e);
        if (cp > 0xFFFF) continue;
        if (cp != ' ' && cp != 0xA0) {
            struct glyph *g = get(cp, fl, size, size < 40 ? (pen & 63) >> 4 : 0);
            if (g && g->w) put(u, (pen >> 6) + g->x, base + g->y, g->w, g->h, g->m);
        }
        pen += txt_adv(fl, size, cp) + spacing + (cp == ' ' ? words : 0);
    }
    return (pen + 63) >> 6;
}
