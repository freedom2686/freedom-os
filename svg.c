/* SVG: дерево розбирає dom.c, властивості (fill, stroke...) обчислює css.c, контури заливає raster.c.
 * Числа - 32.32 із проміжним множенням у 128 біт: у файлах трапляються і масштаб 0.0001, і координати в тисячах. */
#include "svg.h"
#include "raster.h"
#include "klib.h"
#include "mem.h"

typedef int64_t fx;
#define ONE ((fx)1 << 32)
#define BIG ((fx)1 << 50)                                    /* межа чисел із файлу: добутки не переповнюються */
struct mat { fx a, b, c, d, e, f; };                         /* x' = a*x + c*y + e, y' = b*x + d*y + f */
struct pt { int32_t x, y, mv; };                             /* 16.16 пікселя; mv: 1 - початок контуру, 2 - кінець замкненого */
struct sv {
    struct doc *d; struct css *c; struct bitmap *b;
    struct pt *p; uint32_t n, cap; int bad;                  /* точки поточного контуру */
    fx vw, vh;                                               /* розмір області перегляду (для відсотків) */
    int left;                                                /* скільки ще елементів малювати */
};

static fx cl(fx v) { return v > BIG ? BIG : v < -BIG ? -BIG : v; }
static fx mul(fx a, fx b) { __int128 r = ((__int128)a * b) >> 32; return r > BIG ? BIG : r < -BIG ? -BIG : (fx)r; }
static fx dv(fx a, fx b) {                                    /* 128/64 без бібліотеки gcc */
    int neg = (a < 0) != (b < 0);
    uint64_t x = a < 0 ? (uint64_t)-a : (uint64_t)a, y = b < 0 ? (uint64_t)-b : (uint64_t)b, q, r;
    if (!y || (x >> 18) >= y) return neg ? -BIG : BIG;
    __asm__("divq %4" : "=a"(q), "=d"(r) : "a"(x << 32), "d"(x >> 32), "r"(y) : "cc");
    return neg ? -(fx)q : (fx)q;
}
static fx root(fx v) {                                        /* корінь */
    if (v <= 0) return 0;
    uint64_t u = (uint64_t)v, r = 0, b = 1ull << 62; int s = 0;
    while (u < 1ull << 60) { u <<= 2; s++; }
    for (; b; b >>= 2) if (u >= r + b) { u -= r + b; r = (r >> 1) + b; } else r >>= 1;
    return (fx)((r << 16) >> s);
}
static fx sine(fx deg) {                                      /* градуси */
    deg %= 360 * ONE;
    if (deg < 0) deg += 360 * ONE;
    int neg = deg >= 180 * ONE;
    if (neg) deg -= 180 * ONE;
    if (deg > 90 * ONE) deg = 180 * ONE - deg;
    fx x = mul(deg, 74961321), x2 = mul(x, x), t = x, s = x;      /* пi/180 * 2^32; ряд Тейлора */
    for (int i = 2; i < 14; i += 2) { t = -mul(t, x2) / (i * (i + 1)); s += t; }
    return neg ? -s : s;
}
static fx cosine(fx deg) { return sine(deg + 90 * ONE); }

/* ================= числа й атрибути ================= */
static int sp(char c) { return c == ' ' || c == ',' || c == '\n' || c == '\t' || c == '\r'; }
static int num(const char **ps, fx *o) {                      /* 1 = прочитали число */
    const char *s = *ps; int neg = 0, d = 0, ex = 0;
    uint64_t v = 0, f = 0, k = 1;
    while (sp(*s)) s++;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    for (; *s >= '0' && *s <= '9'; s++, d = 1) if (v < 1000000) v = v * 10 + (uint64_t)(*s - '0');
    if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++, d = 1) if (k < 1000000000) { f = f * 10 + (uint64_t)(*s - '0'); k *= 10; }
    if (!d) return 0;
    fx r = (fx)(v << 32) + (fx)((f << 32) / k);
    if ((*s == 'e' || *s == 'E') && ((s[1] >= '0' && s[1] <= '9') || ((s[1] == '-' || s[1] == '+') && s[2] >= '0' && s[2] <= '9'))) {
        int en = s[1] == '-';
        for (s += s[1] == '-' || s[1] == '+' ? 2 : 1; *s >= '0' && *s <= '9'; s++) if (ex < 40) ex = ex * 10 + *s - '0';
        while (ex--) r = en ? r / 10 : cl(r * 10);
    }
    *o = cl(neg ? -r : r);
    *ps = s;
    return 1;
}
static fx attr(const struct node *n, const char *a, fx dflt, fx base) {      /* довжина; відсоток - від base */
    const char *s = dom_attr(n, a); fx v;
    if (!s || !num(&s, &v)) return dflt;
    return *s == '%' ? mul(v / 100, base) : v;
}
static int is(const struct node *n, const char *name) { return n->type == N_ELEM && ks_eq(n->name, name); }

static struct mat mm(const struct mat *p, const struct mat *q) {      /* спершу q, потім p */
    struct mat r = { mul(p->a, q->a) + mul(p->c, q->b), mul(p->b, q->a) + mul(p->d, q->b), mul(p->a, q->c) + mul(p->c, q->d), mul(p->b, q->c) + mul(p->d, q->d),
                     cl(mul(p->a, q->e) + mul(p->c, q->f) + p->e), cl(mul(p->b, q->e) + mul(p->d, q->f) + p->f) };
    r.a = cl(r.a); r.b = cl(r.b); r.c = cl(r.c); r.d = cl(r.d);
    return r;
}
static void transform(const char *s, struct mat *m) {
    while (s && *s) {
        while (sp(*s)) s++;
        const char *t = s; fx v[6] = { 0, 0, 0, 0, 0, 0 }; int k = 0;
        while (*s && *s != '(') s++;
        if (!*s) return;
        s++;
        while (k < 6 && num(&s, &v[k])) { k++; while (*s && *s != ')' && !sp(*s) && !(*s >= '0' && *s <= '9') && *s != '-' && *s != '.' && *s != '+') s++; }
        while (*s && *s != ')') s++;
        if (*s) s++;
        struct mat q = { ONE, 0, 0, ONE, 0, 0 };
        if (ks_ieqn(t, "matrix", 6)) { q.a = v[0]; q.b = v[1]; q.c = v[2]; q.d = v[3]; q.e = v[4]; q.f = v[5]; }
        else if (ks_ieqn(t, "translate", 9)) { q.e = v[0]; q.f = v[1]; }
        else if (ks_ieqn(t, "scale", 5)) { q.a = v[0]; q.d = k > 1 ? v[1] : v[0]; }
        else if (ks_ieqn(t, "rotate", 6)) {
            q.a = q.d = cosine(v[0]); q.b = sine(v[0]); q.c = -q.b;
            q.e = v[1] - mul(q.a, v[1]) - mul(q.c, v[2]); q.f = v[2] - mul(q.b, v[1]) - mul(q.d, v[2]);
        } else if (ks_ieqn(t, "skewx", 5)) q.c = dv(sine(v[0]), cosine(v[0]));
        else if (ks_ieqn(t, "skewy", 5)) q.b = dv(sine(v[0]), cosine(v[0]));
        *m = mm(m, &q);
    }
}

/* ================= контур -> точки в пікселях ================= */
static void add(struct sv *s, fx x, fx y, int mv) {           /* x, y - вже пікселі 32.32 */
    if (s->n == s->cap) {
        uint32_t c = s->cap ? s->cap * 2 : 512;
        struct pt *p = c > 400000 ? 0 : kmalloc(c * (uint32_t)sizeof *p);
        if (!p) { s->bad = 1; return; }
        if (s->p) { memcpy(p, s->p, s->n * sizeof *p); kfree(s->p); }
        s->p = p; s->cap = c;
    }
    fx l = (fx)16000 << 32;
    x = x > l ? l : x < -l ? -l : x; y = y > l ? l : y < -l ? -l : y;
    s->p[s->n++] = (struct pt){ (int32_t)(x >> 16), (int32_t)(y >> 16), mv };
}
struct pen { struct sv *s; const struct mat *m; fx x, y, sx, sy, dx, dy; };      /* координати файлу; dx, dy - пікселі попередньої точки */
static void map(const struct mat *m, fx x, fx y, fx *ox, fx *oy) { *ox = cl(mul(m->a, x) + mul(m->c, y) + m->e); *oy = cl(mul(m->b, x) + mul(m->d, y) + m->f); }
static void move(struct pen *q, fx x, fx y) { q->x = q->sx = x; q->y = q->sy = y; map(q->m, x, y, &q->dx, &q->dy); add(q->s, q->dx, q->dy, 1); }
static void line(struct pen *q, fx x, fx y) { q->x = x; q->y = y; map(q->m, x, y, &q->dx, &q->dy); add(q->s, q->dx, q->dy, 0); }
static void shut(struct pen *q) { line(q, q->sx, q->sy); if (q->s->n) q->s->p[q->s->n - 1].mv = 2; }
static int64_t iabs(int64_t v) { return v < 0 ? -v : v; }
static void cubic(struct pen *q, fx ax, fx ay, fx bx, fx by, fx x, fx y) {
    fx x0 = q->dx, y0 = q->dy, x1, y1, x2, y2, x3, y3; int n = 1;
    map(q->m, ax, ay, &x1, &y1); map(q->m, bx, by, &x2, &y2); map(q->m, x, y, &x3, &y3);
    int64_t e = iabs(x0 - 2 * x1 + x2), t;
    if ((t = iabs(y0 - 2 * y1 + y2)) > e) e = t;
    if ((t = iabs(x1 - 2 * x2 + x3)) > e) e = t;
    if ((t = iabs(y1 - 2 * y2 + y3)) > e) e = t;
    e >>= 27;                                                /* у 1/32 пікселя */
    while (n * n < e && n < 64) n++;
    for (int i = 1; i < n; i++) {
        int64_t u = n - i, k = (int64_t)n * n * n, a = u * u * u, b = 3 * u * u * i, c = 3 * u * i * i, d = (int64_t)i * i * i;
        /* по черзі ділимо, щоб не вийти за 64 біти: координати тут до 2^50 */
        add(q->s, x0 / k * a + x1 / k * b + x2 / k * c + x3 / k * d, y0 / k * a + y1 / k * b + y2 / k * c + y3 / k * d, 0);
    }
    q->x = x; q->y = y; q->dx = x3; q->dy = y3;
    add(q->s, x3, y3, 0);
}
static void quad(struct pen *q, fx cx, fx cy, fx x, fx y) { cubic(q, q->x + (cx - q->x) / 3 * 2, q->y + (cy - q->y) / 3 * 2, x + (cx - x) / 3 * 2, y + (cy - y) / 3 * 2, x, y); }
/* Дуга еліпса (команда A). На одиничному колі вектори радіусів повертаємо по чверті - без арктангенса */
static void arc(struct pen *q, fx rx, fx ry, fx phi, int large, int sweep, fx x, fx y) {
    fx ox = q->x, oy = q->y, co = cosine(phi), si = sine(phi), dx = x - ox, dy = y - oy;
    rx = iabs(rx); ry = iabs(ry);
    if (rx < 4096 || ry < 4096 || (!dx && !dy)) { line(q, x, y); return; }
    fx ex = dv(mul(co, dx) + mul(si, dy), rx) / 2, ey = dv(mul(co, dy) - mul(si, dx), ry) / 2, s = mul(ex, ex) + mul(ey, ey), h = 0;
    if (iabs(ex) > 1000 * ONE || iabs(ey) > 1000 * ONE) { line(q, x, y); return; }
    if (s >= ONE) { fx k = root(s); rx = mul(rx, k); ry = mul(ry, k); ex = dv(ex, k); ey = dv(ey, k); }      /* радіуси замалі: збільшуємо */
    else h = root(dv(ONE - s, s));
    if (large == sweep) h = -h;
    fx cx = ex - mul(ey, h), cy = ey + mul(ex, h);           /* центр відносно початку */
    fx ux = -cx, uy = -cy, vx = 2 * ex - cx, vy = 2 * ey - cy, dir = sweep ? 1 : -1;
    for (int i = 0; i < 4; i++) {
        fx cr = (mul(ux, vy) - mul(uy, vx)) * dir, dt = mul(ux, vx) + mul(uy, vy), nx = vx, ny = vy, k; int last = cr >= -64 && dt >= 0 && (i || cr > 0 || !large);
        if (last) { fx c2 = root((ONE + dt) / 2), s2 = root(ONE - dt > 0 ? (ONE - dt) / 2 : 0); k = dv(s2, ONE + c2) / 3 * 4; }
        else { nx = -uy * dir; ny = ux * dir; k = 2372044938; }      /* 0.5523 */
        fx ax = ux - mul(uy, k) * dir, ay = uy + mul(ux, k) * dir, bx = nx + mul(ny, k) * dir, by = ny - mul(nx, k) * dir;
#define U(px, py) ox + mul(co, mul(rx, cx + (px))) - mul(si, mul(ry, cy + (py))), oy + mul(si, mul(rx, cx + (px))) + mul(co, mul(ry, cy + (py)))
        if (last) { cubic(q, U(ax, ay), U(bx, by), x, y); return; }
        cubic(q, U(ax, ay), U(bx, by), U(nx, ny));
        ux = nx; uy = ny;
    }
    line(q, x, y);
}
static int flag(const char **ps, int *f) { const char *s = *ps; while (sp(*s)) s++; if (*s != '0' && *s != '1') return 0; *f = *s == '1'; *ps = s + 1; return 1; }
static void path(struct pen *q, const char *s) {
    char c = 0, prev = 0; fx kx = 0, ky = 0, v[7];           /* kx, ky - попередня керівна точка (для S і T) */
    for (;;) {
        while (sp(*s)) s++;
        if (!*s || q->s->bad) return;
        if ((*s | 32) >= 'a' && (*s | 32) <= 'z') { c = *s++; if ((c | 32) == 'z') { if (q->s->n) { shut(q); prev = 'z'; } continue; } }
        else if (!c || (c | 32) == 'z') return;
        int rel = c >= 'a', l = c | 32, need = l == 'm' || l == 'l' || l == 't' ? 2 : l == 'h' || l == 'v' ? 1 : l == 'c' ? 6 : l == 's' || l == 'q' ? 4 : l == 'a' ? 7 : 0, fl[2];
        if (!need) return;
        for (int i = 0; i < need; i++) { if (l == 'a' && (i == 3 || i == 4)) { if (!flag(&s, &fl[i - 3])) return; } else if (!num(&s, &v[i])) return; }
        fx bx = rel ? q->x : 0, by = rel ? q->y : 0;
        if (l != 'm' && (prev == 'z' || !q->s->n)) { fx x = q->x, y = q->y; move(q, x, y); }
        switch (l) {
        case 'm': move(q, bx + v[0], by + v[1]); c = rel ? 'l' : 'L'; break;
        case 'l': line(q, bx + v[0], by + v[1]); break;
        case 'h': line(q, bx + v[0], q->y); break;
        case 'v': line(q, q->x, by + v[0]); break;
        case 'c': case 's': {
            int o = l == 's' ? 0 : 2;
            fx ax = o ? bx + v[0] : prev == 'c' ? 2 * q->x - kx : q->x, ay = o ? by + v[1] : prev == 'c' ? 2 * q->y - ky : q->y;
            kx = bx + v[o]; ky = by + v[o + 1];
            cubic(q, ax, ay, kx, ky, bx + v[o + 2], by + v[o + 3]);
            break;
        }
        case 'q': kx = bx + v[0]; ky = by + v[1]; quad(q, kx, ky, bx + v[2], by + v[3]); break;
        case 't': kx = prev == 'q' ? 2 * q->x - kx : q->x; ky = prev == 'q' ? 2 * q->y - ky : q->y; quad(q, kx, ky, bx + v[0], by + v[1]); break;
        default: arc(q, v[0], v[1], v[2], fl[0], fl[1], bx + v[5], by + v[6]); break;
        }
        prev = l == 's' ? 'c' : l == 't' ? 'q' : (char)l;
    }
}
static void ellipse(struct pen *q, fx cx, fx cy, fx rx, fx ry) {
    if (rx <= 0 || ry <= 0) return;
    move(q, cx + rx, cy); arc(q, rx, ry, 0, 0, 1, cx, cy + ry); arc(q, rx, ry, 0, 0, 1, cx - rx, cy); arc(q, rx, ry, 0, 0, 1, cx, cy - ry); arc(q, rx, ry, 0, 0, 1, cx + rx, cy);
    shut(q);
}
static int outline(struct sv *s, struct pen *q, const struct node *n) {      /* 1 = це фігура */
    if (is(n, "path")) { const char *d = dom_attr(n, "d"); if (d) path(q, d); return 1; }
    if (is(n, "rect")) {
        fx x = attr(n, "x", 0, s->vw), y = attr(n, "y", 0, s->vh), w = attr(n, "width", 0, s->vw), h = attr(n, "height", 0, s->vh), rx = attr(n, "rx", -1, s->vw), ry = attr(n, "ry", -1, s->vh);
        if (w <= 0 || h <= 0) return 1;
        if (rx < 0) rx = ry;
        if (ry < 0) ry = rx;
        if (rx > w / 2) rx = w / 2;
        if (ry > h / 2) ry = h / 2;
        if (rx <= 0 || ry <= 0) { move(q, x, y); line(q, x + w, y); line(q, x + w, y + h); line(q, x, y + h); shut(q); return 1; }
        move(q, x + rx, y); line(q, x + w - rx, y); arc(q, rx, ry, 0, 0, 1, x + w, y + ry); line(q, x + w, y + h - ry); arc(q, rx, ry, 0, 0, 1, x + w - rx, y + h);
        line(q, x + rx, y + h); arc(q, rx, ry, 0, 0, 1, x, y + h - ry); line(q, x, y + ry); arc(q, rx, ry, 0, 0, 1, x + rx, y);
        shut(q);
        return 1;
    }
    if (is(n, "circle")) { fx r = attr(n, "r", 0, s->vw); ellipse(q, attr(n, "cx", 0, s->vw), attr(n, "cy", 0, s->vh), r, r); return 1; }
    if (is(n, "ellipse")) { ellipse(q, attr(n, "cx", 0, s->vw), attr(n, "cy", 0, s->vh), attr(n, "rx", 0, s->vw), attr(n, "ry", 0, s->vh)); return 1; }
    if (is(n, "line")) { move(q, attr(n, "x1", 0, s->vw), attr(n, "y1", 0, s->vh)); line(q, attr(n, "x2", 0, s->vw), attr(n, "y2", 0, s->vh)); return 1; }
    int poly = is(n, "polygon");
    if (poly || is(n, "polyline")) {
        const char *p = dom_attr(n, "points"); fx x, y; int k = 0;
        while (p && num(&p, &x) && num(&p, &y)) { if (k++) line(q, x, y); else move(q, x, y); }
        if (poly && k) shut(q);
        return 1;
    }
    return 0;
}

/* ================= заливка ================= */
struct color { uint32_t c; int op; const uint32_t *ramp; int radial; fx a, b, k, a2, b2, k2; };      /* градієнт: t = a*x + b*y + k (для радіального - вектор (t, t2)) */

static void over(uint32_t *d, uint32_t c, uint32_t a) {        /* колір c із прозорістю a (0..255) поверх пікселя з власною прозорістю */
    uint32_t da = *d >> 24;
    if (!a) return;
    if (a == 255 || !da) { *d = a << 24 | (c & 0xFFFFFF); return; }
    uint32_t ra = a * 255 + da * (255 - a), r = 0;            /* x255 */
    for (int s = 0; s < 24; s += 8) r |= (((c >> s & 255) * a * 255 + (*d >> s & 255) * da * (255 - a) + ra / 2) / ra) << s;
    *d = ((ra + 127) / 255) << 24 | r;
}
static void fill(struct sv *s, const struct color *k, const struct pt *p, uint32_t n, int evenodd) {
    int32_t x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN;
    struct ras r;
    if (n < 2) return;
    for (uint32_t i = 0; i < n; i++) { if (p[i].x < x0) x0 = p[i].x; if (p[i].x > x1) x1 = p[i].x; if (p[i].y < y0) y0 = p[i].y; if (p[i].y > y1) y1 = p[i].y; }
    x0 >>= 16; y0 >>= 16; x1 = (x1 >> 16) + 1; y1 = (y1 >> 16) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->b->w) x1 = s->b->w;
    if (y1 > s->b->h) y1 = s->b->h;
    if (x0 >= x1 || y0 >= y1) return;
    int w = x1 - x0, h = y1 - y0;
    uint8_t *m = kmalloc((uint32_t)(w * h));
    if (!m || ras_init(&r, w, h)) { kfree(m); s->bad = 1; return; }
    for (uint32_t i = 0; i < n; i++) { int32_t x = p[i].x - x0 * 65536, y = p[i].y - y0 * 65536; if (p[i].mv == 1) ras_move(&r, x, y); else ras_line(&r, x, y); }
    ras_done(&r, m, evenodd);
    ras_free(&r);
    for (int y = 0; y < h; y++) {
        uint32_t *o = s->b->px + (size_t)(y0 + y) * (size_t)s->b->w + x0; const uint8_t *q = m + y * w;
        fx X = ((fx)x0 << 32) + ONE / 2, Y = ((fx)(y0 + y) << 32) + ONE / 2, t = 0, t2 = 0;
        if (k->ramp) { t = mul(k->a, X) + mul(k->b, Y) + k->k; t2 = mul(k->a2, X) + mul(k->b2, Y) + k->k2; }
        for (int x = 0; x < w; x++, t += k->a, t2 += k->a2) {
            if (!q[x]) continue;
            uint32_t c = k->c;
            if (k->ramp) { fx v = k->radial ? (iabs(t) > 4 * ONE || iabs(t2) > 4 * ONE ? ONE : root(mul(t, t) + mul(t2, t2))) : t; c = k->ramp[v <= 0 ? 0 : v >= ONE ? 255 : (int)(v >> 24)]; }
            over(&o[x], c, (c >> 24) * (uint32_t)k->op / 255 * q[x] / 255);
        }
    }
    kfree(m);
}
/* Обведення: на кожен відрізок - прямокутник, на стики - клин або коло; все однаково зорієнтоване, тож складається в одну фігуру */
static void tri(struct sv *o, const int64_t *v, int n) {      /* опуклий многокутник; напрям обходу вирівнюємо */
    int64_t ar = 0;
    for (int i = 0; i < n; i++) { int j = (i + 1) % n; ar += (v[i * 2] >> 8) * (v[j * 2 + 1] >> 8) - (v[j * 2] >> 8) * (v[i * 2 + 1] >> 8); }
    for (int i = 0; i < n; i++) { int j = ar >= 0 ? i : n - 1 - i; add(o, v[j * 2] * 65536, v[j * 2 + 1] * 65536, !i); }
}
static void disc(struct sv *o, int64_t x, int64_t y, int64_t r) {
    static const int32_t cs[8] = { 65536, 60547, 46341, 25080, 0, -25080, -46341, -60547 };
    int64_t v[32];
    for (int i = 0; i < 16; i++) { int64_t c = i < 8 ? cs[i] : -cs[i - 8], s = i < 4 ? -cs[i + 4] : i < 12 ? cs[i - 4] : -cs[i - 12]; v[i * 2] = x + r * c / 65536; v[i * 2 + 1] = y - r * s / 65536; }
    tri(o, v, 16);
}
static void join(struct sv *o, const struct pt *p, int64_t ax, int64_t ay, int64_t bx, int64_t by, int64_t hw, int kind) {      /* a, b - напрями відрізків, 16.16 */
    int64_t cr = (ax * by - ay * bx) / 65536, dt = (ax * bx + ay * by) / 65536, s = cr > 0 ? -1 : 1;
    if (kind == 1 && dt < 62000) { disc(o, p->x, p->y, hw); return; }
    if (iabs(cr) < 64 && dt > 0) return;
    int64_t nx = -ay * s, ny = ax * s, mx = -by * s, my = bx * s, v[8] = { p->x, p->y, p->x + nx * hw / 65536, p->y + ny * hw / 65536, 0, 0, 0, 0 };
    int k = 2;
    if (kind != 2 && dt > -57344) { int64_t d = 65536 + dt; v[4] = p->x + (nx + mx) * hw / d; v[5] = p->y + (ny + my) * hw / d; k = 3; }      /* вістря, якщо кут не надто гострий */
    v[k * 2] = p->x + mx * hw / 65536; v[k * 2 + 1] = p->y + my * hw / 65536;
    tri(o, v, k + 1);
}
static void stroke(struct sv *s, const struct color *c, const struct style *st, int64_t hw) {      /* hw - півширини, 16.16 пікселя */
    struct sv o = *s;
    o.p = 0; o.n = o.cap = 0;
    for (uint32_t i = 0; i < s->n && !o.bad;) {
        uint32_t e = i + 1;
        while (e < s->n && s->p[e].mv != 1) e++;
        int closed = s->p[e - 1].mv == 2, have = 0;
        int64_t fx0 = 0, fy0 = 0, px = 0, py = 0;
        for (uint32_t k = i; k + 1 < e; k++) {
            const struct pt *a = &s->p[k], *b = &s->p[k + 1];
            int64_t dx = (int64_t)b->x - a->x, dy = (int64_t)b->y - a->y, l = isqrt_fx(dx * dx + dy * dy);
            if (l < 512) continue;
            dx = dx * 65536 / l; dy = dy * 65536 / l;
            int64_t nx = -dy * hw / 65536, ny = dx * hw / 65536, ex0 = 0, ey0 = 0, ex1 = 0, ey1 = 0;
            if (st->cap == 2 && !closed) { if (!have) { ex0 = dx * hw / 65536; ey0 = dy * hw / 65536; } if (k + 2 == e) { ex1 = dx * hw / 65536; ey1 = dy * hw / 65536; } }
            int64_t v[8] = { a->x + nx - ex0, a->y + ny - ey0, b->x + nx + ex1, b->y + ny + ey1, b->x - nx + ex1, b->y - ny + ey1, a->x - nx - ex0, a->y - ny - ey0 };
            tri(&o, v, 4);
            if (have) join(&o, a, px, py, dx, dy, hw, st->join); else { fx0 = dx; fy0 = dy; if (st->cap == 1 && !closed) disc(&o, a->x, a->y, hw); }
            px = dx; py = dy; have = 1;
            if (k + 2 == e && !closed && st->cap == 1) disc(&o, b->x, b->y, hw);
        }
        if (closed && have) join(&o, &s->p[i], px, py, fx0, fy0, hw, st->join);
        else if (!have && st->cap == 1 && e > i) disc(&o, s->p[i].x, s->p[i].y, hw);
        i = e;
    }
    fill(&o, c, o.p, o.n, 0);
    kfree(o.p);
}

/* ================= градієнти ================= */
static const char *href(const struct node *n) { const char *h = dom_attr(n, "href"); return h ? h : dom_attr(n, "xlink:href"); }
static const struct node *target(const struct sv *s, const struct node *n) { const char *h = href(n); return h && *h == '#' ? dom_by_id(s->d, h + 1) : 0; }
static const char *gattr(const struct sv *s, const struct node *n, const char *a) { for (int i = 0; n && i < 6; i++, n = target(s, n)) { const char *v = dom_attr(n, a); if (v) return v; } return 0; }
static fx gnum(const struct sv *s, const struct node *n, const char *a, fx dflt, int box, fx base) {
    const char *v = gattr(s, n, a); fx x;
    if (!v) { v = 0; return box ? dflt : mul(dflt, base); }
    if (!num(&v, &x)) return 0;
    return *v == '%' ? (box ? x / 100 : mul(x / 100, base)) : x;
}
static int gradient(struct sv *s, const struct style *st, const char *id, const struct mat *M, uint32_t *ramp, struct color *k) {      /* 0 = градієнта немає */
    const struct node *g = dom_by_id(s->d, id), *sn = g;
    if (!g || g->type != N_ELEM) return 0;
    int lin = is(g, "lineargradient"), n = 0; uint32_t c[24]; int pos[24];
    if (!lin && !is(g, "radialgradient")) return 0;
    for (int i = 0; i < 6 && sn; i++) { const struct node *q = sn->first; while (q && !is(q, "stop")) q = q->next; if (q) break; sn = target(s, sn); }      /* зупинки можуть бути в іншого градієнта */
    if (!sn) return 0;
    struct style *t = kmalloc(sizeof *t);
    if (!t) return 0;
    for (struct node *q = sn->first; q && n < 24; q = q->next) if (is(q, "stop")) {
        css_compute(s->c, q, st, t);
        fx o = attr(q, "offset", 0, ONE); const char *v = dom_attr(q, "offset");
        if (v) { fx x; const char *w = v; if (num(&w, &x)) o = *w == '%' ? x / 100 : x; }
        pos[n] = o <= 0 ? 0 : o >= ONE ? 256 : (int)(o >> 24);
        if (n && pos[n] < pos[n - 1]) pos[n] = pos[n - 1];
        c[n++] = (t->stopc & 0xFFFFFF) | (t->stopc >> 24) * t->stopop / 255 << 24;
    }
    kfree(t);
    if (!n) return 0;
    for (int i = 0, j = 0; i < 256; i++) {
        while (j < n && pos[j] <= i) j++;
        if (!j || j == n) { ramp[i] = c[j ? n - 1 : 0]; continue; }
        int d = pos[j] - pos[j - 1], u = i - pos[j - 1]; uint32_t r = 0;
        for (int b = 0; b < 32; b += 8) { int a0 = (int)(c[j - 1] >> b & 255), a1 = (int)(c[j] >> b & 255); r |= (uint32_t)(a0 + (a1 - a0) * u / d) << b; }
        ramp[i] = r;
    }
    const char *un = gattr(s, g, "gradientunits"); int box = !un || !ks_ieqn(un, "userspace", 9);
    struct mat G = *M;
    if (box) {                                               /* одиниці - прямокутник навколо фігури, вже в пікселях */
        int32_t x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN;
        for (uint32_t i = 0; i < s->n; i++) { const struct pt *p = &s->p[i]; if (p->x < x0) x0 = p->x; if (p->x > x1) x1 = p->x; if (p->y < y0) y0 = p->y; if (p->y > y1) y1 = p->y; }
        if (!s->n || x1 <= x0 || y1 <= y0) { k->c = c[n - 1]; return 1; }
        G = (struct mat){ ((fx)x1 - x0) * 65536, 0, 0, ((fx)y1 - y0) * 65536, (fx)x0 * 65536, (fx)y0 * 65536 };
    }
    transform(gattr(s, g, "gradienttransform"), &G);
    struct mat L = { ONE, 0, 0, ONE, 0, 0 };                 /* одиничний відрізок або коло -> простір градієнта */
    if (lin) {
        fx x1 = gnum(s, g, "x1", 0, box, s->vw), y1 = gnum(s, g, "y1", 0, box, s->vh), x2 = gnum(s, g, "x2", ONE, box, s->vw), y2 = gnum(s, g, "y2", 0, box, s->vh);
        L = (struct mat){ x2 - x1, y2 - y1, y1 - y2, x2 - x1, x1, y1 };
    } else {
        fx r = gnum(s, g, "r", ONE / 2, box, s->vw);
        L = (struct mat){ r, 0, 0, r, gnum(s, g, "cx", ONE / 2, box, s->vw), gnum(s, g, "cy", ONE / 2, box, s->vh) };
    }
    G = mm(&G, &L);
    /* Обернена матриця. Масштабуємо рядками, бо визначник буває дуже малим або дуже великим */
    fx big = iabs(G.a) > iabs(G.b) ? iabs(G.a) : iabs(G.b), t1 = iabs(G.c) > iabs(G.d) ? iabs(G.c) : iabs(G.d);
    if (t1 > big) big = t1;
    if (big < 1024) { k->c = c[n - 1]; return 1; }
    fx a = dv(G.a, big), b = dv(G.b, big), cc = dv(G.c, big), d = dv(G.d, big), det = mul(a, d) - mul(b, cc);
    if (iabs(det) < 1024) { k->c = c[n - 1]; return 1; }
    fx q = dv(ONE, big);
    k->a = mul(dv(d, det), q); k->b = mul(dv(-cc, det), q); k->a2 = mul(dv(-b, det), q); k->b2 = mul(dv(a, det), q);
    k->k = -mul(k->a, G.e) - mul(k->b, G.f); k->k2 = -mul(k->a2, G.e) - mul(k->b2, G.f);
    k->ramp = ramp; k->radial = !lin;
    return 1;
}
static int paint_of(struct sv *s, const struct style *st, const struct paint *p, int op, const struct mat *M, uint32_t *ramp, struct color *k) {      /* 0 = не малювати */
    memset(k, 0, sizeof *k);
    if (p->kind == PT_NONE || !op) return 0;
    k->c = p->c; k->op = op;
    return p->kind == PT_COLOR ? p->c >> 24 != 0 : gradient(s, st, p->url, M, ramp, k);
}

/* ================= дерево ================= */
static int viewbox(const struct node *n, fx v[4]) { const char *s = dom_attr(n, "viewbox"); if (!s) return 0; for (int i = 0; i < 4; i++) if (!num(&s, &v[i])) return 0; return v[2] > 0 && v[3] > 0; }
static void fit(const struct node *n, fx x, fx y, fx w, fx h, struct mat *m, struct sv *s) {      /* viewBox -> прямокутник x, y, w, h */
    fx v[4]; const char *pa = dom_attr(n, "preserveaspectratio");
    struct mat q = { ONE, 0, 0, ONE, x, y };
    if (viewbox(n, v)) {
        fx sx = dv(w, v[2]), sy = dv(h, v[3]);
        int al = 1, slice = 0;
        if (pa) { for (const char *c = pa; *c; c++) { if (ks_ieqn(c, "none", 4)) al = 0; if (ks_ieqn(c, "slice", 5)) slice = 1; } }
        if (al) { if ((sx < sy) != slice) sy = sx; else sx = sy; }
        int ax = pa && ks_ieqn(pa, "xmin", 4) ? 0 : pa && ks_ieqn(pa, "xmax", 4) ? 2 : 1, ay = 1;
        for (const char *c = pa; c && *c; c++) { if (ks_ieqn(c, "ymin", 4)) ay = 0; if (ks_ieqn(c, "ymax", 4)) ay = 2; }
        q.a = sx; q.d = sy;
        q.e = x - mul(v[0], sx) + (w - mul(v[2], sx)) / 2 * ax; q.f = y - mul(v[1], sy) + (h - mul(v[3], sy)) / 2 * ay;
        w = v[2]; h = v[3];
    }
    *m = mm(m, &q);
    s->vw = w; s->vh = h;
}
static void walk(struct sv *s, struct node *n, const struct style *st, struct mat M, int op, int depth, int use);
static void kids(struct sv *s, struct node *n, const struct style *st, const struct mat *M, int op, int depth, int use) {
    for (struct node *c = n->first; c && s->left > 0; c = c->next) if (c->type == N_ELEM) walk(s, c, st, *M, op, depth + 1, use);
}
static void walk(struct sv *s, struct node *n, const struct style *pa, struct mat M, int op, int depth, int use) {      /* use: ланцюжок <use>, захист від циклів */
    static const char *const skip[] = { "defs", "symbol", "clippath", "mask", "lineargradient", "radialgradient", "pattern", "title", "desc", "style", "filter", "marker", "metadata", "script", "text", "image", "foreignobject" };
    if (depth > 24 || --s->left < 0) return;
    if (!use) for (uint32_t i = 0; i < sizeof skip / sizeof skip[0]; i++) if (is(n, skip[i])) return;
    struct style *st = kmalloc(sizeof *st);
    if (!st) return;
    css_compute(s->c, n, pa, st);
    if (st->display == D_NONE && !(use < 0)) { kfree(st); return; }
    op = op * st->opac / 255;
    transform(dom_attr(n, "transform"), &M);
    if (use < 0) use = -use;
    if (n->tag == T_svg || is(n, "symbol")) {
        fx w = s->vw, h = s->vh;
        fit(n, attr(n, "x", 0, w), attr(n, "y", 0, h), attr(n, "width", w, w), attr(n, "height", h, h), &M, s);
        kids(s, n, st, &M, op, depth, use);
        s->vw = w; s->vh = h;
    } else if (is(n, "use")) {
        const struct node *t = target(s, n);
        if (t && t->type == N_ELEM && use < 4 && !dom_contains(t, n)) {
            struct mat q = { ONE, 0, 0, ONE, attr(n, "x", 0, s->vw), attr(n, "y", 0, s->vh) };
            fx w = s->vw, h = s->vh;
            M = mm(&M, &q);
            s->vw = attr(n, "width", w, w); s->vh = attr(n, "height", h, h);
            walk(s, (struct node *)(uintptr_t)t, st, M, op, depth + 1, -(use + 1));
            s->vw = w; s->vh = h;
        }
    } else if (is(n, "g") || n->tag == T_a || is(n, "switch")) kids(s, n, st, &M, op, depth, use);
    else {
        struct pen q; memset(&q, 0, sizeof q);
        q.s = s; q.m = &M; s->n = 0;
        if (op && !st->hidden && outline(s, &q, n) && s->n > 1 && !s->bad) {
            static uint32_t ramp[256]; struct color k;
            if (paint_of(s, st, &st->fill, st->fillop * op / 255, &M, ramp, &k)) fill(s, &k, s->p, s->n, st->evenodd);
            if (st->strokew && paint_of(s, st, &st->stroke, st->strokeop * op / 255, &M, ramp, &k)) {
                fx det = iabs(mul(M.a, M.d) - mul(M.b, M.c)), hw = mul(root(det), (fx)st->strokew * ONE / 200);
                const char *ve = dom_attr(n, "vector-effect");
                if (ve && ks_ieqn(ve, "non-scaling", 11)) hw = (fx)st->strokew * ONE / 200;
                if (hw > 0 && hw < 4000 * ONE) {
                    if (hw < ONE / 2) { k.op = (int)(k.op * (hw >> 16) / 32768); hw = ONE / 2; if (k.op < 40) k.op = 40; }      /* тонша за піксель: блідіша, а не вужча */
                    stroke(s, &k, st, hw >> 16);
                }
            }
        }
    }
    kfree(st);
}
static struct bitmap *orphan;                                /* якщо css_compute вистрибнув через брак пам'яті, картинку звільнимо наступного разу */
struct bitmap *svg_node(struct doc *d, struct css *c, struct node *n, int w, int h) {
    struct sv s; memset(&s, 0, sizeof s);
    struct mat m = { ONE, 0, 0, ONE, 0, 0 };
    bm_unref(orphan);
    s.d = d; s.c = c; s.b = orphan = bm_new(w, h); s.left = 20000;
    if (!s.b) return 0;
    fit(n, 0, 0, (fx)w << 32, (fx)h << 32, &m, &s);
    kids(&s, n, n->st, &m, 255, 0, 0);                       /* прозорість самого <svg> врахує розкладка */
    kfree(s.p);
    orphan = 0;
    return s.b;
}
void svg_box(const struct node *n, int *w, int *h) {
    fx v[4];
    if (viewbox(n, v)) { *w = (int)((v[2] + ONE / 2) >> 32); *h = (int)((v[3] + ONE / 2) >> 32); if (*w < 1) *w = 1; if (*h < 1) *h = 1; if (*w > 20000) *w = 20000; if (*h > 20000) *h = 20000; }
    else { *w = 300; *h = 150; }
}
static uint32_t mix(uint32_t h, const char *s) { while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h * 31; }
static uint32_t sig(const struct doc *d, const struct node *n, uint32_t h, int depth) {
    if (n->type != N_ELEM) return h;
    h = mix(h, n->name);
    for (const struct dattr *a = n->attrs; a; a = a->next) h = mix(mix(h, a->name), a->val);
    if (is(n, "use") && depth < 40) { const char *r = href(n); const struct node *t = r && *r == '#' ? dom_by_id(d, r + 1) : 0; h = t && !dom_contains(t, n) ? sig(d, t, h, depth + 20) : h + 1; }
    for (const struct node *c = n->first; c && depth < 60; c = c->next) h = sig(d, c, h, depth + 1);
    return h;
}
uint32_t svg_sig(const struct doc *d, const struct node *n) {
    const struct style *s = n->st;
    return sig(d, n, 2166136261u, 0) ^ (s->color * 3 + s->fill.c * 5 + s->fill.kind * 7u + s->stroke.c * 11 + s->stroke.kind * 13u + (uint32_t)s->strokew * 17);
}

/* ================= окремий файл ================= */
static int find(const uint8_t *d, uint32_t n) {              /* місце "<svg" на початку файлу або -1 */
    for (uint32_t i = 0; i + 5 < n && i < 8192; i++) {
        if (d[i] != '<') continue;
        if (!memcmp(d + i, "<svg", 4) && (d[i + 4] <= ' ' || d[i + 4] == '>')) return (int)i;
        if (d[i + 1] != '?' && d[i + 1] != '!') return -1;    /* інший тег: це не SVG */
        if (i + 7 < n && !memcmp(d + i, "<!--", 4)) while (i + 3 < n && memcmp(d + i, "-->", 3)) i++;
    }
    return -1;
}
int svg_size(const uint8_t *d, uint32_t n, int *w, int *h) {
    int at = find(d, n); fx v[3][4]; int have[3] = { 0, 0, 0 };
    if (at < 0) return -1;
    static const char *const nm[3] = { "width", "height", "viewBox" };
    for (uint32_t i = (uint32_t)at + 4; i + 9 < n && d[i] != '>'; i++) {
        if (d[i] == '"' || d[i] == '\'') { uint8_t q = d[i++]; while (i < n && d[i] != q) i++; continue; }
        if (d[i - 1] > ' ') continue;
        for (int k = 0; k < 3; k++) {
            uint32_t l = (uint32_t)strlen(nm[k]), j = i + l;
            if (j + 2 >= n || !ks_ieqn((const char *)d + i, nm[k], l) || d[j] != '=') continue;
            char b[80]; uint32_t m = 0; uint8_t q = d[j + 1];
            for (j += 2; j < n && d[j] != q && m < sizeof b - 1; j++) b[m++] = (char)d[j];
            b[m] = 0;
            const char *p = b; int c = 0;
            while (c < 4 && num(&p, &v[k][c])) c++;
            while (*p == ' ') p++;
            have[k] = k == 2 ? c == 4 && v[2][2] > 0 && v[2][3] > 0 : c == 1 && *p != '%' && *p != 'e' && v[k][0] > 0;
        }
    }
    *w = 300; *h = 150;
    fx a = have[0] ? v[0][0] : have[2] ? v[2][2] : 0, b = have[1] ? v[1][0] : have[2] ? v[2][3] : 0;
    if (have[2] && have[0] && !have[1]) b = mul(a, dv(v[2][3], v[2][2]));
    if (have[2] && have[1] && !have[0]) a = mul(b, dv(v[2][2], v[2][3]));
    if (a > 0) *w = (int)((a + ONE / 2) >> 32);
    if (b > 0) *h = (int)((b + ONE / 2) >> 32);
    if (*w < 1) *w = 1;
    if (*h < 1) *h = 1;
    if (*w > IMG_SIDE) *w = IMG_SIDE;
    if (*h > IMG_SIDE) *h = IMG_SIDE;
    return 0;
}
struct bitmap *svg_draw(const uint8_t *f, uint32_t n, int w, int h) {
    struct work { trap_t trap; struct doc d; struct pool rules, tmp; struct style st; struct bitmap *b; } *q = kmalloc(sizeof *q);
    if (!q) return 0;
    memset(q, 0, sizeof *q);
    pool_init(&q->rules, 8u << 20, &q->trap); pool_init(&q->tmp, 8u << 20, &q->trap);
    dom_init(&q->d, 16u << 20, &q->trap);
    if (!trap_set(q->trap)) {
        dom_parse(&q->d, (const char *)f, n);
        struct css *c = css_new(&q->rules, &q->tmp, w, h);
        struct node *s = 0;
        for (struct node *k = q->d.root; k; k = dom_next(k, q->d.root)) {
            if (k->tag == T_svg && !s) s = k;
            if (k->tag == T_style && k->first && k->first->type == N_TEXT) css_add(c, k->first->name, k->first->len);
        }
        if (s) { css_compute(c, s, 0, &q->st); s->st = &q->st; q->b = svg_node(&q->d, c, s, w, h); }
    }
    struct bitmap *b = q->b;
    dom_destroy(&q->d); pool_destroy(&q->rules); pool_destroy(&q->tmp);
    kfree(q);
    return b;
}
