/* Розкладка сторінки: блоки й рядки, відступи зі злиттям, float, position, inline-block, flex, grid, таблиці.
 * Кожен елемент розкладаємо в його майбутньому місці; там, де місце стає відомим пізніше (вирівнювання, комірки,
 * flex), готові елементи просто зсуваємо - вони йдуть у view суцільною ділянкою. */
#include "layout.h"
#include "text.h"
#include "svg.h"
#include "raster.h"
#include "html.h"
#include "klib.h"
#include "mem.h"

#define INF 1000000
#define MAX_ITEMS 60000u
#define MAXF 48

/* ================= картинки ================= */
void anim_unref(struct anim *a) {
    if (!a) return;
    uint32_t f = irq_save();
    int left = --a->refs;
    irq_restore(f);
    if (left) return;
    for (int i = 0; i < a->n; i++) bm_unref(a->fr[i]);
    kfree(a);
}
static struct anim *anim_ref(struct anim *a) { uint32_t f = irq_save(); a->refs++; irq_restore(f); return a; }
struct bitmap *anim_at(const struct anim *a, uint32_t t) {
    if (a->n < 2 || !a->total) return a->fr[0];
    int left = (int)(t % (uint32_t)a->total), i = 0;
    while (i < a->n - 1 && left >= a->delay[i]) left -= a->delay[i++];
    return a->fr[i];
}
size_t web_memory = 384u << 20;
#define PIX_LIMIT (web_memory / 4)                       /* на всі готові копії разом */
static size_t pixels;
static void drop_copy(struct rimg *r, int i) {
    if (!r->sc[i]) return;
    pixels -= (size_t)r->sw[i] * (size_t)r->sh[i] * 4 * (size_t)r->sc[i]->n;
    anim_unref(r->sc[i]); r->sc[i] = 0;
}
static void keep_copy(struct rimg *r, struct anim *a, int w, int h) {
    int k = 0;
    while (k < 2 && r->sc[k] && r->used[k]) k++;
    drop_copy(r, k);
    r->sc[k] = anim_ref(a); r->sw[k] = w; r->sh[k] = h; r->used[k] = 1;
    pixels += (size_t)w * (size_t)h * 4 * (size_t)a->n;
}
struct anim *rimg_scaled(struct rimg *r, int w, int h) {
    if (r->state != 1 || w < 1 || h < 1 || w > 4096 || h > 8192) return 0;
    for (int i = 0; i < 3; i++) if (r->sc[i] && r->sw[i] == w && r->sh[i] == h) { r->used[i] = 1; return anim_ref(r->sc[i]); }
    if (!r->data || pixels + (size_t)w * (size_t)h * 4 > PIX_LIMIT) return 0;
    struct image *im = kmalloc(sizeof *im);
    struct anim *a = kmalloc(sizeof *a);
    if (!a || !im) { kfree(a); kfree(im); return 0; }
    memset(a, 0, sizeof *a); memset(im, 0, sizeof *im);
    a->refs = 1;
    if (r->svg) { if ((im->fr[0] = svg_draw(r->data, r->dn, w, h))) im->n = 1; }
    else img_decode(r->data, r->dn, w, h, im);
    for (int i = 0; i < im->n; i++) {
        struct bitmap *b = bm_scale(im->fr[i], w, h);
        if (!b) break;
        a->fr[a->n] = b; a->delay[a->n] = im->delay[i]; a->total += im->delay[i]; a->n++;
        bm_unref(im->fr[i]); im->fr[i] = 0;
    }
    int bad = !im->n;
    img_free(im); kfree(im);
    if (!a->n) { kfree(a); if (bad) r->state = 2; return 0; }      /* файл пошкоджений: більше не пробуємо */
    keep_copy(r, a, w, h);
    return a;
}
int rimg_open(struct rimg *r, uint8_t *data, uint32_t n) {
    r->data = data; r->dn = n; r->svg = 0;
    if (!img_size(data, n, &r->w, &r->h) || (r->svg = !svg_size(data, n, &r->w, &r->h))) { r->state = 1; return 0; }
    kfree(data); r->data = 0; r->state = 2;
    return -1;
}
void rimg_trim(struct rimg *r) { for (int i = 0; i < 3; i++) { if (!r->used[i]) drop_copy(r, i); r->used[i] = 0; } }
void rimg_free(struct rimg *r) { for (int i = 0; i < 3; i++) drop_copy(r, i); kfree(r->data); r->data = 0; }

struct view *view_ref(struct view *v) { uint32_t f = irq_save(); v->refs++; irq_restore(f); return v; }
void view_free(struct view *v) {
    if (!v) return;
    uint32_t f = irq_save();
    int left = --v->refs;
    irq_restore(f);
    if (left > 0) return;
    for (uint32_t i = 0; i < v->n; i++) if (v->it[i].kind >= IT_IMG) anim_unref(v->it[i].u.i.a);
    kfree(v->it); kfree(v->text); kfree(v->lpool); kfree(v->links); kfree(v);
}

/* ================= стан ================= */
struct flt { int x0, x1, y0, y1, right; };
struct bfc { int n; struct flt f[MAXF]; };                /* контекст, у якому діють float */
struct flow { int y, mp, mn; };                           /* де ми по вертикалі; відкладені відступи: додатний і від'ємний */
struct atom { uint32_t i0, i1; int h, base; uint8_t va; };      /* неподільна частина рядка; base - від її верху до базової лінії */
struct line { struct bfc *b; struct flow *f; const struct style *st; int x0, w, lx, rx, x, y, open, any, sp, brk; uint32_t i0; uint32_t a0; };      /* brk: відкладений пробіл дозволяє перенос */
struct absq { struct node *n; int x, y; };
struct lay {
    struct doc *d; struct css *c; struct view *v; struct pool *tmp;
    const struct node *focus;
    struct atom *at; uint32_t na, cat;
    struct absq q[256]; int nq;
    int link, z, defh, vw, vh, depth, redo;
    struct node *gen;                                     /* вузли ::before і ::after, вставлені в дерево на час розкладки */
    uint32_t pass;
    char mark[24]; int marked; const struct style *mst;   /* маркер списку чекає на перший рядок */
};

static int grow(void **p, uint32_t *cap, uint32_t need, uint32_t el) {
    if (need <= *cap) return 1;
    uint32_t c = *cap ? *cap : 256;
    while (c < need) c *= 2;
    void *n = kmalloc(c * el);
    if (!n) return 0;
    if (*p) { memcpy(n, *p, (size_t)*cap * el); kfree(*p); }
    *p = n; *cap = c;
    return 1;
}
static void ungen(struct lay *L);
static void decorate(struct lay *L);
static struct ditem *item(struct lay *L, int kind, struct node *n, int x, int y, int w, int h) {
    static struct ditem trash;                            /* пам'яті немає: пишемо в нікуди, сторінка буде неповна */
    struct view *v = L->v;
    struct ditem *q = &trash;
    if (v->n < MAX_ITEMS && grow((void **)&v->it, &v->cap, v->n + 1, sizeof *q)) q = &v->it[v->n++]; else v->oom = 1;
    memset(q, 0, sizeof *q);
    q->kind = (uint8_t)kind; q->node = n; q->x = x; q->y = y; q->w = w; q->h = h; q->link = L->link; q->z = L->z; q->alpha = 255;
    q->cx0 = q->cy0 = -INF; q->cx1 = q->cy1 = INF;
    return q;
}
static void shift(struct lay *L, uint32_t a, uint32_t b, int dx, int dy) {
    if (!dx && !dy) return;
    for (; a < b && a < L->v->n; a++) {
        struct ditem *q = &L->v->it[a];
        q->x += dx; q->y += dy;
        if (q->cx0 > -INF) { q->cx0 += dx; q->cx1 += dx; q->cy0 += dy; q->cy1 += dy; }
        if (q->kr) { q->kx0 += dx; q->kx1 += dx; q->ky0 += dy; q->ky1 += dy; }
    }
}
static void clip(struct lay *L, uint32_t a, int x0, int y0, int x1, int y1, int r) {
    for (; a < L->v->n; a++) {
        struct ditem *q = &L->v->it[a];
        if (r > 0 && !q->kr) { q->kx0 = x0; q->ky0 = y0; q->kx1 = x1; q->ky1 = y1; q->kr = r; }
        if (q->cx0 == -INF) { q->cx0 = x0; q->cy0 = y0; q->cx1 = x1; q->cy1 = y1; continue; }
        if (x0 > q->cx0) q->cx0 = x0;
        if (y0 > q->cy0) q->cy0 = y0;
        if (x1 < q->cx1) q->cx1 = x1;
        if (y1 < q->cy1) q->cy1 = y1;
    }
}
static void fade(struct lay *L, uint32_t a, int opac) { if (opac < 255) for (; a < L->v->n; a++) { struct ditem *q = &L->v->it[a]; q->alpha = (uint8_t)(q->alpha * opac / 255); } }
static void cut_items(struct lay *L, uint32_t n) { struct view *v = L->v; while (v->n > n) { v->n--; if (v->it[v->n].kind >= IT_IMG) anim_unref(v->it[v->n].u.i.a); } }
static void madd(struct flow *f, int m) { if (m > f->mp) f->mp = m; if (m < f->mn) f->mn = m; }
static void commit(struct flow *f) { f->y += f->mp + f->mn; f->mp = f->mn = 0; }

static int fl_of(const struct style *st) { return (st->bold ? TF_BOLD : 0) | st->mono | (st->italic ? TF_ITALIC : 0); }
static int asc_of(const struct style *st) { int a, d, l; txt_metrics(fl_of(st), st->fs, &a, &d, &l); return a; }
static int font_h(const struct style *st) { int a, d, l; txt_metrics(fl_of(st), st->fs, &a, &d, &l); return a + d; }
static int line_h(const struct style *st) { int a, d, l; if (st->lh) return st->lh; txt_metrics(fl_of(st), st->fs, &a, &d, &l); return l; }
static int lead(const struct style *st) { int d = line_h(st) - font_h(st); return d < 0 ? -((1 - d) / 2) : d / 2; }      /* від верху рядка до верху літер */
static int space_w(const struct style *st) { return txt_adv(fl_of(st), st->fs, ' ') + st->ls; }      /* 1/64 px, як і всі ширини тексту */
static int px_up(int w) { return (w + 63) >> 6; }
static int decor(const struct style *st) { return st->bg >> 24 || st->bgimg || st->grad || st->nsh || st->mask; }
static void frame(struct ditem *q, const struct style *st) {      /* фон і рамка елемента */
    if (st->hidden) return;
    q->bg = st->bg; q->main = 1;
    for (int i = 0; i < 4; i++) { q->u.b.c[i] = st->bc[i]; q->u.b.w[i] = (uint8_t)(st->bw[i] > 255 ? 255 : st->bw[i]); q->u.b.s[i] = st->bs[i]; }
}
static int pbw(const struct style *st, int side, int cbw) { int p = len_px(st->p[side], cbw, 0); return (p > 0 ? p : 0) + st->bw[side]; }
static int hpad(const struct style *st, int cbw) { return pbw(st, 1, cbw) + pbw(st, 3, cbw); }

/* ================= float ================= */
static void bounds(const struct bfc *b, int y, int *lx, int *rx) {
    for (int i = 0; i < b->n; i++) if (y >= b->f[i].y0 && y < b->f[i].y1) {
        if (b->f[i].right) { if (b->f[i].x0 < *rx) *rx = b->f[i].x0; } else if (b->f[i].x1 > *lx) *lx = b->f[i].x1;
    }
}
static int next_free(const struct bfc *b, int y) {         /* найближчий низ float нижче y (або y) */
    int r = INF;
    for (int i = 0; i < b->n; i++) if (b->f[i].y1 > y && b->f[i].y0 <= y && b->f[i].y1 < r) r = b->f[i].y1;
    return r == INF ? y : r;
}
static int bottom(const struct bfc *b, int sides, int y) {
    for (int i = 0; i < b->n; i++) if ((sides & (b->f[i].right ? 2 : 1)) && b->f[i].y1 > y) y = b->f[i].y1;
    return y;
}

/* ================= текст ================= */
static uint32_t cp_next(const char **ps) {
    const uint8_t *s = (const uint8_t *)*ps;
    uint32_t c = *s, k = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3, cp = k == 0 ? c : k == 1 ? c & 31 : k == 2 ? c & 15 : c & 7;
    s++;
    while (k-- && (*s & 0xC0) == 0x80) cp = cp << 6 | (*s++ & 63);
    *ps = (const char *)s;
    return cp;
}
static uint32_t upper(uint32_t c) { return c >= 'a' && c <= 'z' ? c - 32 : c >= 0x430 && c <= 0x44F ? c - 32 : c >= 0x450 && c <= 0x45F ? c - 80 : c == 0x491 ? 0x490 : c; }
static uint32_t lower(uint32_t c) { return c >= 'A' && c <= 'Z' ? c + 32 : c >= 0x410 && c <= 0x42F ? c + 32 : c >= 0x400 && c <= 0x40F ? c + 80 : c == 0x490 ? 0x491 : c; }
/* Один символ тексту -> байти, які вміє показати шрифт. Повертає довжину (0 - нічого не малювати), *w - ширину в 1/64 */
static uint32_t glyphs(uint32_t cp, int tt, const struct style *st, char *o, int *w) {
    if (tt == TT_UPPER) cp = upper(cp);
    if (tt == TT_LOWER) cp = lower(cp);
    *w = 0;
    if (cp == 0xA0 || cp == 0x202F || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x3000 || cp == 0x205F) cp = ' ';
    if (cp < 32 || (cp >= 0x7F && cp < 0xA0) || cp == 0xAD) return 0;
    if (!txt_has(cp)) {
        if (cp == 0x2010 || cp == 0x2011) cp = '-';
        else if (cp == 0x2212) cp = 0x2013;
        else if ((cp >= 0x2E80 && cp < 0xA000) || (cp >= 0xAC00 && cp < 0xD7A4) || (cp >= 0x590 && cp < 0x1100)) cp = 0x25A1;      /* письмо, якого у шрифтах немає */
        else return 0;                                    /* емодзі, піктограми, невидимі знаки */
        if (!txt_has(cp)) cp = '?';
    }
    *w = txt_adv(fl_of(st), st->fs, cp) + st->ls;
    return u8_put(o, cp);
}
static uint32_t add_text(struct lay *L, const char *s, uint32_t n) {
    struct view *v = L->v;
    if (v->tn + n > 8u * 1024 * 1024 || !grow((void **)&v->text, &v->tcap, v->tn + n, 1)) { v->oom = 1; return 0; }
    memcpy(v->text + v->tn, s, n);
    v->tn += n;
    return v->tn - n;
}
static struct ditem *text_item(struct lay *L, struct node *n, const struct style *st, int x, int y, const char *s, uint32_t len, int w) {
    uint32_t off = add_text(L, s, len);
    if (L->v->oom && !L->v->text) len = 0;
    struct ditem *q = item(L, IT_TEXT, n, x, y, px_up(w), font_h(st));
    q->u.t.w64 = w; q->u.t.size = (uint16_t)st->fs; q->u.t.asc = (uint16_t)asc_of(st); q->u.t.fl = (uint8_t)fl_of(st); q->u.t.ls = (int16_t)st->ls;
    q->deco = (uint8_t)(st->underline | st->strike << 1); q->color = st->color;
    if (st->hidden) { q->color = 0; q->deco = 0; q->node = 0; q->link = -1; }      /* невидиме, але місце займає */
    q->u.t.off = off; q->u.t.len = L->v->oom && off + len > L->v->tn ? 0 : len;
    return q;
}
/* Рядок як є (поля вводу, маркери): s у UTF-8, не ширше за max px. Повертає ширину в px */
static int plain(struct lay *L, struct node *n, const struct style *st, int x, int y, const char *s, int max) {
    char b[512]; uint32_t w = 0; int tw = 0;
    while (*s && w + 16 < sizeof b) {
        int c; char g[16];
        uint32_t cp = cp_next(&s), k = glyphs(cp < 32 ? ' ' : cp, 0, st, g, &c);
        if (tw + c > max * 64) break;
        memcpy(b + w, g, k); w += k; tw += c;
    }
    if (w) text_item(L, n, st, x, y, b, w, tw);
    return px_up(tw);
}
static int width_of(const struct style *st, const char *s) { int n = 0, c; char g[16]; while (*s) { uint32_t cp = cp_next(&s); glyphs(cp < 32 ? ' ' : cp, 0, st, g, &c); n += c; } return px_up(n); }

/* ================= рядки ================= */
static void open_line(struct lay *L, struct line *l) {
    if (l->open) return;
    commit(l->f);
    l->y = l->f->y;
    for (int i = 0; i < MAXF * 2; i++) {
        l->lx = l->x0; l->rx = l->x0 + l->w;
        bounds(l->b, l->y, &l->lx, &l->rx);
        int nx = next_free(l->b, l->y);
        if (l->rx - l->lx >= 48 || nx == l->y) break;       /* поруч із float замало місця - спускаємось */
        l->y = nx;
    }
    l->x = l->lx; l->open = 1; l->any = 0; l->sp = 0;
    l->i0 = L->v->n; l->a0 = L->na;
}
static void add_atom(struct lay *L, uint32_t i0, uint32_t i1, int h, int base, int va) {
    if (!grow((void **)&L->at, &L->cat, L->na + 1, sizeof *L->at)) { L->v->oom = 1; return; }
    struct atom *a = &L->at[L->na++];
    a->i0 = i0; a->i1 = i1; a->h = h; a->base = base; a->va = (uint8_t)va;
}
/* text-align: justify - розсунути слова; text-overflow: ellipsis - обрізати хвіст */
static void justify(struct lay *L, struct line *l, int free) {
    int n = 0, add = 0, done = 0;
    for (uint32_t i = l->i0; i < L->v->n; i++) { const struct ditem *q = &L->v->it[i]; if (q->kind != IT_TEXT) return; for (uint32_t k = 0; k < q->u.t.len; k++) n += L->v->text[q->u.t.off + k] == ' '; }
    if (!n || free * 64 / n > 64 * 40) return;
    add = free * 64 / n;
    for (uint32_t i = l->i0; i < L->v->n; i++) {
        struct ditem *q = &L->v->it[i]; int m = 0;
        for (uint32_t k = 0; k < q->u.t.len; k++) m += L->v->text[q->u.t.off + k] == ' ';
        q->x += done / 64; q->u.t.ws = (int16_t)add; q->u.t.w64 += m * add; q->w = px_up(q->u.t.w64); done += m * add;
    }
}
static uint32_t add_text(struct lay *L, const char *s, uint32_t n);
static void ellipsis(struct lay *L, struct line *l) {
    for (uint32_t i = l->i0; i < L->v->n; i++) {
        struct ditem *q = &L->v->it[i];
        if (q->kind != IT_TEXT || q->x + q->w <= l->rx) continue;
        if (q->x >= l->rx) { q->u.t.len = 0; q->w = q->u.t.w64 = 0; continue; }
        char b[512]; uint32_t k = 0; const char *s = L->v->text + q->u.t.off, *e = s + q->u.t.len;
        int w = txt_adv(q->u.t.fl, q->u.t.size, 0x2026), room = (l->rx - q->x) * 64;
        while (s < e && k + 8 < sizeof b) { const char *t = s; int c = txt_adv(q->u.t.fl, q->u.t.size, cp_next(&t)) + q->u.t.ls; if (w + c > room) break; memcpy(b + k, s, (size_t)(t - s)); k += (uint32_t)(t - s); w += c; s = t; }
        while (k && b[k - 1] == ' ') k--;
        k += u8_put(b + k, 0x2026);
        uint32_t off = add_text(L, b, k);
        if (L->v->oom) return;
        q->u.t.off = off; q->u.t.len = k; q->u.t.w64 = w; q->w = px_up(w);
    }
}
static void close_line(struct lay *L, struct line *l, int wrapped) {
    if (!l->open) return;
    l->open = 0;
    int h = 0, dx = 0, asc = 0, desc = 0, sup = l->st->fs / 3, sub = l->st->fs / 5;
    if (l->st->ellip && l->st->clip == 1 && l->x > l->rx) ellipsis(L, l);
    if (wrapped && l->st->align == AL_JUSTIFY && l->rx > l->x) justify(L, l, l->rx - l->x);
    for (uint32_t i = l->a0; i < L->na; i++) {              /* спершу те, що стоїть на базовій лінії, потім решта */
        const struct atom *a = &L->at[i];
        int up = a->base + (a->va == VA_SUPER ? sup : a->va == VA_SUB ? -sub : 0), dn = a->h - up;
        if (a->va == VA_TOP || a->va == VA_MIDDLE || a->va == VA_BOTTOM) { if (a->h > h) h = a->h; continue; }
        if (up > asc) asc = up;
        if (dn > desc) desc = dn;
    }
    if (asc + desc > h) h = asc + desc;
    if (l->any || h) {
        int free = l->rx - l->x;
        if (free > 0 && l->w < INF / 2) dx = l->st->align == AL_CENTER ? free / 2 : l->st->align == AL_RIGHT ? free : 0;
        shift(L, l->i0, L->v->n, dx, 0);
        for (uint32_t i = l->a0; i < L->na; i++) {
            const struct atom *a = &L->at[i];
            int dy = a->va == VA_TOP ? 0 : a->va == VA_MIDDLE ? (h - a->h) / 2 : a->va == VA_BOTTOM ? h - a->h : asc - a->base - (a->va == VA_SUPER ? sup : a->va == VA_SUB ? -sub : 0);
            shift(L, a->i0, a->i1, 0, dy);
        }
        if (L->marked) {                                    /* маркер списку - ліворуч від першого рядка */
            struct style ms = *L->mst;
            int z = L->link, w = width_of(&ms, L->mark), up = asc ? asc : lead(&ms) + asc_of(&ms);
            L->marked = 0; ms.underline = ms.strike = 0; L->link = -1;
            plain(L, 0, &ms, l->x0 - w - ms.fs / 2, l->y + up - asc_of(&ms), L->mark, 400);
            L->link = z;
        }
        l->f->y = l->y + h;
    }
    L->na = l->a0;
}
static void new_line(struct lay *L, struct line *l, int h) {       /* <br> або \n: порожній рядок теж має висоту */
    open_line(L, l);
    if (L->na == l->a0) { add_atom(L, 0, 0, h, h, VA_BASE); l->any = 1; }
    close_line(L, l, 0);
}
static void put_word(struct lay *L, struct line *l, struct node *n, const struct style *st, const char *s, uint32_t len, int cells, int w, int wrap) {
    int cw = space_w(st), lh = line_h(st), top = lead(st);       /* w і cw - у 1/64 */
    open_line(L, l);
    int sp = l->sp && l->any ? cw : 0, base = top + asc_of(st);
    int glued = !l->sp && len && (*s == '.' || *s == ',' || *s == ';' || *s == ':' || *s == '!' || *s == '?' || *s == ')');
    int can = l->sp ? l->brk : wrap && !glued && (cells > 2 || l->x + px_up(w) > l->rx + 2 * px_up(cw));      /* без пробілу кома чи крапка лишається при своєму слові */
    struct ditem *q = L->v->n > l->i0 && L->na > l->a0 && L->at[L->na - 1].i1 == L->v->n ? &L->v->it[L->v->n - 1] : 0;
    if (q && !(q->kind == IT_TEXT && q->node == (st->hidden ? 0 : n) && q->x + q->w == l->x && q->u.t.off + q->u.t.len == L->v->tn && !L->v->oom)) q = 0;      /* q - фрагмент, який можна продовжити */
    if (can && l->any && (q ? q->x + px_up(q->u.t.w64 + sp + w) : l->x + px_up(sp) + px_up(w)) > l->rx) { close_line(L, l, 1); open_line(L, l); sp = 0; q = 0; }
    while (wrap && l->x + px_up(w) > l->rx && cells > 1 && (can || !l->any)) {        /* слово, довше за рядок: ріжемо */
        int c = 0, cut = 0; uint32_t k = 0;
        while (k < len) { const char *t = s + k; int a = txt_adv(fl_of(st), st->fs, cp_next(&t)) + st->ls; if (c && px_up(cut + a) > l->rx - l->x) break; cut += a; c++; k = (uint32_t)(t - s); }
        if (k >= len) break;
        uint32_t i = L->v->n;
        text_item(L, n, st, l->x, l->y + top, s, k, cut);
        add_atom(L, i, L->v->n, lh, base, VA_BASE); l->x += px_up(cut); l->any = 1;
        s += k; len -= k; cells -= c; w -= cut;
        close_line(L, l, 1); open_line(L, l);
        sp = 0; q = 0;
    }
    if (q) {
        if (sp) { add_text(L, " ", 1); if (!L->v->oom) { q->u.t.len++; q->u.t.w64 += sp; } }
        add_text(L, s, len);
        if (!L->v->oom) { q->u.t.len += len; q->u.t.w64 += w; }
        q->w = px_up(q->u.t.w64); l->x = q->x + q->w;
    } else {
        uint32_t i = L->v->n;
        l->x += px_up(sp);
        text_item(L, n, st, l->x, l->y + top, s, len, w);
        add_atom(L, i, L->v->n, lh, base, st->valign >= VA_SUB ? st->valign : VA_BASE);
        l->x += px_up(w);
    }
    l->sp = 0; l->any = 1;
}
static int is_space(uint32_t c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f'; }
struct acc;
static int text_max(const char *s, const struct style *st);
/* Перед нерозривним фрагментом завширшки w: якщо не влазить, почати новий рядок (пробіл перед ним уже був) */
static void break_before(struct lay *L, struct line *l, const struct style *st, int w) {
    if (l->open && l->any && l->sp && l->brk && l->x + px_up(space_w(st)) + w > l->rx) { close_line(L, l, 1); open_line(L, l); }
}
static void put_text(struct lay *L, struct line *l, struct node *n, const struct style *st, const char *s) {
    int pre = st->ws == WS_PRE || st->ws == WS_PREWRAP, nl = pre || st->ws == WS_PRELINE, wrap = st->ws != WS_NOWRAP && st->ws != WS_PRE;
    char b[256]; uint32_t k = 0; int cells = 0, w = 0, first = 1, col = 0;
    if (st->ws == WS_NOWRAP && l->open && l->sp && l->brk && l->any) break_before(L, l, st, text_max(s, st));
    for (;;) {
        const char *at = s;
        uint32_t cp = *s ? cp_next(&s) : 0;
        if (!cp || is_space(cp)) {
            if (k) { put_word(L, l, n, st, b, k, cells, w, wrap); k = 0; cells = w = 0; }
            if (!cp) return;
            first = 1;
            if (nl && cp == '\n') { new_line(L, l, line_h(st)); col = 0; continue; }
            if (pre) {
                int c = cp == '\t' ? 8 - col % 8 : cp == ' ';
                if (c) { put_word(L, l, n, st, "        ", (uint32_t)c, c, c * space_w(st), 0); col += c; }
            } else if (l->open && l->any) { l->sp = 1; l->brk = wrap; }
            continue;
        }
        char g[16]; int c;
        uint32_t m = glyphs(cp, st->tt == TT_CAP ? (first ? TT_UPPER : 0) : st->tt, st, g, &c);
        if (!m) continue;
        first = 0; col++;
        if (k + m >= sizeof b - 1) { put_word(L, l, n, st, b, k, cells, w, wrap); k = 0; cells = w = 0; }
        memcpy(b + k, g, m); k += m; cells++; w += c;
        if (wrap && ((cp == '-' && !(*s >= '0' && *s <= '9')) || cp == 0x2014 || cp >= 0x2E80) && *s && k && at != s) { put_word(L, l, n, st, b, k, cells, w, wrap); k = 0; cells = w = 0; }      /* після дефіса можна переносити */
    }
}

/* ================= розміри ================= */
static int blank(const struct node *n) { for (const char *s = n->name; *s; s++) if (!is_space((uint8_t)*s)) return 0; return 1; }
static int skip(const struct node *n) { return n->type == N_ELEM ? !n->st || n->st->display == D_NONE || n->st->display == D_COL : n->type != N_TEXT; }
static int inline_level(const struct style *st) { int d = st->display; return d == D_INLINE || d == D_IBLOCK || d == D_IFLEX || d == D_IGRID || d == D_ITABLE || d == D_CONTENTS; }
static int input_is(const struct node *n, const char *t) { const char *v = n->tag == T_input ? dom_attr(n, "type") : 0; return v && ks_ieqn(v, t, (uint32_t)strlen(t)) && !v[strlen(t)]; }
static int is_check(const struct node *n) { return input_is(n, "checkbox") || input_is(n, "radio"); }
static int is_push(const struct node *n) { return input_is(n, "submit") || input_is(n, "button") || input_is(n, "reset"); }
static int replaced(const struct node *n) { int t = n->tag; return t == T_img || t == T_input || t == T_select || t == T_textarea || t == T_video || t == T_canvas || t == T_progress || t == T_svg; }
static int rigid(const struct node *n) { int t = n->tag; return replaced(n) && t != T_input && t != T_select && t != T_textarea; }      /* картинки flex не розтягує (у нас), а поля вводу - так */
static int num_attr(const struct node *n, const char *a, int dflt) {
    const char *v = dom_attr(n, a); int r = 0;
    if (!v || *v < '0' || *v > '9') return dflt;
    while (*v >= '0' && *v <= '9' && r < 100000) r = r * 10 + *v++ - '0';
    return r;
}
static const char *push_label(const struct node *n) { const char *v = dom_attr(n, "value"); return v ? v : input_is(n, "reset") ? "Очистити" : input_is(n, "button") ? "" : "Надіслати"; }
static const struct node *selected(const struct node *n) {      /* вибраний <option> */
    const struct node *first = 0;
    for (const struct node *q = n->first; q; q = dom_next(q, n)) if (q->tag == T_option) { if (!first) first = q; if (dom_attr(q, "selected")) return q; }
    return first;
}
/* Природний розмір вмісту "заміненого" елемента. 1 = є пропорції, які слід зберегти */
static int natural(const struct node *n, int *w, int *h) {
    const struct style *st = n->st;
    *w = *h = 0;
    switch (n->tag) {
    case T_img: case T_video:
        if (n->img && n->img->state == 1) { *w = n->img->w; *h = n->img->h; if (n->img->svg && (*w > 300 || *h > 300)) { int m = *w > *h ? *w : *h; *w = *w * 300 / m; *h = *h * 300 / m; } return 1; }
        if (n->tag == T_video) { *w = 320; *h = 180; return 0; }
        { const char *a = dom_attr(n, "alt"); int c = a ? width_of(st, a) : 0; if (c) { *w = c > 400 ? 400 : c; *h = line_h(st); } }
        return 0;
    case T_svg: svg_box(n, w, h); return 1;
    case T_canvas: *w = num_attr(n, "width", 300); *h = num_attr(n, "height", 150); return 1;
    case T_progress: *w = 160; *h = 14; return 0;
    case T_textarea: *w = num_attr(n, "cols", 24) * st->fs * 6 / 10; *h = num_attr(n, "rows", 3) * line_h(st); return 0;
    case T_select: *h = line_h(st); for (const struct node *q = n->first; q; q = dom_next(q, n)) if (q->tag == T_option && q->first && q->first->type == N_TEXT) { int c = width_of(st, q->first->name) + 20; if (c > *w) *w = c; } if (*w > 400) *w = 400; if (*w < 40) *w = 40; return 0;
    default:
        *h = line_h(st);
        if (is_check(n)) { *w = *h = 13; return 0; }
        *w = is_push(n) ? width_of(st, push_label(n)) : num_attr(n, "size", 20) * st->fs * 6 / 10;
        return 0;
    }
}
/* Ширина й висота вмісту картинки чи поля з урахуванням CSS; cbw - ширина контейнера */
static void rep_size(const struct lay *L, const struct node *n, const struct style *st, int cbw, int *w, int *h) {
    int nw, nh, ratio = natural(n, &nw, &nh), ph = hpad(st, cbw), pv = pbw(st, 0, cbw) + pbw(st, 2, cbw), bb = st->border_box;
    int hs = st->h.set && (!st->h.pct || L->defh >= 0), sw = st->w.set;
    if (is_check(n)) { *w = *h = 13; return; }
    *w = sw ? len_px(st->w, cbw, 0) - (bb ? ph : 0) : nw;
    *h = hs ? len_px(st->h, L->defh, 0) - (bb ? pv : 0) : nh;
    if (st->ratiow && sw != hs) { ratio = 1; nw = st->ratiow; nh = st->ratioh; }
    if (ratio && nw && nh) { if (sw && !hs) *h = (int)((int64_t)*w * nh / nw); if (hs && !sw) *w = (int)((int64_t)*h * nw / nh); }
    int mx = st->maxw.set ? len_px(st->maxw, cbw, INF) - (bb ? ph : 0) : INF, mn = st->minw.set ? len_px(st->minw, cbw, 0) - (bb ? ph : 0) : 0;
    if (*w > mx || *w < mn) { int ow = *w; *w = *w > mx ? mx : mn; if (ratio && !hs && ow > 0) *h = (int)((int64_t)*h * *w / ow); }
    if (st->maxh.set && !st->maxh.pct) { int m = st->maxh.px - (bb ? pv : 0); if (*h > m) { if (ratio && !sw && *h > 0) *w = (int)((int64_t)*w * m / *h); *h = m; } }
    if (*w < 0) *w = 0;
    if (*h < 0) *h = 0;
    if (*w > 20000) *w = 20000;
    if (*h > 20000) *h = 20000;
}
/* Ширина рамки елемента за CSS; -1 = auto */
static int css_width(const struct style *st, int cbw) {
    if (!st->w.set || (st->w.pct && cbw >= INF / 2)) return -1;
    int w = len_px(st->w, cbw, 0) + (st->border_box ? 0 : hpad(st, cbw));
    return w < 0 ? 0 : w;
}
static int clamp_w(const struct style *st, int w, int cbw) {
    int ph = hpad(st, cbw), add = st->border_box ? 0 : ph;
    if (st->maxw.set && !(st->maxw.pct && cbw >= INF / 2)) { int m = len_px(st->maxw, cbw, INF) + add; if (w > m) w = m; }
    if (st->minw.set) { int m = len_px(st->minw, cbw, 0) + add; if (w < m) w = m; }
    return w < ph ? ph : w;
}

/* Ширини min-content і max-content рамки елемента (без зовнішніх відступів) */
static void intrinsic(struct lay *L, struct node *n, int *mn, int *mx);
struct acc { int cur, mx, mn, sp, run; };                      /* cur і run (відрізок, який не можна розірвати) - у 1/64 px, решта в px */
#define ACC_MAX (INF * 32)
static int rup(int w) { return (w + 63) & ~63; }          /* новий фрагмент тексту починається з цілого пікселя - так само, як у put_word */
static void acc_text(struct acc *a, const char *s, const struct style *st) {
    int cw = space_w(st), w = 0, fresh = 1, pre = st->ws == WS_PRE || st->ws == WS_PREWRAP, nowrap = st->ws == WS_NOWRAP || st->ws == WS_PRE, seg = 0;
    for (;;) {
        uint32_t cp = *s ? cp_next(&s) : 0;
        if (!cp || is_space(cp)) {
            if (w) { a->cur += (a->sp && a->cur && !pre ? (fresh ? rup(cw) : cw) : 0) + w; seg += (seg && !pre ? cw : 0) + w; a->run = ((nowrap && a->run) || (fresh && !a->sp) ? a->run + (a->sp || seg != w ? cw : 0) : 0) + w; if (px_up(a->run) > a->mn) a->mn = px_up(a->run); w = 0; a->sp = 0; fresh = 0; }
            if (a->cur > ACC_MAX) a->cur = ACC_MAX;
            if (!cp) { a->cur = rup(a->cur); a->run = nowrap || !a->sp ? rup(a->run) : 0; return; }
            if (pre || (st->ws == WS_PRELINE && cp == '\n')) { if (cp == '\n') { if (px_up(a->cur) > a->mx) a->mx = px_up(a->cur); a->cur = a->run = 0; seg = 0; } else { a->cur += cw; seg += cw; } }
            else a->sp = 1;
            continue;
        }
        char g[16]; int c;
        glyphs(cp, st->tt, st, g, &c);
        w += c;
        if (cp == '-' && !nowrap && *s && !(*s >= '0' && *s <= '9')) { int r = (fresh && !a->sp ? a->run : 0) + w; if (px_up(r) > a->mn) a->mn = px_up(r); a->run = 0; fresh = 0; a->cur += (a->sp && a->cur ? cw : 0) + w; a->sp = 0; w = 0; }
    }
}
static int text_max(const char *s, const struct style *st) { struct acc a = { 0, 0, 0, 0, 0 }; acc_text(&a, s, st); return px_up(a.cur) > a.mx ? px_up(a.cur) : a.mx; }
static void acc_end(struct acc *a) { if (px_up(a->cur) > a->mx) a->mx = px_up(a->cur); a->cur = a->run = 0; a->sp = 0; }
static void acc_node(struct lay *L, struct node *c, const struct style *pst, struct acc *a) {
    if (c->type == N_TEXT) { acc_text(a, c->name, pst); return; }
    if (skip(c) || c->st->position >= POS_ABS || c->st->caption) return;
    const struct style *st = c->st;
    int mm = len_px(st->m[1], 0, 0) + len_px(st->m[3], 0, 0), mn, mx;
    if (c->tag == T_br) { acc_end(a); return; }
    if (st->display == D_CONTENTS || (st->display == D_INLINE && !replaced(c))) {
        int p = mm + hpad(st, 0);
        a->cur += p * 64;
        for (struct node *q = c->first; q; q = q->next) acc_node(L, q, st, a);
        return;
    }
    intrinsic(L, c, &mn, &mx);
    mn += mm; mx += mm; a->run = 0;
    if (mn > a->mn) a->mn = mn;
    if (inline_level(st) || st->flt) { a->cur += (a->sp && a->cur ? rup(space_w(pst)) : 0) + (mx > INF / 4 ? INF / 4 : mx) * 64; a->sp = 0; if (a->cur > ACC_MAX) a->cur = ACC_MAX; }
    else { acc_end(a); if (mx > a->mx) a->mx = mx; }
}
struct tbl;
static struct tbl *table_build(struct lay *L, struct node *n);
static void table_minmax(const struct tbl *t, int *mn, int *mx);

static void grid_minmax(struct lay *L, struct node *n, const struct style *st, int *mn, int *mx);
static void intrinsic(struct lay *L, struct node *n, int *mn, int *mx) {
    if (n->ipass == L->pass) { *mn = n->imin; *mx = n->imax; return; }
    const struct style *st = n->st;
    int ph = hpad(st, 0), w = css_width(st, INF);
    struct acc a = { 0, 0, 0, 0, 0 };
    if (++L->depth > 400) { L->depth--; *mn = *mx = 0; return; }
    if (replaced(n)) { int rw, rh; rep_size(L, n, st, INF, &rw, &rh); a.mn = a.mx = rw; if (st->w.pct || st->maxw.pct) a.mn = 0; }
    else if (st->display == D_TABLE || st->display == D_ITABLE) table_minmax(table_build(L, n), &a.mn, &a.mx);
    else if ((st->display == D_FLEX || st->display == D_IFLEX) && !st->column) {
        int k = 0;
        for (struct node *c = n->first; c; c = c->next) {
            if (skip(c) || (c->type == N_TEXT && blank(c)) || (c->type == N_ELEM && c->st->position >= POS_ABS)) continue;
            struct acc b = { 0, 0, 0, 0, 0 };
            acc_node(L, c, st, &b); acc_end(&b);
            a.mx += b.mx + (k ? st->gapx : 0);
            if (st->wrap) { if (b.mn > a.mn) a.mn = b.mn; } else a.mn += b.mn + (k ? st->gapx : 0);
            k++;
        }
    } else if ((st->display == D_GRID || st->display == D_IGRID) && st->cols) grid_minmax(L, n, st, &a.mn, &a.mx);
    else { for (struct node *c = n->first; c; c = c->next) acc_node(L, c, st, &a); acc_end(&a); }
    L->depth--;
    if (a.mn > a.mx) a.mx = a.mn;
    a.mn += ph; a.mx += ph;
    if (w >= 0) a.mn = a.mx = w;
    a.mn = clamp_w(st, a.mn, INF); a.mx = clamp_w(st, a.mx, INF);
    *mn = a.mn; *mx = a.mx;
    n->imin = a.mn; n->imax = a.mx; n->ipass = L->pass;
}
static int fit(struct lay *L, struct node *n, int avail, int cbw) {      /* shrink-to-fit */
    int w = css_width(n->st, cbw), mn, mx;
    if (w < 0) { intrinsic(L, n, &mn, &mx); w = mx < avail ? mx : mn > avail ? mn : avail; }
    return clamp_w(n->st, w, cbw);
}

/* ================= вміст заміненого елемента ================= */
static void draw_replaced(struct lay *L, struct node *n, const struct style *st, int x, int y, int w, int h) {
    struct style s = *st;
    const char *v;
    s.underline = s.strike = 0;
    if (n->tag == T_img || n->tag == T_video) {
        int iw = w, ih = h;
        if (n->img && n->img->state == 1 && st->fit && n->img->w > 0 && n->img->h > 0) {      /* object-fit */
            int nw = n->img->w, nh = n->img->h, wide = (int64_t)w * nh > (int64_t)h * nw, fit = st->fit;
            if (fit == FIT_DOWN) fit = nw <= w && nh <= h ? FIT_NONE : FIT_CONTAIN;
            if (fit == FIT_NONE) { iw = nw; ih = nh; }
            else if (wide == (fit == FIT_COVER)) ih = (int)((int64_t)w * nh / nw); else iw = (int)((int64_t)h * nw / nh);
        }
        struct anim *a = n->img ? rimg_scaled(n->img, iw, ih) : 0;
        if (a) {
            struct ditem *q = item(L, IT_IMG, n, x, y, w, h);
            q->u.i.a = a; q->u.i.ox = len_px(st->fitx, w - iw, 0); q->u.i.oy = len_px(st->fity, h - ih, 0);
            if (a->n > 1) L->v->animated = 1;
            if (n->tag == T_img) return;
        }
        if (!w || !h) return;
        v = dom_attr(n, "alt");
        if (n->tag == T_video) { if (!a) item(L, IT_BOX, n, x, y, w, h)->bg = 0xFF20242C; s.color = 0xFFDDDDDD; v = "[відео не підтримується]"; }
        else if (w > 24 && h > 24) { struct ditem *q = item(L, IT_BOX, n, x, y, w, h); for (int i = 0; i < 4; i++) { q->u.b.w[i] = 1; q->u.b.c[i] = 0xFFCCCCCC; } }
        else s.color = 0xFF6B7280;
        if (v) { uint32_t i = L->v->n; if (s.fs > 16) s.fs = 16; plain(L, n, &s, x + (h > 24 ? 6 : 0), y + (h > 24 ? 4 : (h - font_h(&s)) / 2), v, w - (h > 24 ? 6 : 0)); clip(L, i, x, y, x + w, y + h, 0); }
        return;
    }
    if (n->tag == T_canvas) return;
    if (n->tag == T_svg) {
        struct rimg *r = n->img;
        if (!r) { r = pool_alloc(&L->d->pool, sizeof *r); r->svg = 1; r->next = L->d->svgs; L->d->svgs = r; n->img = r; }
        uint32_t sig = svg_sig(L->d, n) * 31 + css_rules(L->c);
        if (sig != r->sig) { for (int k = 0; k < 3; k++) drop_copy(r, k); r->sig = sig; }
        struct anim *a = 0;
        if (w < 1 || h < 1 || w > 2000 || h > 4000) return;
        for (int k = 0; k < 3 && !a; k++) if (r->sc[k] && r->sw[k] == w && r->sh[k] == h) { r->used[k] = 1; a = anim_ref(r->sc[k]); }
        if (!a) {
            struct bitmap *b = svg_node(L->d, L->c, n, w, h);
            if (!b) return;
            if (!(a = kmalloc(sizeof *a))) { bm_unref(b); return; }
            memset(a, 0, sizeof *a); a->refs = a->n = 1; a->fr[0] = b;
            keep_copy(r, a, w, h);
        }
        item(L, IT_IMG, n, x, y, w, h)->u.i.a = a;
        return;
    }
    if (n->tag == T_progress) {
        int val = num_attr(n, "value", 0), mx = num_attr(n, "max", 1);
        struct ditem *q = item(L, IT_BOX, n, x, y, w, h);
        q->bg = 0xFFE5E7EB; for (int i = 0; i < 4; i++) q->r[i] = (uint16_t)(h / 2);
        if (mx > 0) item(L, IT_BOX, n, x, y, (int)((int64_t)w * (val > mx ? mx : val) / mx), h)->bg = 0xFF3A86FF;
        return;
    }
    if (is_check(n)) {
        int on = n->touched ? n->checked : dom_attr(n, "checked") != 0;
        struct ditem *q = item(L, IT_BOX, n, x, y, 13, 13);
        int rd = input_is(n, "radio");
        q->bg = 0xFFFFFFFF;
        for (int i = 0; i < 4; i++) { q->u.b.w[i] = 1; q->u.b.c[i] = on ? 0xFF2D6CDF : 0xFF767676; q->r[i] = rd ? 6 : 2; }
        if (on) { q = item(L, IT_BOX, n, x + 3, y + 3, 7, 7); q->bg = 0xFF2D6CDF; for (int i = 0; i < 4; i++) q->r[i] = rd ? 3 : 1; }
        return;
    }
    uint32_t i = L->v->n;
    int fh = font_h(&s), mid = y + (h - fh) / 2, lh = line_h(&s);
    if (is_push(n)) { v = push_label(n); int tw = width_of(&s, v); plain(L, n, &s, x + (w - tw) / 2, mid, v, 2000); }
    else if (n->tag == T_select) {
        const struct node *o = selected(n);
        while (o && o->first) o = o->first;
        if (o && o->type == N_TEXT) { const char *t = o->name; while (is_space((uint8_t)*t)) t++; plain(L, n, &s, x, mid, t, w - 16); }
        s.fs = 10; plain(L, n, &s, x + w - 10, y + (h - font_h(&s)) / 2, "\xE2\x96\xBC", 20);
    } else {
        int focus = n == L->focus, max = w, cx = x, cy = y;
        v = dom_value(n);
        if (n->tag == T_textarea) {                         /* рядки з переносом по ширині; видно кінець, де курсор */
            char ln[600], g[16]; uint32_t k = 0; int c = 0, cw, row = 0, rows = h / lh, total = 1;      /* c - ширина рядка в 1/64 */
            if (max < 1) max = 1;
            for (int pass = 0; pass < 2; pass++) {
                const char *t = v;
                int top = focus && total > rows ? total - rows : 0;
                row = 0; k = 0; c = 0;
                for (;;) {
                    uint32_t cp = *t ? cp_next(&t) : 0;
                    glyphs(cp, 0, &s, g, &cw);
                    if (!cp || cp == '\n' || (c && c + cw > max * 64) || k + 5 > sizeof ln) {
                        ln[k] = 0;
                        if (pass && row >= top && row - top < rows) { plain(L, n, &s, x, y + (row - top) * lh, ln, max); cx = x + px_up(c); cy = y + (row - top) * lh; }
                        if (!cp) break;
                        row++; k = 0; c = 0;
                        if (cp == '\n') continue;
                    }
                    k += u8_put(ln + k, cp); c += cw;
                }
                total = row + 1;
            }
        } else {
            char b[512]; uint32_t k = 0;
            if (input_is(n, "password")) { for (const char *t = v; *t && k + 4 < sizeof b; cp_next(&t)) k += u8_put(b + k, 0x2022); b[k] = 0; v = b; }
            if (focus) while (*v && width_of(&s, v) > max - 2) cp_next(&v);
            cx = x + plain(L, n, &s, x, mid, v, max); cy = mid;
        }
        const char *ph = dom_attr(n, "placeholder");
        if (!*dom_value(n) && ph) { s.color = 0xFF8A8F99; plain(L, n, &s, x, n->tag == T_textarea ? y : mid, ph, max); }
        if (focus) item(L, IT_BOX, n, cx, cy, 1, fh)->bg = st->color;
    }
    clip(L, i, x - 2, y - 2, x + w + 2, y + h + 2, 0);
}

/* ================= блоки ================= */
static void children(struct lay *L, struct node *n, const struct style *st, int x, int w, struct flow *f, struct bfc *b);
static int body(struct lay *L, struct node *n, int x, int y, int bw, int fh, int cbw);
static int flex_box(struct lay *L, struct node *n, const struct style *st, int x, int y, int w, int dh);
static int grid_box(struct lay *L, struct node *n, const struct style *st, int x, int y, int w, int dh);
static int table_box(struct lay *L, struct node *n, int x, int y, int *bw, int cbw);

static int radius(struct len l, int w, int h) { int m = w < h ? w : h, r = l.px + (int)((int64_t)l.pct * m / 10000); return r < 0 ? 0 : r > m / 2 ? (m + 1) / 2 : r; }
static void marker(struct lay *L, const struct node *n, const struct style *st) {
    static const char rom[] = "m\0cm\0d\0cd\0c\0xc\0l\0xl\0x\0ix\0v\0iv\0i";
    static const uint16_t rv[] = { 1000, 900, 500, 400, 100, 90, 50, 40, 10, 9, 5, 4, 1 };
    L->mark[0] = 0; L->mst = st;
    if (n->tag == T_summary) ks_cpy(L->mark, n->parent && dom_attr(n->parent, "open") ? "-" : "+", sizeof L->mark);
    else if (st->display != D_LIST || st->list == LI_NONE) return;
    else if (st->list == LI_DISC) ks_cpy(L->mark, "\xE2\x80\xA2", sizeof L->mark);
    else {
        int k = n->parent ? num_attr(n->parent, "start", 1) - 1 : 0;
        for (const struct node *q = n->parent ? n->parent->first : 0; q; q = q->next) { if (q->tag == T_li) k = num_attr(q, "value", k + 1); if (q == n) break; }
        int up = st->list == LI_UALPHA || st->list == LI_UROMAN;
        if (st->list == LI_ALPHA || st->list == LI_UALPHA) { char t[8]; int i = 7; t[i] = 0; for (int v = k; v > 0 && i; v = (v - 1) / 26) t[--i] = (char)((up ? 'A' : 'a') + (v - 1) % 26); ks_cpy(L->mark, t + i, sizeof L->mark); }
        else if ((st->list == LI_ROMAN || st->list == LI_UROMAN) && k < 4000) {
            const char *r = rom;
            for (int i = 0; i < 13; i++, r += strlen(r) + 1) for (; k >= rv[i]; k -= rv[i]) ks_cat(L->mark, r, sizeof L->mark);
            if (up) for (char *c = L->mark; *c; c++) *c = (char)(*c - 32);
        } else ks_catu(L->mark, (uint32_t)(k < 0 ? 0 : k), sizeof L->mark);
        ks_cat(L->mark, ".", sizeof L->mark);
    }
    L->marked = 1;
}

static void run_abs(struct lay *L, const struct node *box, int from, int cx, int cy, int cw, int ch) {      /* абсолютні елементи; box, cx.. - їхній контейнер */
    for (int i = from; i < L->nq; i++) {
        struct node *n = L->q[i].n;
        const struct style *st = n->st;
        int oz = L->z, ol = L->link, od = L->defh, mark = L->marked;
        int ml = len_px(st->m[3], cw, 0), mr = len_px(st->m[1], cw, 0), mt = len_px(st->m[0], cw, 0), mb = len_px(st->m[2], cw, 0);
        int l = len_px(st->pos[3], cw, 0), r = len_px(st->pos[1], cw, 0), w = css_width(st, cw), x, y, fh = -1;
        uint32_t i0 = L->v->n;
        L->marked = 0; L->defh = ch; L->link = -1;
        for (const struct node *q = n; q; q = q->parent) if (q->tag == T_a && dom_attr(q, "href")) { L->link = -2; break; }
        if (st->zset) L->z = st->z;
        if (w < 0 && st->pos[3].set && st->pos[1].set && !replaced(n)) w = clamp_w(st, cw - l - r - ml - mr, cw);
        else w = fit(L, n, cw - l - r - ml - mr > 0 ? cw - l - r - ml - mr : cw, cw);
        if (!st->h.set && st->pos[0].set && st->pos[2].set) { fh = ch - len_px(st->pos[0], ch, 0) - len_px(st->pos[2], ch, 0) - mt - mb; if (fh < 0) fh = 0; }
        if (st->pos[3].set && st->pos[1].set && st->w.set && !st->m[1].set && !st->m[3].set) x = cx + l + (cw - l - r - w) / 2;
        else x = st->pos[3].set ? cx + l + ml : st->pos[1].set ? cx + cw - r - mr - w : L->q[i].x + ml;
        y = st->pos[0].set ? cy + len_px(st->pos[0], ch, 0) + mt : L->q[i].y + mt;
        int h = body(L, n, x, y, w, fh, cw);                /* може дописати в чергу своїх нащадків - їх обробив body */
        if (!st->pos[0].set && st->pos[2].set) shift(L, i0, L->v->n, 0, cy + ch - len_px(st->pos[2], ch, 0) - mb - h - y);
        shift(L, i0, L->v->n, len_px(st->tx, w, 0), len_px(st->ty, h, 0));
        fade(L, i0, st->opac);
        for (const struct node *q = n->parent; q && q != box && q->st; q = q->parent) fade(L, i0, q->st->opac);      /* прозорість предків, повз яких елемент "вистрибнув" */
        L->z = oz; L->link = ol; L->defh = od; L->marked = mark;
    }
    L->nq = from;
}
static void queue_abs(struct lay *L, struct node *n, int x, int y) {
    if (L->nq < 256) { L->q[L->nq].n = n; L->q[L->nq].x = x; L->q[L->nq].y = y; L->nq++; }
}

/* Рамка елемента n шириною bw у точці (x, y); fh >= 0 - нав'язана висота. Власний контекст float. Повертає висоту рамки */
static int body(struct lay *L, struct node *n, int x, int y, int bw, int fh, int cbw) {
    const struct style *st = n->st;
    int pt = pbw(st, 0, cbw), pb = pbw(st, 2, cbw), pl = pbw(st, 3, cbw), cw = bw - hpad(st, cbw), h = 0, od = L->defh, q0 = L->nq;
    if (++L->depth > 300) { L->depth--; return 0; }
    if (cw < 0) cw = 0;
    uint32_t bi = L->v->n;
    struct ditem *q = item(L, IT_BOX, n, x, y, bw, 0);
    frame(q, st);
    int hs = st->h.set && (!st->h.pct || od >= 0) ? len_px(st->h, od, 0) + (st->border_box ? 0 : pt + pb) : -1;
    if (fh >= 0) hs = fh;
    int least = st->minh.set && (!st->minh.pct || od >= 0) ? len_px(st->minh, od, 0) + (st->border_box ? 0 : pt + pb) : 0;      /* найменша висота рамки */
    if (st->ratiow && hs < 0 && !replaced(n)) { int64_t r = (int64_t)bw * st->ratioh / st->ratiow; if (r > least && r < 20000) least = (int)r; }
    L->defh = hs >= 0 ? hs - pt - pb : st->ratiow && least ? least - pt - pb : -1;
    if (replaced(n)) {
        int rw, rh;
        L->defh = od;
        rep_size(L, n, st, cbw, &rw, &rh);
        if (fh >= 0) rh = fh - pt - pb;
        if (n->tag != T_img && n->tag != T_video) rw = cw;
        if (!st->hidden) draw_replaced(L, n, st, x + pl, y + pt, rw < cw ? rw : cw, rh);
        h = rh; hs = -1;
    } else if (st->display == D_FLEX || st->display == D_IFLEX) h = flex_box(L, n, st, x + pl, y + pt, cw, hs < 0 && least > pt + pb ? least - pt - pb : L->defh);
    else if (st->display == D_GRID || st->display == D_IGRID) h = grid_box(L, n, st, x + pl, y + pt, cw, hs < 0 && least > pt + pb ? least - pt - pb : L->defh);
    else {
        struct flow f = { y + pt, 0, 0 };
        struct bfc *b = pool_alloc(L->tmp, sizeof *b);
        children(L, n, st, x + pl, cw, &f, b);
        commit(&f);
        h = bottom(b, 3, f.y) - y - pt;
        pool_free(L->tmp, b, sizeof *b);
    }
    int full = h + pt + pb, content = full;
    if (hs >= 0) full = hs;
    if (st->clip == 2 && content > full) full = content;      /* прокрутки всередині сторінки немає: показуємо все */
    if (st->clamp && st->clip == 1 && full > st->clamp * line_h(st) + pt + pb) full = st->clamp * line_h(st) + pt + pb;
    if (full < least) full = least;
    if (st->maxh.set && !st->maxh.pct && st->clip != 2) { int m = st->maxh.px + (st->border_box ? 0 : pt + pb); if (full > m) full = m; }
    if (full < 0) full = 0;
    if (n->tag == T_button && full > content && st->display != D_FLEX && st->display != D_IFLEX) shift(L, bi + 1, L->v->n, 0, (full - content) / 2);      /* напис - посередині кнопки */
    if (bi < L->v->n) L->v->it[bi].h = full;
    if (st->position != POS_STATIC || st->tx.set) run_abs(L, n, q0, x + st->bw[3], y + st->bw[0], bw - st->bw[1] - st->bw[3], full - st->bw[0] - st->bw[2]);
    if (st->clip == 1 && !replaced(n)) clip(L, bi + 1, x + st->bw[3], y + st->bw[0], x + bw - st->bw[1], y + full - st->bw[2], radius(st->rad[0], bw, full) - st->bw[0]);
    else if (st->clipx && !replaced(n)) clip(L, bi + 1, x + st->bw[3], 1 - INF, x + bw - st->bw[1], INF - 1, 0);
    L->defh = od;
    L->depth--;
    return full;
}
static void relative(struct lay *L, const struct style *st, uint32_t i0, int w, int h, int cbw) {
    int dx = 0, dy = 0;
    fade(L, i0, st->opac);
    if (st->position == POS_REL) {
        dx = st->pos[3].set ? len_px(st->pos[3], cbw, 0) : st->pos[1].set ? -len_px(st->pos[1], cbw, 0) : 0;
        dy = st->pos[0].set && !st->pos[0].pct ? st->pos[0].px : st->pos[2].set && !st->pos[2].pct ? -st->pos[2].px : 0;
    }
    shift(L, i0, L->v->n, dx + len_px(st->tx, w, 0), dy + len_px(st->ty, h, 0));
}
/* Будь-який блок у власному контексті (таблиця сама вибирає ширину). *bw - ширина рамки */
static int solo(struct lay *L, struct node *n, int x, int y, int *bw, int fh, int cbw) {
    uint32_t i0 = L->v->n; int oz = L->z, h;
    if (n->st->zset && n->st->position) L->z = n->st->z;
    h = n->st->display == D_TABLE || n->st->display == D_ITABLE ? table_box(L, n, x, y, bw, cbw) : body(L, n, x, y, *bw, fh, cbw);
    relative(L, n->st, i0, *bw, h, cbw);
    L->z = oz;
    return h;
}

static void do_float(struct lay *L, struct node *n, struct line *l) {
    const struct style *st = n->st;
    struct flow *f = l->f; struct bfc *b = l->b;
    int ml = len_px(st->m[3], l->w, 0), mr = len_px(st->m[1], l->w, 0), mt = len_px(st->m[0], l->w, 0), mb = len_px(st->m[2], l->w, 0);
    int w = fit(L, n, l->w - ml - mr, l->w), tw = w + ml + mr, y, lx, rx, mark = L->marked;
    y = l->open && l->any ? l->y + line_h(l->st) : l->open ? l->y : f->y + f->mp + f->mn;
    if (st->clear) y = bottom(b, st->clear, y);
    for (int i = 0; i < b->n; i++) if (b->f[i].y0 > y) y = b->f[i].y0;      /* не вище за попередній float */
    for (int i = 0; i < MAXF * 2; i++) {
        int nx = next_free(b, y);
        lx = l->x0; rx = l->x0 + l->w;
        bounds(b, y, &lx, &rx);
        if (rx - lx >= tw || nx == y) break;
        y = nx;
    }
    lx = l->x0; rx = l->x0 + l->w;
    bounds(b, y, &lx, &rx);
    L->marked = 0;
    int x = st->flt == 2 ? rx - tw : lx, h = solo(L, n, x + ml, y + mt, &w, -1, l->w) + mt + mb;
    L->marked = mark;
    if (b->n < MAXF && h > 0) { struct flt *q = &b->f[b->n++]; q->x0 = x; q->x1 = x + w + ml + mr; q->y0 = y; q->y1 = y + h; q->right = st->flt == 2; }
    if (l->open && !l->any) { l->open = 0; L->na = l->a0; }   /* порожній рядок відкриється знову - вже з новими межами */
}

static void do_block(struct lay *L, struct node *n, int x0, int w, struct flow *f, struct bfc *b) {
    const struct style *st = n->st;
    int ml = len_px(st->m[3], w, 0), mr = len_px(st->m[1], w, 0), mt = len_px(st->m[0], w, 0), mb = len_px(st->m[2], w, 0), bw = css_width(st, w), q0 = L->nq, oz = L->z;
    int table = st->display == D_TABLE || st->display == D_ITABLE, rep = replaced(n), h;
    int own = st->clip || table || rep || st->display == D_FLEX || st->display == D_GRID || st->display == D_CELL;
    if (st->clear) { int y = f->y + f->mp + f->mn, z = bottom(b, st->clear, y); if (z > y) { f->y = z; f->mp = f->mn = 0; mt = 0; } }
    madd(f, mt);
    if (st->zset && st->position) L->z = st->z;
    int ax = x0, aw = w;
    if (own && b->n) {                                      /* власний контекст не заходить під float, а стає поруч або нижче */
        int y = f->y + f->mp + f->mn, mn, mx;
        intrinsic(L, n, &mn, &mx);
        if (bw > mn) mn = bw;
        for (int i = 0; i < MAXF * 2; i++) {
            int lx = x0, rx = x0 + w, nx = next_free(b, y);
            bounds(b, y, &lx, &rx);
            ax = lx; aw = rx - lx;
            if (aw >= mn + ml + mr || nx == y) break;
            y = nx;
        }
        if (y > f->y + f->mp + f->mn) { f->y = y; f->mp = f->mn = 0; }
    }
    if (rep) { int rw, rh; rep_size(L, n, st, w, &rw, &rh); bw = rw + hpad(st, w); }
    else if (table) bw = fit(L, n, aw - ml - mr, w);
    else bw = st->snug ? fit(L, n, aw - ml - mr, w) : clamp_w(st, bw < 0 ? aw - ml - mr : bw, w);
    int free = aw - bw;
    if (free > 0) {
        if (!st->m[3].set && !st->m[1].set) ml = free / 2;
        else if (!st->m[3].set) ml = free - mr;
        else if (n->parent && n->parent->tag == T_center && (table || st->w.set)) ml = free / 2;
        if (ml < 0) ml = 0;
    }
    uint32_t i0 = L->v->n;
    int pt = pbw(st, 0, w), pb = pbw(st, 2, w), x = ax + ml;
    marker(L, n, st);
    if (own || pt || decor(st) || st->h.set || st->minh.set || st->maxh.set || st->ratiow) {
        commit(f);
        if (own) h = table ? table_box(L, n, x, f->y, &bw, w) : body(L, n, x, f->y, bw, -1, w);
        else {                                              /* звичайний блок: float батька діють і всередині */
            int y = f->y, od = L->defh, hs = st->h.set && (!st->h.pct || od >= 0) ? len_px(st->h, od, 0) + (st->border_box ? 0 : pt + pb) : -1;
            struct flow g = { y + pt, 0, 0 };
            if (st->ratiow && hs < 0) h = body(L, n, x, y, bw, -1, w);
            else {
                struct ditem *q = item(L, IT_BOX, n, x, y, bw, 0);
                uint32_t bi = L->v->n - 1;
                frame(q, st);
                L->defh = hs >= 0 ? hs - pt - pb : -1;
                children(L, n, st, x + pbw(st, 3, w), bw - hpad(st, w), &g, b);
                if (pb || hs >= 0) commit(&g);
                h = g.y - y + pb;
                if (!pb && hs < 0) { madd(f, g.mp); madd(f, g.mn); }
                if (hs >= 0) h = hs;
                if (st->minh.set && (!st->minh.pct || od >= 0)) { int m = len_px(st->minh, od, 0) + (st->border_box ? 0 : pt + pb); if (h < m) h = m; }
                if (st->maxh.set && !st->maxh.pct) { int m = st->maxh.px + (st->border_box ? 0 : pt + pb); if (h > m) h = m; }
                if (bi < L->v->n) L->v->it[bi].h = h;
                L->defh = od;
                if (st->position != POS_STATIC || st->tx.set) run_abs(L, n, q0, x + st->bw[3], y + st->bw[0], bw - st->bw[1] - st->bw[3], h - st->bw[0] - st->bw[2]);
            }
        }
        f->y += h;
    } else {                                                /* прозорий блок: відступи дітей зливаються з його власними */
        int y = f->y + f->mp + f->mn, od = L->defh;
        uint32_t bi = L->v->n;
        item(L, IT_BOX, n, x, y, bw, 0);
        L->defh = -1;
        children(L, n, st, x + pbw(st, 3, w), bw - hpad(st, w), f, b);
        L->defh = od;
        if (pb) { commit(f); f->y += pb; }
        h = f->y - y;
        if (h < 0) h = 0;
        if (bi < L->v->n) {
            struct ditem *q = &L->v->it[bi];
            q->h = h;
            frame(q, st);
        }
        if (st->position != POS_STATIC || st->tx.set) run_abs(L, n, q0, x, y, bw, h);
    }
    if (L->mst == st) L->marked = 0;
    relative(L, st, i0, bw, h, w);
    L->z = oz;
    madd(f, mb);
}

static int link_of(struct lay *L, const char *href) {
    struct view *v = L->v;
    uint32_t n = (uint32_t)strlen(href) + 1;
    if (!grow((void **)&v->links, &v->clinks, v->nl + 1, 4) || !grow((void **)&v->lpool, &v->lcap, v->ln + n, 1)) { v->oom = 1; return -1; }
    memcpy(v->lpool + v->ln, href, n);
    v->links[v->nl] = v->ln; v->ln += n;
    return (int)v->nl++;
}
static void inl(struct lay *L, struct node *n, const struct style *pst, struct line *l) {
    if (n->parent && n->parent->tag == T_details && n->tag != T_summary && !dom_attr(n->parent, "open")) return;
    if (n->type == N_TEXT) { put_text(L, l, n->parent, pst, n->name); return; }
    if (skip(n)) return;
    const struct style *st = n->st;
    if (++L->depth > 300) { L->depth--; return; }
    int ol = L->link;
    if (n->tag == T_a) { const char *h = dom_attr(n, "href"); if (h) L->link = link_of(L, h); }
    if (n->tag == T_br) { new_line(L, l, line_h(pst)); if (st->clear) { int y = bottom(l->b, 3, l->f->y); if (y > l->f->y) l->f->y = y; } }
    else if (st->position >= POS_ABS) queue_abs(L, n, l->open ? l->x : l->x0, l->open ? l->y : l->f->y + l->f->mp + l->f->mn);
    else if (st->flt) do_float(L, n, l);
    else if (st->display == D_CONTENTS) for (struct node *c = n->first; c; c = c->next) inl(L, c, st, l);
    else if (st->display == D_INLINE && !replaced(n)) {
        int pl = pbw(st, 3, l->w) + len_px(st->m[3], l->w, 0), pr = pbw(st, 1, l->w) + len_px(st->m[1], l->w, 0), box = (decor(st) || st->bw[0] || st->bw[2] || st->bw[3]) && !st->hidden && n->first, gap = px_up(space_w(pst));
        uint32_t bi = 0; int by = 0;
        if ((pl || box) && l->open && l->any && l->sp && l->brk) { struct acc a = { 0, 0, 0, 0, 0 }; acc_node(L, n, pst, &a); acc_end(&a); break_before(L, l, pst, st->ws == WS_NOWRAP || a.mn < pl + pr ? a.mx : a.mn); }      /* рамка переноситься разом із першим словом */
        if (pl) { open_line(L, l); if (l->sp && l->any) { l->x += gap; l->sp = 0; } l->x += pl; }
        if (box) {                                          /* фон під текстом: місце займаємо зараз, розміри дізнаємось потім */
            open_line(L, l);
            if (l->sp && l->any) { l->x += gap; l->sp = 0; }
            int pt = pbw(st, 0, l->w), pb = pbw(st, 2, l->w);
            bi = L->v->n; by = l->y;
            frame(item(L, IT_BOX, n, l->x - pbw(st, 3, l->w), l->y + lead(st) - pt, 0, font_h(st) + pt + pb), st);
            add_atom(L, bi, bi + 1, line_h(st), lead(st) + asc_of(st), VA_BASE);
        }
        uint32_t i0 = L->v->n;
        for (struct node *c = n->first; c; c = c->next) inl(L, c, st, l);
        if (box && bi < L->v->n) {
            struct ditem *q = &L->v->it[bi];
            if (l->open && l->y == by) q->w = l->x + pbw(st, 1, l->w) - q->x;
            else { q->bg = 0; q->main = 0; memset(&q->u, 0, sizeof q->u); for (uint32_t i = i0; i < L->v->n; i++) if (L->v->it[i].kind == IT_TEXT && !L->v->it[i].bg) L->v->it[i].bg = st->bg; }      /* розірвано на рядки */
        }
        if (pr) { open_line(L, l); l->x += pr; }
        fade(L, i0, st->opac);
    } else if (inline_level(st)) {                          /* неподільний блок у рядку */
        int ml = len_px(st->m[3], l->w, 0), mr = len_px(st->m[1], l->w, 0), mt = len_px(st->m[0], l->w, 0), mb = len_px(st->m[2], l->w, 0), w, mark = L->marked;
        if (replaced(n)) { int rh; rep_size(L, n, st, l->w, &w, &rh); w += hpad(st, l->w); if (!w && !rh) goto out; }
        else w = fit(L, n, l->w - ml - mr, l->w);
        open_line(L, l);
        int sp = l->sp && l->any ? px_up(space_w(pst)) : 0, tw = w + ml + mr;
        if (pst->ws != WS_NOWRAP && l->any && l->x + sp + tw > l->rx) { close_line(L, l, 1); open_line(L, l); sp = 0; }
        uint32_t i0 = L->v->n, a0 = L->na;
        L->marked = 0;
        int h = solo(L, n, l->x + sp + ml, l->y + mt, &w, -1, l->w);
        L->marked = mark; L->na = a0;
        int base = h + mt + mb;                              /* картинка стоїть на базовій лінії; блок із текстом - базовою лінією останнього рядка */
        if (n->tag != T_img && n->tag != T_svg && !is_check(n)) for (uint32_t i = i0; i < L->v->n; i++) if (L->v->it[i].kind == IT_TEXT) { int y = L->v->it[i].y + L->v->it[i].u.t.asc - l->y; if (y > 0 && y < h + mt + mb) base = y; }
        add_atom(L, i0, L->v->n, h + mt + mb, base, st->valign);
        l->x += sp + w + ml + mr; l->any = 1; l->sp = 0;
    } else {
        close_line(L, l, 0);
        do_block(L, n, l->x0, l->w, l->f, l->b);
    }
out:
    L->link = ol; L->depth--;
}
static void children(struct lay *L, struct node *n, const struct style *st, int x, int w, struct flow *f, struct bfc *b) {
    struct line l;
    memset(&l, 0, sizeof l);
    l.b = b; l.f = f; l.st = st; l.x0 = x; l.w = w < 1 ? 1 : w;
    for (struct node *c = n->first; c; c = c->next) inl(L, c, st, &l);
    close_line(L, &l, 0);
}
static int anon(struct lay *L, struct node *t, const struct style *st, int x, int y, int w) {      /* текст прямо у flex/grid */
    struct line l; struct flow f = { y, 0, 0 };
    struct bfc *b = pool_alloc(L->tmp, sizeof *b);
    memset(&l, 0, sizeof l);
    l.b = b; l.f = &f; l.st = st; l.x0 = x; l.w = w < 1 ? 1 : w;
    inl(L, t, st, &l);
    close_line(L, &l, 0);
    pool_free(L->tmp, b, sizeof *b);
    return f.y - y;
}

/* ================= flex і grid ================= */
struct fi { struct node *n; int ml, mr, mt, mb, base, min, w, h, grow, shrink, x, y; uint32_t i0, i1; };

static struct fi *gather(struct lay *L, struct node *n, const struct style *st, int w, int *cnt) {
    int k = 0;
    for (struct node *c = n->first; c; c = c->next) k++;
    struct fi *a = pool_alloc(L->tmp, sizeof *a * (size_t)(k + 1));
    *cnt = 0;
    for (struct node *c = n->first; c; c = c->next) {
        if (skip(c) || (c->type == N_TEXT && blank(c))) continue;
        struct fi *q = &a[*cnt];
        memset(q, 0, sizeof *q);
        q->n = c;
        if (c->type == N_TEXT) { struct acc b = { 0, 0, 0, 0, 0 }; acc_text(&b, c->name, st); acc_end(&b); q->base = b.mx; q->min = b.mn; q->shrink = 100; }
        else {
            const struct style *s = c->st;
            if (s->position >= POS_ABS) continue;
            int mx;
            q->mt = len_px(s->m[0], w, 0); q->mr = len_px(s->m[1], w, 0); q->mb = len_px(s->m[2], w, 0); q->ml = len_px(s->m[3], w, 0);
            intrinsic(L, c, &q->min, &mx);
            q->base = css_width(s, w);
            if (!st->column && s->basis.set) q->base = len_px(s->basis, w, 0) + (s->border_box ? 0 : hpad(s, w));
            if (q->base < 0) { q->base = mx; if (replaced(c)) { int rw, rh; rep_size(L, c, s, w, &rw, &rh); q->base = rw + hpad(s, w); } }
            if (s->minw.set || s->clip) q->min = s->minw.set ? len_px(s->minw, w, 0) : hpad(s, w);
            else if (css_width(s, w) >= 0 && css_width(s, w) < q->min) q->min = css_width(s, w);
            q->base = clamp_w(s, q->base, w);
            q->grow = s->grow; q->shrink = s->shrink;
        }
        int o = c->type == N_ELEM ? c->st->order : 0, i = (*cnt)++;      /* order: стабільне сортування вставкою */
        for (struct fi t = *q; i > 0 && (a[i - 1].n->type == N_ELEM ? a[i - 1].n->st->order : 0) > o; i--) { a[i] = a[i - 1]; a[i - 1] = t; }
    }
    return a;
}
static int lay_item(struct lay *L, struct fi *q, const struct style *st, int x, int y, int fh, int cbw) {
    int ol = L->link;
    q->i0 = L->v->n;
    if (q->n->type == N_TEXT) q->h = anon(L, q->n, st, x, y, q->w);
    else {
        if (q->n->tag == T_a) { const char *h = dom_attr(q->n, "href"); if (h) L->link = link_of(L, h); }
        q->h = solo(L, q->n, x, y, &q->w, fh, cbw);
        L->link = ol;
    }
    q->i1 = L->v->n;
    return q->h;
}
static int align_of(const struct fi *q, const struct style *st) { int a = q->n->type == N_ELEM && q->n->st->aself ? q->n->st->aself : st->aitems; return a ? a : A_STRETCH; }
static void stretch(struct lay *L, const struct fi *q, int h) {      /* розтягнути рамку без повторної розкладки */
    if (q->n->type != N_ELEM || q->n->st->h.set || rigid(q->n) || q->i0 >= q->i1 || L->v->it[q->i0].h >= h) return;
    int e = L->v->it[q->i0].y + L->v->it[q->i0].h - q->n->st->bw[2], d = h - L->v->it[q->i0].h;
    L->v->it[q->i0].h = h;
    if (q->n->st->clip == 1) for (uint32_t i = q->i0 + 1; i < q->i1; i++) { struct ditem *t = &L->v->it[i]; if (t->cy1 == e) t->cy1 += d; if (t->kr && t->ky1 == e) t->ky1 += d; }      /* обрізання - за новою висотою */
}
/* Чи залежить вміст від висоти рамки (тоді після розтягування його треба розкласти ще раз) */
static int elastic(const struct node *n) {
    int d = n->st->display;
    if (n->tag == T_input || n->tag == T_select || n->tag == T_button) return 1;
    if (rigid(n)) return 0;
    if (d == D_FLEX || d == D_IFLEX || d == D_GRID || d == D_IGRID) return 1;
    for (const struct node *c = n->first; c; c = c->next) {
        if (c->type != N_ELEM || skip(c)) continue;
        if (c->st->h.pct || (c->st->position == POS_ABS && c->st->pos[2].set)) return 1;
        for (const struct node *k = c->first; k; k = k->next) if (k->type == N_ELEM && !skip(k) && (k->st->h.pct || (k->st->position == POS_ABS && k->st->pos[2].set))) return 1;
    }
    return 0;
}
static void queue_children(struct lay *L, struct node *n, int x, int y) {
    for (struct node *c = n->first; c; c = c->next) if (c->type == N_ELEM && !skip(c) && c->st->position >= POS_ABS) queue_abs(L, c, x, y);
}
static void spread(int just, int free, int n, int *start, int *gap) {
    *start = *gap = 0;
    if (free <= 0) { if (just == J_CENTER) *start = free / 2; if (just == J_END) *start = free; if (*start < 0) *start = 0; return; }
    if (just == J_CENTER) *start = free / 2;
    else if (just == J_END) *start = free;
    else if (just == J_BETWEEN) *gap = n > 1 ? free / (n - 1) : 0;
    else if (just == J_AROUND) { *gap = free / n; *start = *gap / 2; }
    else if (just == J_EVENLY) *start = *gap = free / (n + 1);
}
static int flex_box(struct lay *L, struct node *n, const struct style *st, int x, int y, int w, int dh) {
    int cnt, cy = y;
    struct fi *a = gather(L, n, st, w, &cnt);
    queue_children(L, n, x, y);
    if (st->reverse) for (int i = 0; i < cnt / 2; i++) { struct fi t = a[i]; a[i] = a[cnt - 1 - i]; a[cnt - 1 - i] = t; }
    if (st->column) {
        for (int i = 0; i < cnt; i++) {
            struct fi *q = &a[i];
            int al = align_of(q, st), aw = w - q->ml - q->mr, set = q->n->type == N_ELEM && (css_width(q->n->st, w) >= 0 || replaced(q->n));
            int am = q->n->type == N_ELEM && !q->n->st->m[1].set && !q->n->st->m[3].set;
            q->w = set ? q->base : al == A_STRETCH && !am ? (q->n->type == N_ELEM ? clamp_w(q->n->st, aw, w) : aw) : q->base < aw ? q->base : aw;
            int dx = am || al == A_CENTER ? (aw - q->w) / 2 : al == A_END ? aw - q->w : 0;
            if (i) cy += st->gapy;
            cy += q->mt;
            cy += lay_item(L, q, st, x + q->ml + (dx > 0 ? dx : 0), cy, -1, w) + q->mb;
        }
        int free = dh - (cy - y), start, gap, grow = 0, add = 0;
        if (free > 0) {                                     /* висота задана: розподілити решту */
            for (int i = 0; i < cnt; i++) grow += a[i].grow;
            spread(st->justify, free, cnt ? cnt : 1, &start, &gap);
            for (int i = 0; i < cnt; i++) {
                int g = grow ? (int)((int64_t)free * a[i].grow / (grow < 100 ? 100 : grow)) : 0;
                shift(L, a[i].i0, a[i].i1, 0, grow ? add : start + i * gap);
                if (g) stretch(L, &a[i], a[i].h + g);
                add += g;
            }
        }
        return cy - y;
    }
    for (int s = 0; s < cnt;) {                              /* рядок flex: елементи s..e-1 */
        int e = s, sum = 0, grow = 0; int64_t shr = 0;
        while (e < cnt) {
            int o = a[e].base + a[e].ml + a[e].mr + (e > s ? st->gapx : 0);
            if (st->wrap && e > s && sum + o > w) break;
            sum += o; grow += a[e].grow; shr += (int64_t)a[e].shrink * a[e].base;
            a[e].w = a[e].base; e++;
        }
        int free = w - sum;
        if (free > 0 && grow) {
            int left = free;
            for (int i = s; i < e; i++) { int g = (int)((int64_t)free * a[i].grow / (grow < 100 ? 100 : grow)), nw = a[i].w + g; if (a[i].n->type == N_ELEM) nw = clamp_w(a[i].n->st, nw, w); left -= nw - a[i].w; a[i].w = nw; }
            free = left > 0 ? left : 0;
        } else if (free < 0 && shr) {
            for (int r = 0; r < 4 && free < 0 && shr > 0; r++) {      /* хто вперся у мінімум - більше не стискається */
                int64_t next = 0; int got = 0;
                for (int i = s; i < e; i++) {
                    if (!a[i].shrink || a[i].w <= a[i].min) continue;
                    int nw = a[i].w + (int)((int64_t)free * a[i].shrink * a[i].base / shr);
                    if (nw < a[i].min) nw = a[i].min;
                    got += nw - a[i].w; a[i].w = nw;
                    if (nw > a[i].min) next += (int64_t)a[i].shrink * a[i].base;
                }
                free -= got; shr = next;
                if (!got) break;
            }
        }
        int autos = 0, start, gap, cx = x, lh = 0, tall = 0; uint32_t mark = L->v->n; int marknq = L->nq;
        for (int i = s; i < e; i++) if (a[i].n->type == N_ELEM) autos += !a[i].n->st->m[1].set + !a[i].n->st->m[3].set;
        spread(autos ? J_START : st->justify, free, e - s, &start, &gap);
again:
        cx = x + start;
        for (int i = s; i < e; i++) {
            struct fi *q = &a[i];
            const struct style *is = q->n->type == N_ELEM ? q->n->st : 0;
            if (i > s) cx += st->gapx + gap;
            if (is && autos && free > 0 && !is->m[3].set) cx += free / autos;
            cx += q->ml;
            int fh = is && (tall || (dh > 0 && !st->wrap)) && align_of(q, st) == A_STRETCH && !is->h.set && !rigid(q->n) && is->display != D_TABLE ? (tall ? tall : dh) - q->mt - q->mb : -1;
            if (fh < 0) fh = -1;
            lay_item(L, q, st, cx, cy + q->mt, fh, w);
            cx += q->w + q->mr;
            if (is && autos && free > 0 && !is->m[1].set) cx += free / autos;
            if (q->h + q->mt + q->mb > lh) lh = q->h + q->mt + q->mb;
        }
        if (dh > lh && !st->wrap) lh = dh;
        if (!tall && L->redo < 2) {                          /* вкладені flex-колонки мають знати справжню висоту: розкласти рядок ще раз */
            for (int i = s; i < e; i++) { const struct fi *q = &a[i]; if (q->n->type == N_ELEM && !q->n->st->h.set && elastic(q->n) && align_of(q, st) == A_STRETCH && q->h + q->mt + q->mb + 1 < lh) tall = lh; }
            if (tall) { cut_items(L, mark); L->nq = marknq; L->redo++; lh = 0; goto again; }
        }
        if (tall) L->redo--;
        for (int i = s; i < e; i++) {
            struct fi *q = &a[i];
            int al = align_of(q, st), sp = lh - q->h - q->mt - q->mb;
            if (al == A_STRETCH) stretch(L, q, lh - q->mt - q->mb);
            else if (sp > 0) shift(L, q->i0, q->i1, 0, al == A_CENTER ? sp / 2 : al == A_END ? sp : 0);
        }
        cy += lh; s = e;
        if (s < cnt) cy += st->gapy;
    }
    return cy - y;
}

#define MAXCOL 64
/* grid-template-columns -> ширини. "1fr 2fr", "200px 1fr", "repeat(3, 1fr)", "repeat(auto-fill, minmax(200px, 1fr))" */
struct track { int px, fr, pct, autow, minc; };              /* minc: колонка min-content - ширша не буває */
static int track_num(const char **ps, struct track *t) {    /* одна колонка; px для em/rem - наближено 16 */
    const char *s = *ps; int v = 0, f = 0, d = 0, div = 1;
    memset(t, 0, sizeof *t);
    if (ks_ieqn(s, "minmax(", 7)) {
        struct track a, b;
        s += 7;
        if (!track_num(&s, &a)) return 0;
        while (is_space((uint8_t)*s) || *s == ',') s++;
        if (!track_num(&s, &b)) return 0;
        while (*s && *s != ')') s++;
        if (*s) s++;
        *t = b; if (b.fr || b.autow || b.pct) t->px = a.px; if (b.pct == 10000) { t->pct = 0; t->fr = 100; }
        *ps = s;
        return 1;
    }
    if ((*s >= '0' && *s <= '9') || *s == '.') {
        for (; (*s >= '0' && *s <= '9') || *s == '.'; s++) { if (*s == '.') f = 1; else if (v < 1000000 && (!f || div < 1000)) { v = v * 10 + *s - '0'; if (f) div *= 10; d = 1; } }
        if (!d) return 0;
        int h = (int)((int64_t)v * 100 / div);               /* у сотих */
        if (ks_ieqn(s, "fr", 2)) t->fr = h; else if (*s == '%') t->pct = h; else if (ks_ieqn(s, "rem", 3) || ks_ieqn(s, "em", 2)) t->px = h * 16 / 100; else t->px = h / 100;
        while (*s == '%' || ((*s | 32) >= 'a' && (*s | 32) <= 'z')) s++;
    } else {
        int p = 0;
        if (*s == ')' || !*s) return 0;
        t->autow = 1; t->minc = ks_ieqn(s, "min-content", 11);
        while (*s && (p || (!is_space((uint8_t)*s) && *s != ')' && *s != ','))) { if (*s == '(') p++; if (*s == ')') p--; s++; }
    }
    *ps = s;
    return 1;
}
static int tracks(const char *s, int w, int gap, struct track *t) {
    int n = 0;
    while (*s && n < MAXCOL) {
        while (is_space((uint8_t)*s)) s++;
        if (*s == '[') { while (*s && *s != ']') s++; if (*s) s++; continue; }
        if (!*s) break;
        if (!ks_ieqn(s, "repeat(", 7)) { if (!track_num(&s, &t[n])) break; n++; continue; }
        struct track r[8]; int k = 0, rep = 0, sum = 0;
        s += 7;
        while (is_space((uint8_t)*s)) s++;
        while (*s >= '0' && *s <= '9' && rep < 1000) rep = rep * 10 + *s++ - '0';
        while (*s && *s != ',') s++;
        if (*s) s++;
        while (*s && *s != ')') { if (is_space((uint8_t)*s)) { s++; continue; } if (k == 8 || !track_num(&s, &r[k])) break; sum += r[k].px + gap; k++; }
        while (*s && *s != ')') s++;
        if (*s) s++;
        if (!k) break;
        if (!rep) { rep = sum > 0 ? (w + gap) / sum : 1; if (rep < 1) rep = 1; }      /* auto-fill / auto-fit */
        for (; rep-- && n + k <= MAXCOL;) for (int i = 0; i < k; i++) t[n++] = r[i];
    }
    return n;
}
/* Де в grid-template-areas ("a b b" "a c c") лежить область name. 1 = знайдено */
static int find_area(const char *s, const char *name, int *r0, int *c0, int *r1, int *c1) {
    int r = 0, hit = 0; uint32_t n = 0;
    while (name[n] && !is_space((uint8_t)name[n]) && name[n] != '/') n++;
    for (; *s; s++) {
        if (*s != '"' && *s != '\'') continue;
        char q = *s++; int c = 0;
        while (*s && *s != q) {
            while (is_space((uint8_t)*s)) s++;
            const char *a = s;
            while (*s && *s != q && !is_space((uint8_t)*s)) s++;
            if (s == a) break;
            if ((uint32_t)(s - a) == n && !memcmp(a, name, n)) { if (!hit) { *r0 = *r1 = r; *c0 = *c1 = c; hit = 1; } if (r > *r1) *r1 = r; if (c > *c1) *c1 = c; if (c < *c0) *c0 = c; }
            c++;
        }
        if (!*s) break;
        r++;
    }
    return hit;
}
/* Колонка елемента: названа область, явний номер або наступна по черзі (*c) */
static int column_of(const struct style *st, const struct style *is, int nc, int *c, int *sp) {
    int r0, c0, r1, c1;
    *sp = is ? is->span : 1;
    if (is && is->area && st->areas && find_area(st->areas, is->area, &r0, &c0, &r1, &c1) && c0 < nc) { *sp = c1 >= nc ? nc - c0 : c1 - c0 + 1; return c0; }
    if (*sp > nc) *sp = nc;
    if (is && is->gcol && is->gcol + *sp - 1 <= nc) *c = is->gcol - 1; else if (*c + *sp > nc) *c = 0;
    int r = *c;
    *c += *sp;
    return r;
}
static void grid_minmax(struct lay *L, struct node *n, const struct style *st, int *mn, int *mx) {
    struct track *t = pool_alloc(L->tmp, sizeof *t * MAXCOL);
    int nc = tracks(st->cols, 0, st->gapx, t), c = 0, lo[MAXCOL], hi[MAXCOL];
    if (nc < 1) { nc = 1; memset(t, 0, sizeof *t); }
    for (int i = 0; i < nc; i++) lo[i] = hi[i] = t[i].px;
    for (struct node *q = n->first; q; q = q->next) {
        if (skip(q) || (q->type == N_TEXT && blank(q)) || (q->type == N_ELEM && q->st->position >= POS_ABS)) continue;
        struct acc a = { 0, 0, 0, 0, 0 }; int sp, k = column_of(st, q->type == N_ELEM ? q->st : 0, nc, &c, &sp);
        acc_node(L, q, st, &a); acc_end(&a);
        if (sp > 1) { for (int i = k; i < k + sp; i++) if (hi[i] < a.mx / sp) hi[i] = a.mx / sp; continue; }
        if (t[k].px && !t[k].fr && !t[k].autow) continue;
        if (a.mn > lo[k]) lo[k] = a.mn;
        if ((t[k].minc ? a.mn : a.mx) > hi[k]) hi[k] = t[k].minc ? a.mn : a.mx;
    }
    *mn = *mx = st->gapx * (nc - 1);
    for (int i = 0; i < nc; i++) { *mn += lo[i]; *mx += hi[i]; }
}
static int grid_box(struct lay *L, struct node *n, const struct style *st, int x, int y, int w, int dh) {
    struct track *t = pool_alloc(L->tmp, sizeof *t * MAXCOL);
    int cw[MAXCOL], cx[MAXCOL + 1], cnt, nc = st->cols ? tracks(st->cols, w, st->gapx, t) : 0, used = 0, fr = 0, autos = 0;
    struct fi *a = gather(L, n, st, w, &cnt);
    queue_children(L, n, x, y);
    if (nc < 1) { nc = 1; memset(t, 0, sizeof *t); t[0].fr = 100; }
    for (int i = 0; i < nc; i++) {
        cw[i] = t[i].px;
        if (t[i].pct) cw[i] = (int)((int64_t)w * t[i].pct / 10000);
        if (t[i].fr) fr += t[i].fr; else if (!t[i].autow) used += cw[i];
    }
    int left = w - used - st->gapx * (nc - 1), lo[MAXCOL], slo = 0, shi = 0, cc = 0;
    memset(lo, 0, sizeof lo);
    for (int k = 0; k < cnt; k++) {                          /* колонки auto - за вмістом; не влазять - стискаємо до найменшої ширини */
        int sp, i = column_of(st, a[k].n->type == N_ELEM ? a[k].n->st : 0, nc, &cc, &sp), m = a[k].ml + a[k].mr;
        if (sp > 1 || !t[i].autow) continue;
        if (a[k].min + m > lo[i]) lo[i] = a[k].min + m;
        if ((t[i].minc ? a[k].min : a[k].base) + m > cw[i]) cw[i] = (t[i].minc ? a[k].min : a[k].base) + m;
    }
    for (int i = 0; i < nc; i++) if (t[i].autow) { if (lo[i] > cw[i]) lo[i] = cw[i]; slo += lo[i]; shi += cw[i]; autos += !t[i].minc; }
    if (shi > left && shi > slo) { int room = left > slo ? left - slo : 0; for (int i = 0; i < nc; i++) if (t[i].autow) cw[i] = lo[i] + (int)((int64_t)(cw[i] - lo[i]) * room / (shi - slo)); }
    for (int i = 0; i < nc; i++) if (t[i].autow) left -= cw[i];
    for (int r = 0; r < nc && fr; r++) {                     /* мінімуми minmax() вилучаємо з поділу */
        int hit = 0;
        for (int i = 0; i < nc; i++) if (t[i].fr > 0 && t[i].px > (int)((int64_t)(left > 0 ? left : 0) * t[i].fr / fr)) { cw[i] = t[i].px; left -= cw[i]; fr -= t[i].fr; t[i].fr = 0; hit = 1; }
        if (!hit) break;
    }
    for (int i = 0; i < nc; i++) { if (t[i].fr) cw[i] = left > 0 ? (int)((int64_t)left * t[i].fr / fr) : 0; else if (t[i].autow && !t[i].minc && !fr && left > 0 && !st->justify) cw[i] += left / autos; }
    cx[0] = 0;
    if (st->justify && !fr) { int g, s = 0; for (int i = 0; i < nc; i++) s += cw[i] + (i ? st->gapx : 0); spread(st->justify, w - s, nc, &cx[0], &g); }
    for (int i = 0; i < nc; i++) cx[i + 1] = cx[i] + cw[i] + st->gapx;
    /* Місця елементів: названа область, явна колонка чи рядок, або наступна вільна клітинка */
    struct place { int r, c, sp, rs; } *at = pool_alloc(L->tmp, sizeof *at * (size_t)(cnt + 1));
    int c = 0, row = 0, rows = 0; uint32_t busy[MAXCOL];      /* busy: на скільки рядків уперед зайнята колонка */
    memset(busy, 0, sizeof busy);
    for (int i = 0; i < cnt; i++) {
        const struct style *is = a[i].n->type == N_ELEM ? a[i].n->st : 0;
        int sp = is ? is->span : 1, r0 = 0, c0 = 0, r1 = 0, c1 = 0;
        if (is && is->area && st->areas && find_area(st->areas, is->area, &r0, &c0, &r1, &c1) && c0 < nc) {
            at[i].r = r0; at[i].c = c0; at[i].sp = c1 >= nc ? nc - c0 : c1 - c0 + 1; at[i].rs = r1 - r0 + 1;
        } else {
            if (sp > nc) sp = nc;
            int want = is && is->gcol && is->gcol + sp - 1 <= nc ? is->gcol - 1 : -1;
            if (is && is->grow1 && is->grow1 < 1000) { row = is->grow1 - 1; c = 0; }
            if (want >= 0 ? want < c : c + sp > nc) { row++; c = 0; }
            if (want < 0) for (int guard = 0; guard < 4000; guard++) {      /* обійти елементи, що звисають із попередніх рядків */
                int hit = 0;
                for (int k = c; k < c + sp; k++) if (busy[k] > (uint32_t)row) hit = 1;
                if (!hit) break;
                if (++c + sp > nc) { row++; c = 0; }
            }
            at[i].r = row; at[i].c = want >= 0 ? want : c; at[i].sp = sp; at[i].rs = is ? is->rspan : 1;
            c = at[i].c + sp;
        }
        for (int k = at[i].c; k < at[i].c + at[i].sp && k < nc; k++) if (busy[k] < (uint32_t)(at[i].r + at[i].rs)) busy[k] = (uint32_t)(at[i].r + at[i].rs);
        if (at[i].r + at[i].rs > rows) rows = at[i].r + at[i].rs;
    }
    if (!rows) return 0;
    int *rh = pool_alloc(L->tmp, sizeof(int) * (size_t)(rows + 1)), *ry = pool_alloc(L->tmp, sizeof(int) * (size_t)(rows + 1)), again = 0, marknq = L->nq; uint32_t mark = L->v->n;
    struct track *tr = pool_alloc(L->tmp, sizeof *tr * MAXCOL), ar; int nr = st->rows ? tracks(st->rows, dh > 0 ? dh : 0, st->gapy, tr) : 0, frs = 0;
    const char *as = st->autorows;
    if (!as || !track_num(&as, &ar)) memset(&ar, 0, sizeof ar);
#define TR(r) ((r) < nr ? &tr[r] : &ar)
    for (int r = 0; r < rows; r++) frs += TR(r)->fr;
lay:
    for (int r = 0; r < rows; r++) {
        if (!again) { rh[r] = TR(r)->px; if (TR(r)->pct && dh > 0) rh[r] = (int)((int64_t)dh * TR(r)->pct / 10000); ry[r] = r ? ry[r - 1] + rh[r - 1] + st->gapy : y; }
        for (int i = 0; i < cnt; i++) {
            if (at[i].r != r) continue;
            struct fi *q = &a[i];
            int aw = cx[at[i].c + at[i].sp] - cx[at[i].c] - st->gapx - q->ml - q->mr, ji = st->jitems, el = q->n->type == N_ELEM;
            if (aw < 0) aw = 0;
            int set = el && (css_width(q->n->st, aw) >= 0 || replaced(q->n));
            q->w = set ? fit(L, q->n, aw, aw) : !el || ji <= A_STRETCH ? (el ? clamp_w(q->n->st, aw, aw) : aw) : q->base < aw ? q->base : aw;
            if (el && replaced(q->n)) { int rw, rh2; rep_size(L, q->n, q->n->st, aw, &rw, &rh2); q->w = rw + hpad(q->n->st, aw); }
            int dx = ji == A_CENTER || (el && !q->n->st->m[1].set && !q->n->st->m[3].set) ? (aw - q->w) / 2 : ji == A_END ? aw - q->w : 0;
            int area = again ? ry[r + at[i].rs - 1] + rh[r + at[i].rs - 1] - ry[r] - q->mt - q->mb : -1;
            lay_item(L, q, st, x + cx[at[i].c] + q->ml + (dx > 0 ? dx : 0), ry[r] + q->mt, again && el && align_of(q, st) == A_STRETCH && !q->n->st->h.set && !rigid(q->n) && area > 0 ? area : -1, aw);
            q->y = ry[r];
            if (!again && at[i].rs == 1 && q->h + q->mt + q->mb > rh[r]) rh[r] = q->h + q->mt + q->mb;
        }
    }
    if (!again) {
        int total = st->gapy * (rows - 1), redo = 0;
        for (int i = 0; i < cnt; i++) if (at[i].rs > 1) {      /* високий елемент розтягує останній зі своїх рядків */
            int have = st->gapy * (at[i].rs - 1), last = at[i].r + at[i].rs - 1;
            for (int k = at[i].r; k <= last; k++) have += rh[k];
            if (a[i].h + a[i].mt + a[i].mb > have) rh[last] += a[i].h + a[i].mt + a[i].mb - have;
        }
        for (int r = 0; r < rows; r++) total += rh[r];
        if (dh > total) {                                    /* висота задана: решту - рядкам fr, а без них усім порівну */
            int left = dh - total;
            for (int r = 0; r < rows; r++) { int k = frs ? (int)((int64_t)left * TR(r)->fr / frs) : TR(r)->px || TR(r)->pct ? 0 : left / rows; rh[r] += k; }
        }
        for (int r = 1; r < rows; r++) ry[r] = ry[r - 1] + rh[r - 1] + st->gapy;
        for (int i = 0; i < cnt; i++) {
            const struct fi *q = &a[i];
            if (q->n->type == N_ELEM && align_of(q, st) == A_STRETCH && !q->n->st->h.set && elastic(q->n) && q->h + q->mt + q->mb + 1 < ry[at[i].r + at[i].rs - 1] + rh[at[i].r + at[i].rs - 1] - ry[at[i].r]) redo = 1;
        }
        if (redo && L->redo < 2) { cut_items(L, mark); L->nq = marknq; again = 1; L->redo++; goto lay; }
    }
    if (again) L->redo--;
    for (int i = 0; i < cnt; i++) {                          /* вирівняти в межах своїх рядків */
        struct fi *q = &a[i]; int last = at[i].r + at[i].rs - 1, al = align_of(q, st), area = ry[last] + rh[last] - ry[at[i].r], free = area - q->h - q->mt - q->mb;
        shift(L, q->i0, q->i1, 0, ry[at[i].r] - q->y);        /* рядок міг зсунутись, поки росли верхні */
        if (free <= 0) continue;
        if (al == A_STRETCH) stretch(L, q, area - q->mt - q->mb); else shift(L, q->i0, q->i1, 0, al == A_CENTER ? free / 2 : al == A_END ? free : 0);
    }
#undef TR
    return ry[rows - 1] + rh[rows - 1] - y;
}

/* ================= таблиці ================= */
struct cell { struct node *n, *row; int r, c, rs, cs, h; uint32_t i0, i1; };
struct tbl { struct cell *c; int n, rows, cols, sp; int *mn, *mx, *w, *pct, *rh; uint8_t *fixed; struct node *t; };

static void table_row(struct tbl *t, struct node *tr, int r, int *busy, int count, int *cap) {
    int c = 0;
    for (struct node *q = tr->first; q; q = q->next) {
        if (skip(q) || q->type != N_ELEM || q->st->position >= POS_ABS || (tr == t->t && q->st->display != D_CELL)) continue;
        while (c < MAXCOL * 4 && busy[c] > r) c++;
        if (c >= MAXCOL * 4) return;
        int cs = num_attr(q, "colspan", 1), rs = num_attr(q, "rowspan", 1);
        if (cs < 1) cs = 1;
        if (cs > MAXCOL * 4 - c) cs = MAXCOL * 4 - c;
        if (rs < 1 || rs > 1000) rs = rs < 1 ? 1000 : 1000;
        if (!count && t->n < *cap) { struct cell *k = &t->c[t->n]; k->n = q; k->row = tr; k->r = r; k->c = c; k->rs = rs; k->cs = cs; }
        t->n++;
        for (int i = 0; i < cs; i++) busy[c + i] = r + rs;
        c += cs;
        if (c > t->cols) t->cols = c;
    }
}
static void table_rows(struct tbl *t, int *busy, int count, int *cap) {
    int loose = 0;
    t->n = t->rows = 0;
    for (int part = 0; part < 3; part++)                     /* thead, tbody, tfoot */
        for (struct node *g = t->t->first; g; g = g->next) {
            if (skip(g) || g->type != N_ELEM) continue;
            int want = g->tag == T_thead ? 0 : g->tag == T_tfoot ? 2 : 1;
            if (want != part || g->st->display == D_CAPTION) continue;
            if (g->st->display == D_ROW) { table_row(t, g, t->rows++, busy, count, cap); continue; }
            if (g->st->display == D_CELL) { if (!loose++) table_row(t, t->t, t->rows++, busy, count, cap); continue; }      /* комірки без рядка: один спільний */
            for (struct node *r = g->first; r; r = r->next) if (r->type == N_ELEM && !skip(r) && g->st->display == D_ROWGROUP) table_row(t, r, t->rows++, busy, count, cap);
        }
}
static struct tbl *table_build(struct lay *L, struct node *n) {
    struct tbl *t = pool_alloc(L->tmp, sizeof *t);
    int *busy = pool_alloc(L->tmp, sizeof(int) * MAXCOL * 5), cap = 0;
    t->t = n;
    table_rows(t, busy, 1, &cap);
    cap = t->n; memset(busy, 0, sizeof(int) * MAXCOL * 5);
    t->c = pool_alloc(L->tmp, sizeof *t->c * (size_t)(cap + 1));
    table_rows(t, busy, 0, &cap);
    size_t k = sizeof(int) * (size_t)(t->cols + 1);
    t->mn = pool_alloc(L->tmp, k); t->mx = pool_alloc(L->tmp, k); t->w = pool_alloc(L->tmp, k); t->pct = pool_alloc(L->tmp, k); t->fixed = pool_alloc(L->tmp, (size_t)t->cols + 1);
    t->rh = pool_alloc(L->tmp, sizeof(int) * (size_t)(t->rows + 1));
    t->sp = n->st->collapse ? 0 : n->st->spacing;
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < t->n; i++) {      /* спершу звичайні комірки, потім об'єднані */
        struct cell *c = &t->c[i];
        if (c->r + c->rs > t->rows) c->rs = t->rows - c->r;
        if (c->n->st->collapse && pass == 0 && c->n->st->bw[3] && n->st->collapse) t->sp = -1;      /* сусідні рамки накладаються */
        if ((c->cs > 1) != pass) continue;
        int mn, mx, sm = 0, sx = 0;
        intrinsic(L, c->n, &mn, &mx);
        const struct len *l = &c->n->st->w;
        if (!pass) {
            if (l->set && l->pct) { if (l->pct > t->pct[c->c]) t->pct[c->c] = l->pct; }
            else if (l->set) { t->fixed[c->c] = 1; if (mx < mn) mx = mn; }
            if (mn > t->mn[c->c]) t->mn[c->c] = mn;
            if (mx > t->mx[c->c]) t->mx[c->c] = mx;
            continue;
        }
        for (int k2 = c->c; k2 < c->c + c->cs; k2++) { sm += t->mn[k2]; sx += t->mx[k2]; }
        sm += t->sp * (c->cs - 1); sx += t->sp * (c->cs - 1);
        for (int k2 = 0; k2 < c->cs; k2++) {
            int ls = c->cs;
            if (mn > sm) t->mn[c->c + k2] += (mn - sm + ls - 1) / ls;
            if (mx > sx) t->mx[c->c + k2] += (mx - sx + ls - 1) / ls;
        }
    }
    for (int i = 0; i < t->cols; i++) if (t->mx[i] < t->mn[i]) t->mx[i] = t->mn[i];
    return t;
}
static void table_minmax(const struct tbl *t, int *mn, int *mx) {
    *mn = *mx = t->sp * (t->cols + 1);
    for (int i = 0; i < t->cols; i++) { *mn += t->mn[i]; *mx += t->mx[i]; }
    if (*mn < 0) *mn = 0;
    if (*mx < 0) *mx = 0;
}
static int table_box(struct lay *L, struct node *n, int x, int y, int *bw, int cbw) {
    const struct style *st = n->st;
    struct tbl *t = table_build(L, n);
    int pl = pbw(st, 3, cbw), pt = pbw(st, 0, cbw), pb = pbw(st, 2, cbw), inner = *bw - hpad(st, cbw), mn, mx, od = L->defh, q0 = L->nq, y0 = y;
    if (++L->depth > 300) { L->depth--; return 0; }
    table_minmax(t, &mn, &mx);
    if (inner < mn) { inner = mn; *bw = inner + hpad(st, cbw); }
    int room = inner - t->sp * (t->cols + 1), sum = 0, smn = 0, smx = 0;
    for (int i = 0; i < t->cols; i++) { smn += t->mn[i]; smx += t->mx[i]; }
    for (int i = 0; i < t->cols; i++) t->w[i] = smx <= room || smx == smn ? t->mx[i] : t->mn[i] + (int)((int64_t)(t->mx[i] - t->mn[i]) * (room - smn) / (smx - smn));
    for (int i = 0; i < t->cols; i++) if (t->pct[i]) { int w = (int)((int64_t)room * t->pct[i] / 10000); t->w[i] = w > t->mn[i] ? w : t->mn[i]; }
    for (int i = 0; i < t->cols; i++) sum += t->w[i];
    for (int pass = 0; pass < 2 && sum != room; pass++) {    /* решту - колонкам без власної ширини, потім усім */
        int base = 0, diff = room - sum;
        for (int i = 0; i < t->cols; i++) if (pass || (!t->fixed[i] && !t->pct[i])) base += diff > 0 ? t->w[i] + 1 : t->w[i] - t->mn[i];
        if (base <= 0) continue;
        for (int i = 0; i < t->cols; i++) if (pass || (!t->fixed[i] && !t->pct[i])) { int d = (int)((int64_t)diff * (diff > 0 ? t->w[i] + 1 : t->w[i] - t->mn[i]) / base); if (t->w[i] + d < t->mn[i]) d = t->mn[i] - t->w[i]; t->w[i] += d; sum += d; }
    }
    for (struct node *c = n->first; c; c = c->next) if (!skip(c) && c->type == N_ELEM && c->st->display == D_CAPTION) y += body(L, c, x, y, *bw, -1, *bw);
    uint32_t bi = L->v->n;
    struct ditem *q = item(L, IT_BOX, n, x, y, *bw, 0);
    frame(q, st);
    int *cx = pool_alloc(L->tmp, sizeof(int) * (size_t)(t->cols + 2)), cy = y + pt + t->sp;
    cx[0] = x + pl + t->sp;
    for (int i = 0; i < t->cols; i++) cx[i + 1] = cx[i] + t->w[i] + t->sp;
    L->defh = -1;
    int k = 0;
    for (int r = 0; r < t->rows; r++) {
        int h = 0, k0 = k;
        for (; k < t->n && t->c[k].r == r; k++) {
            struct cell *c = &t->c[k];
            int w = cx[c->c + c->cs] - cx[c->c] - t->sp;
            c->i0 = L->v->n;
            const struct style *cs = c->n->st;
            struct len sw = cs->h;                           /* висота комірки - це мінімум рядка, а не межа */
            c->n->st->h.set = 0;
            c->h = body(L, c->n, cx[c->c], cy, w, -1, inner);
            c->n->st->h = sw;
            if (sw.set && !sw.pct && c->h < sw.px) c->h = sw.px;
            c->i1 = L->v->n;
            if (c->i0 < c->i1 && !(L->v->it[c->i0].bg >> 24) && !cs->hidden) {      /* фон рядка чи секції видно крізь комірку */
                const struct style *rs = c->row->st, *gs = c->row->parent ? c->row->parent->st : 0;
                L->v->it[c->i0].bg = rs->bg >> 24 ? rs->bg : gs && gs->display == D_ROWGROUP ? gs->bg : 0;
            }
            if (c->rs == 1 && c->h > h) h = c->h;
        }
        if (k0 < k && t->c[k0].row != n && t->c[k0].row->st->h.set && !t->c[k0].row->st->h.pct && h < t->c[k0].row->st->h.px) h = t->c[k0].row->st->h.px;
        for (int i = 0; i < k; i++) if (t->c[i].rs > 1 && t->c[i].r + t->c[i].rs - 1 == r) {      /* об'єднана по рядках закінчується тут */
            int have = h;
            for (int j = t->c[i].r; j < r; j++) have += t->rh[j] + t->sp;
            if (t->c[i].h > have) h += t->c[i].h - have;
        }
        t->rh[r] = h;
        cy += h + t->sp;
    }
    for (int i = 0; i < t->n; i++) {
        struct cell *c = &t->c[i];
        int h = t->sp * (c->rs - 1), va = c->n->st->valign;
        for (int j = c->r; j < c->r + c->rs && j < t->rows; j++) h += t->rh[j];
        if (c->i0 >= c->i1) continue;
        if (h > c->h && va != VA_TOP && va != VA_BASE) shift(L, c->i0 + 1, c->i1, 0, va == VA_BOTTOM ? h - c->h : (h - c->h) / 2);
        L->v->it[c->i0].h = h;
    }
    int full = cy - y + pb;
    if (st->h.set && !st->h.pct && full < st->h.px) full = st->h.px;
    if (bi < L->v->n) L->v->it[bi].h = full;
    if (st->position != POS_STATIC) run_abs(L, n, q0, x, y, *bw, full);
    L->defh = od; L->depth--;
    return full + y - y0;
}

/* ================= вхід ================= */
/* ::before і ::after: справжні вузли, але в дереві вони лише на час розкладки (скрипти їх не бачать) */
static uint32_t css_text(const struct node *n, const char *v, char *o, uint32_t max) {      /* content: "a" attr(b) "\201C" */
    uint32_t k = 0;
    while (*v && k + 8 < max) {
        if (*v == '"' || *v == '\'') {
            char q = *v++;
            while (*v && *v != q && k + 8 < max) {
                if (*v != '\\') { o[k++] = *v++; continue; }
                uint32_t cp = 0; int d = 0;
                for (v++; d < 6; d++, v++) { char l = ks_lower(*v); if (*v >= '0' && *v <= '9') cp = cp * 16 + (uint32_t)(*v - '0'); else if (l >= 'a' && l <= 'f') cp = cp * 16 + (uint32_t)(l - 'a') + 10; else break; }
                if (d) { k += u8_put(o + k, cp > 0x10FFFF || !cp ? 0xFFFD : cp); if (*v == ' ') v++; } else if (*v) o[k++] = *v++;
            }
            if (*v) v++;
        } else if (ks_ieqn(v, "attr(", 5)) {
            char a[40]; uint32_t i = 0;
            for (v += 5; *v && *v != ')'; v++) if (i < sizeof a - 1 && *v != ' ') a[i++] = ks_lower(*v);
            a[i] = 0;
            if (*v) v++;
            const char *s = dom_attr(n, a);
            while (s && *s && k + 8 < max) o[k++] = *s++;
        } else if (ks_ieqn(v, "open-quote", 10)) { k += u8_put(o + k, 0xAB); v += 10; }
        else if (ks_ieqn(v, "close-quote", 11)) { k += u8_put(o + k, 0xBB); v += 11; }
        else v++;
    }
    return k;
}
static void generate(struct lay *L, struct node *n, int pe) {
    struct style *st = pool_alloc(L->tmp, sizeof *st);
    if (!css_pseudo(L->c, n, pe, st)) { pool_free(L->tmp, st, sizeof *st); return; }
    char b[512];
    uint32_t k = css_text(n, st->content, b, sizeof b);
    struct node *g = pool_alloc(L->tmp, sizeof *g), *t = 0;
    g->type = N_ELEM; g->name = pool_strn(L->tmp, pe == 1 ? "::before" : "::after", pe == 1 ? 8 : 7); g->st = st; g->parent = n;
    if (k) { t = pool_alloc(L->tmp, sizeof *t); t->type = N_TEXT; t->name = pool_strn(L->tmp, b, k); t->len = k; t->parent = g; g->first = g->last = t; }
    if (pe == 1) { g->next = n->first; if (n->first) n->first->prev = g; else n->last = g; n->first = g; }
    else { g->prev = n->last; if (n->last) n->last->next = g; else n->first = g; n->last = g; }
    g->allnext = L->gen; L->gen = g;
}
static void ungen(struct lay *L) {
    for (struct node *g = L->gen; g; g = g->allnext) {
        if (g->prev) g->prev->next = g->next; else g->parent->first = g->next;
        if (g->next) g->next->prev = g->prev; else g->parent->last = g->prev;
    }
    L->gen = 0;
}
static void restyle(struct lay *L, struct node *n, const struct style *pa, int depth) {
    if (!n->st) n->st = pool_alloc(&L->d->pool, sizeof *n->st);
    css_compute(L->c, n, pa, n->st);
    if (L->d->scripting && n->tag == T_noscript) n->st->display = D_NONE;
    if (n->tag == T_summary && n->st->display == D_BLOCK && !n->st->p[3].px) n->st->p[3].px = 16;
    if (n->st->display == D_NONE || depth > 280) {            /* піддерево не стилізуємо, але й старих вказівників на звільнене не лишаємо */
        for (struct node *c = dom_next(n, n); c; c = dom_next(c, n)) if (c->st) { c->st->vars = 0; c->st->cols = c->st->rows = c->st->autorows = c->st->areas = c->st->area = 0; c->st->bgimg = c->st->mask = 0; c->st->grad = 0; c->st->content = c->st->anim = c->st->fill.url = c->st->stroke.url = 0; c->st->display = D_NONE; }
        return;
    }
    if (n->tag == T_svg) return;                              /* вміст стилізує svg.c, коли малює */
    for (struct node *c = n->first; c; c = c->next) if (c->type == N_ELEM) restyle(L, c, n->st, depth + 1);
    if ((n->st->display == D_TABLE || n->st->display == D_ITABLE) && n->tag != T_table) {      /* "таблиця" без жодного рядка чи комірки - це блок завширшки з вміст */
        int rows = 0, any = 0;
        for (struct node *c = n->first; c; c = c->next) if (c->type == N_ELEM ? !skip(c) : c->type == N_TEXT && !blank(c)) { any = 1; if (c->type == N_ELEM && (c->st->display == D_ROW || c->st->display == D_ROWGROUP || c->st->display == D_CELL)) rows = 1; }
        if (any && !rows) {
            n->st->display = n->st->display == D_TABLE ? D_BLOCK : D_IBLOCK; n->st->snug = 1;
            for (struct node *c = n->first; c; c = c->next) if (c->type == N_ELEM && !skip(c) && c->st->display == D_CAPTION) { c->st->display = D_BLOCK; c->st->caption = 1; }
        }
    }
    if (!replaced(n) && n->tag != T_br) { generate(L, n, 1); generate(L, n, 2); }
}
/* Тінь, градієнт і фонова картинка: дописуємо в кінці, коли розміри рамок остаточні */
static void bg_image(struct lay *L, const struct ditem *box, const struct style *st, struct rimg *r, uint32_t tint) {
    int x = box->x + st->bw[3], y = box->y + st->bw[0], bw = box->w - st->bw[1] - st->bw[3], bh = box->h - st->bw[0] - st->bw[2], w, h;
    if (bw < 1 || bh < 1 || !r || r->state != 1) return;
    w = r->w; h = r->h;
    if (w < 1 || h < 1) return;
    if (r->svg && !st->bgsize && (w > bw || h > bh) && tint) { w = bw; h = bh; }
    if (st->bgsize == BGS_LEN) {
        int sw = len_px(st->bgw, bw, 0), sh = len_px(st->bgh, bh, 0);
        if (!st->bgw.set) sw = (int)((int64_t)w * sh / h);
        if (!st->bgh.set) sh = (int)((int64_t)h * sw / w);
        w = sw; h = sh;
    } else if (st->bgsize) {
        int byw = (int64_t)bw * h > (int64_t)bh * w;          /* cover: ширина вирішальна */
        if (st->bgsize == BGS_CONTAIN) byw = !byw;
        if (byw) { h = (int)((int64_t)h * bw / w); w = bw; } else { w = (int)((int64_t)w * bh / h); h = bh; }
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    struct anim *a = rimg_scaled(r, w, h);
    if (!a) return;
    struct ditem *t = item(L, IT_TILE, box->node, x, y, bw, bh);
    if (L->v->oom) { anim_unref(a); return; }
    t->u.i.a = a; t->u.i.tint = tint; t->u.i.rx = st->bgrepx; t->u.i.ry = st->bgrepy;
    t->u.i.ox = st->bgx.px + (int)((int64_t)(bw - w) * st->bgx.pct / 10000); t->u.i.oy = st->bgy.px + (int)((int64_t)(bh - h) * st->bgy.pct / 10000);
    if (a->n > 1) L->v->animated = 1;
}
static void corners(struct ditem *q, const struct style *st, int w, int h, int cut) {
    int r[4];
    for (int i = 0; i < 4; i++) { r[i] = (st->rad[i].set ? radius(st->rad[i], w, h) : 0) - cut; q->r[i] = (uint16_t)(r[i] < 0 ? 0 : r[i]); }
}
/* Маленька повернута рамка - стрілочки меню, хрестики: малюємо її як картинку */
static int turned(struct lay *L, const struct ditem *q, const struct style *st) {
    int d = q->w + q->h + 2, w = q->w, h = q->h; int64_t sn = 0, cs = 65536;
    static const int32_t t[10] = { 0, 11380, 22415, 32768, 42126, 50203, 56756, 61584, 64540, 65536 };      /* синус через 10 градусів */
    for (int k = 0; k < 2; k++) { int a = (st->rot + k * 90) % 360, s = a >= 180, b = a % 180; if (b > 90) b = 180 - b; int64_t v = b == 90 ? 65536 : t[b / 10] + (int64_t)(t[b / 10 + 1] - t[b / 10]) * (b % 10) / 10; if (s) v = -v; if (k) cs = v; else sn = v; }
    struct { int x0, y0, x1, y1; uint32_t c; } p[5] = { { 0, 0, w, h, st->mask ? 0 : st->bg }, { 0, 0, w, st->bw[0], st->bc[0] }, { w - st->bw[1], 0, w, h, st->bc[1] }, { 0, h - st->bw[2], w, h, st->bc[2] }, { 0, 0, st->bw[3], h, st->bc[3] } };
    struct ras r;
    if (st->bgimg || st->grad || w < 1 || h < 1 || ras_init(&r, d, d)) return 0;
    struct bitmap *b = bm_new(d, d); struct anim *a = kmalloc(sizeof *a); uint8_t *m = kmalloc((uint32_t)(d * d));
    if (!b || !a || !m) { bm_unref(b); kfree(a); kfree(m); ras_free(&r); return 0; }
    for (int i = 0; i < 5; i++) {
        if (!(p[i].c >> 24) || p[i].x0 >= p[i].x1 || p[i].y0 >= p[i].y1 || (i && !st->bw[i - 1])) continue;
        for (int k = 0; k < 4; k++) {
            int64_t x = (k == 1 || k == 2 ? p[i].x1 : p[i].x0) * 2 - w, y = (k > 1 ? p[i].y1 : p[i].y0) * 2 - h;      /* у половинах пікселя від центра */
            int32_t X = (int32_t)((x * cs - y * sn) / 2 + d * 32768), Y = (int32_t)((x * sn + y * cs) / 2 + d * 32768);
            if (k) ras_line(&r, X, Y); else ras_move(&r, X, Y);
        }
        ras_done(&r, m, 0);
        for (int k = 0; k < d * d; k++) { uint32_t v = m[k] * (p[i].c >> 24) / 255; if (v > b->px[k] >> 24) b->px[k] = v << 24 | (p[i].c & 0xFFFFFF); }
    }
    ras_free(&r); kfree(m);
    memset(a, 0, sizeof *a); a->refs = a->n = 1; a->fr[0] = b;
    struct ditem *o = item(L, IT_IMG, q->node, q->x + (w - d) / 2, q->y + (h - d) / 2, d, d);
    if (L->v->oom) { anim_unref(a); return 1; }
    o->u.i.a = a; o->alpha = q->alpha; o->cx0 = q->cx0; o->cy0 = q->cy0; o->cx1 = q->cx1; o->cy1 = q->cy1;
    return 1;
}
static void decorate(struct lay *L) {
    struct view *v = L->v;
    struct ditem *old = v->it; uint32_t n = v->n, any = 0;
    for (uint32_t i = 0; i < n && !any; i++) if (old[i].node && old[i].node->st && ((old[i].main && (decor(old[i].node->st) || old[i].node->st->rad[0].set || old[i].node->st->rad[2].set || old[i].node->st->rot)) || old[i].kind == IT_IMG)) any = 1;
    if (!any || v->oom) return;
    v->it = 0; v->n = v->cap = 0;
    uint32_t i = 0;
    for (; i < n; i++) {
        struct ditem o = old[i], *q;
        const struct style *st = o.node ? o.node->st : 0;
        uint32_t i0 = v->n;
        L->link = o.link; L->z = o.z;
        if (st && o.main) {
            struct ditem m = o;
            if (st->rot && o.w <= 64 && o.h <= 64 && turned(L, &o, st)) continue;
            if (o.w < 1 || o.h < 1 || o.w > 30000) { m.main = 0; q = item(L, 0, 0, 0, 0, 0, 0); if (v->oom) break; *q = m; continue; }      /* item() без пам'яті пише в нікуди */
            for (int k = st->nsh - 1; k >= 0; k--) { q = item(L, IT_SHADOW, o.node, o.x, o.y, o.w, o.h); q->u.s = st->sh[k]; corners(q, st, o.w, o.h, 0); }
            corners(&m, st, o.w, o.h, 0);
            if (st->mask) m.bg = 0;
            q = item(L, 0, 0, 0, 0, 0, 0);
            if (v->oom) break;
            *q = m;
            if (st->mask) bg_image(L, &o, st, st->mask->img, o.bg >> 24 ? o.bg : 0xFF000000u);
            else for (int k = 0; k < 2; k++) {
                if (k == st->gradtop) { if (st->bgimg) bg_image(L, &o, st, st->bgimg->img, 0); }
                else if (st->grad) { q = item(L, IT_GRAD, o.node, o.x + st->bw[3], o.y + st->bw[0], o.w - st->bw[1] - st->bw[3], o.h - st->bw[0] - st->bw[2]); q->u.g = *st->grad; }
            }
            for (uint32_t k = i0; k < v->n; k++) {            /* усі частини обрізаються й бліднуть разом із рамкою */
                q = &v->it[k];
                if (q->kind == IT_GRAD || q->kind == IT_TILE) corners(q, st, o.w, o.h, st->bw[0]);
                q->cx0 = o.cx0; q->cy0 = o.cy0; q->cx1 = o.cx1; q->cy1 = o.cy1; q->kx0 = o.kx0; q->ky0 = o.ky0; q->kx1 = o.kx1; q->ky1 = o.ky1; q->kr = o.kr; q->alpha = o.alpha;
            }
        } else {
            q = item(L, 0, 0, 0, 0, 0, 0);
            if (v->oom) break;
            *q = o;
            if (o.kind == IT_IMG && st) corners(q, st, o.w, o.h, 0);
        }
    }
    for (; i < n; i++) if (old[i].kind >= IT_IMG) anim_unref(old[i].u.i.a);      /* що не вмістилось */
    kfree(old);
}
static void sort_z(struct view *v) {                         /* z-index: розкласти за рівнями, порядок усередині рівня зберегти */
    int lv[32], n = 0;
    for (uint32_t i = 0; i < v->n; i++) {
        int k = 0;
        while (k < n && lv[k] != v->it[i].z) k++;
        if (k == n && n < 32) lv[n++] = v->it[i].z;
    }
    if (n < 2) return;
    for (int i = 1; i < n; i++) for (int k = i; k && lv[k] < lv[k - 1]; k--) { int t = lv[k]; lv[k] = lv[k - 1]; lv[k - 1] = t; }
    struct ditem *o = kmalloc((uint32_t)sizeof *o * v->cap);
    if (!o) return;
    uint32_t w = 0;
    for (int k = 0; k < n; k++) for (uint32_t i = 0; i < v->n; i++) {
        int z = v->it[i].z, best = 0;
        while (best < n - 1 && lv[best] < z) best++;
        if (best == k) o[w++] = v->it[i];
    }
    kfree(v->it); v->it = o;
}
struct view *layout(struct doc *d, struct css *c, struct pool *tmp, int vw, int vh, const struct node *focus) {
    static uint32_t pass;
    struct lay *L = pool_alloc(tmp, sizeof *L);
    struct view *v = kmalloc(sizeof *v);
    if (!v) return 0;
    memset(v, 0, sizeof *v);
    L->d = d; L->c = c; L->v = v; L->tmp = tmp; L->focus = focus; L->link = -1; L->defh = vh; L->vw = vw; L->vh = vh; L->pass = ++pass ? pass : ++pass;
    v->w = vw; v->refs = 1;
    trap_t *old = d->pool.trap, here;                        /* брак пам'яті посеред розкладки: view треба звільнити */
    trap_t *oldt = tmp->trap;
    if (trap_set(here)) { ungen(L); d->pool.trap = old; tmp->trap = oldt; kfree(L->at); view_free(v); return 0; }
    d->pool.trap = tmp->trap = &here;
    restyle(L, d->html, 0, 0);
    v->bg = d->html->st->bg;
    if (!(v->bg >> 24) && d->body->st) { v->bg = d->body->st->bg; d->body->st->bg = 0; } else d->html->st->bg = 0;
    if (!(v->bg >> 24)) v->bg = 0xFFFFFFFF;
    struct flow f = { 0, 0, 0 };
    struct bfc *b = pool_alloc(tmp, sizeof *b);
    if (d->html->st->display != D_NONE) do_block(L, d->html, 0, vw, &f, b);
    commit(&f);
    int h = bottom(b, 3, f.y);
    run_abs(L, 0, 0, 0, 0, vw, h > vh ? h : vh);
    ungen(L);
    decorate(L);
    for (uint32_t i = 0; i < v->n; i++) {
        struct ditem *q = &v->it[i];
        int e = q->y + q->h;
        if (e > q->cy1) e = q->cy1;
        q->nohit = q->node && q->node->st && q->node->st->nohit;
        if (e > h && q->x < vw && q->kind != IT_SHADOW && (q->kind != IT_BOX || q->bg >> 24)) h = e;
        if (q->link == -2) {                                 /* абсолютний елемент усередині посилання */
            q->link = -1;
            for (const struct node *a = q->node; a && q->link < 0; a = a->parent) if (a->tag == T_a && dom_attr(a, "href")) q->link = link_of(L, dom_attr(a, "href"));
        }
    }
    v->h = h;
    sort_z(v);
    kfree(L->at);
    d->pool.trap = old; tmp->trap = oldt;
    return v;
}
const struct ditem *view_hit(const struct view *v, int x, int y) {
    for (uint32_t i = v->n; i--;) {
        const struct ditem *q = &v->it[i];
        if (q->node && !q->nohit && q->kind != IT_SHADOW && x >= q->x && x < q->x + q->w && y >= q->y && y < q->y + q->h && x >= q->cx0 && x < q->cx1 && y >= q->cy0 && y < q->cy1) return q;
    }
    return 0;
}
