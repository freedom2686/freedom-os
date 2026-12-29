/* Регулярні вирази JavaScript: розбір у дерево і пошук із поверненням. Працює по символах UTF-8.
 * Кількість кроків обмежена: вираз на кшталт (a+)+b інакше міг би думати вічно. */
#include "jsint.h"

enum { R_CHAR, R_ANY, R_SET, R_CAT, R_ALT, R_REP, R_GROUP, R_BREF, R_BOL, R_EOL, R_WORDB, R_NWORDB, R_LOOK, R_EMPTY, R_BEHIND };
struct rng { uint32_t a, b; };
struct rn { uint8_t op, neg, lazy; int min, max, g, g1; uint32_t c; struct rng *r; int nr; struct rn *a, *next; };      /* CAT/ALT: діти a, a->next...; REP: групи g..g1 всередині */
struct rx { struct pool *pool; struct rn *root; int ngroups; char flags[8]; int icase, multi, dotall; char *names[32]; int name_g[32], nnames; size_t used; struct rn *all; };
struct rp { struct js *j; struct rx *x; const char *s, *e; const char *err; int depth; };

static void *ra(struct rp *p, size_t n) { return pool_alloc(p->x->pool, n); }
static struct rn *rn_new(struct rp *p, int op) { struct rn *n = ra(p, sizeof *n); n->op = (uint8_t)op; return n; }
static uint32_t get_cp(const char **ps, const char *e) {
    const uint8_t *s = (const uint8_t *)*ps;
    uint32_t c = *s++, k = c < 0xC0 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    if (k) c &= 0x3F >> k;
    while (k-- && (const char *)s < e && (*s & 0xC0) == 0x80) c = c << 6 | (*s++ & 63);
    *ps = (const char *)s;
    return c;
}
static uint32_t fold(uint32_t c) { return (c >= 'A' && c <= 'Z') || (c >= 0x410 && c <= 0x42F) ? c + 32 : c >= 0x400 && c <= 0x40F ? c + 80 : c == 0x490 ? 0x491 : c; }
static int is_word(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

struct bset { struct rng r[256]; int n; };
static void add(struct bset *b, uint32_t a, uint32_t z) { if (b->n < 256) { b->r[b->n].a = a; b->r[b->n++].b = z; } }
static void add_class(struct bset *b, char c) {
    static const struct rng d[] = { { '0', '9' } }, w[] = { { '0', '9' }, { 'A', 'Z' }, { '_', '_' }, { 'a', 'z' } },
        s[] = { { 9, 13 }, { 32, 32 }, { 0xA0, 0xA0 }, { 0x2000, 0x200A }, { 0x2028, 0x2029 }, { 0x202F, 0x202F }, { 0x3000, 0x3000 }, { 0xFEFF, 0xFEFF } };
    const struct rng *r = (c | 32) == 'd' ? d : (c | 32) == 'w' ? w : s;
    int n = (c | 32) == 'd' ? 1 : (c | 32) == 'w' ? 4 : 8;
    if (c >= 'a') { for (int i = 0; i < n; i++) add(b, r[i].a, r[i].b); return; }
    uint32_t at = 0;                                        /* \D \W \S - доповнення */
    for (int i = 0; i < n; i++) { if (r[i].a > at) add(b, at, r[i].a - 1); at = r[i].b + 1; }
    add(b, at, 0x10FFFF);
}
static struct rn *set_node(struct rp *p, const struct bset *b, int neg) {
    struct rn *n = rn_new(p, R_SET);
    n->neg = (uint8_t)neg; n->nr = b->n; n->r = ra(p, sizeof *n->r * (size_t)(b->n + 1));
    memcpy(n->r, b->r, sizeof *n->r * (size_t)b->n);
    return n;
}
static uint32_t hex(struct rp *p, int k) { uint32_t v = 0; while (k-- && p->s < p->e) { char c = *p->s; int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; if (d < 0) break; v = v * 16 + (uint32_t)d; p->s++; } return v; }
static uint32_t escape(struct rp *p) {                      /* після '\': один символ */
    char c = *p->s++;
    switch (c) {
    case 'n': return '\n'; case 't': return '\t'; case 'r': return '\r'; case 'f': return '\f'; case 'v': return '\v';
    case '0': return 0;
    case 'c': return p->s < p->e ? (uint32_t)(*p->s++ & 31) : 0;
    case 'x': return hex(p, 2);
    case 'u': if (p->s < p->e && *p->s == '{') { p->s++; uint32_t v = hex(p, 6); if (p->s < p->e) p->s++; return v; } {
        uint32_t v = hex(p, 4);
        if (v >= 0xD800 && v < 0xDC00 && p->e - p->s >= 6 && p->s[0] == '\\' && p->s[1] == 'u') { p->s += 2; uint32_t lo = hex(p, 4); return 0x10000 + ((v - 0xD800) << 10) + (lo & 0x3FF); }
        return v;
    }
    default: p->s--; return get_cp(&p->s, p->e);
    }
}
static int is_esc(char c) { char l = c | 32; return l == 'd' || l == 'w' || l == 's'; }

static struct rn *alt(struct rp *p);
static struct rn *klass(struct rp *p) {                     /* після '[' */
    struct bset *b = kmalloc(sizeof *b);
    int neg = 0;
    if (!b) { p->err = "out of memory"; return rn_new(p, R_EMPTY); }
    b->n = 0;
    if (p->s < p->e && *p->s == '^') { neg = 1; p->s++; }
    while (p->s < p->e && *p->s != ']') {
        uint32_t a, z;
        if (*p->s == '\\' && p->s + 1 < p->e) {
            p->s++;
            if (is_esc(*p->s)) { add_class(b, *p->s++); continue; }
            if (*p->s == 'b') { p->s++; a = 8; } else a = escape(p);
        } else a = get_cp(&p->s, p->e);
        z = a;
        if (p->e - p->s >= 2 && *p->s == '-' && p->s[1] != ']') {
            const char *back = p->s++;
            if (*p->s == '\\' && p->s + 1 < p->e) { p->s++; if (is_esc(*p->s)) { p->s = back; add(b, a, a); p->s++; add(b, '-', '-'); continue; } z = escape(p); }
            else z = get_cp(&p->s, p->e);
            if (z < a) p->err = "Range out of order in character class";
        }
        add(b, a, z);
    }
    if (p->s >= p->e) p->err = "Unterminated character class"; else p->s++;
    struct rn *n = set_node(p, b, neg);
    kfree(b);
    return n;
}
static struct rn *atom_(struct rp *p) {
    char c = *p->s;
    struct rn *n;
    if (c == '(') {
        p->s++;
        int look = 0, neg = 0, cap = 1;
        if (p->e - p->s >= 2 && *p->s == '?') {
            char q = p->s[1];
            if (q == ':') { cap = 0; p->s += 2; }
            else if (q == '=' || q == '!') { look = 1; neg = q == '!'; p->s += 2; }
            else if (q == '<' && p->e - p->s >= 3 && (p->s[2] == '=' || p->s[2] == '!')) { look = 2; neg = p->s[2] == '!'; p->s += 3; }
            else if (q == '<') {
                const char *a = p->s += 2;
                while (p->s < p->e && *p->s != '>') p->s++;
                if (p->x->nnames < 32) { p->x->names[p->x->nnames] = pool_strn(p->x->pool, a, (size_t)(p->s - a)); p->x->name_g[p->x->nnames++] = p->x->ngroups + 1; }
                if (p->s < p->e) p->s++;
            } else { p->err = "Invalid group"; return rn_new(p, R_EMPTY); }
        }
        if (look) { n = rn_new(p, look == 2 ? R_BEHIND : R_LOOK); n->neg = (uint8_t)neg; }
        else if (cap) { n = rn_new(p, R_GROUP); n->g = ++p->x->ngroups; if (n->g > 200) p->err = "Too many groups"; }
        else n = 0;
        struct rn *in = alt(p);
        if (p->s >= p->e || *p->s != ')') p->err = "Unterminated group"; else p->s++;
        if (!n) { n = rn_new(p, R_CAT); }
        n->a = in;
        return n;
    }
    if (c == '[') { p->s++; return klass(p); }
    if (c == '.') { p->s++; return rn_new(p, R_ANY); }
    if (c == '^') { p->s++; return rn_new(p, R_BOL); }
    if (c == '$') { p->s++; return rn_new(p, R_EOL); }
    if (c == '\\' && p->s + 1 < p->e) {
        c = *++p->s;
        if (is_esc(c)) { struct bset *b = kmalloc(sizeof *b); if (!b) { p->err = "out of memory"; return rn_new(p, R_EMPTY); } b->n = 0; add_class(b, c); p->s++; n = set_node(p, b, 0); kfree(b); return n; }
        if (c == 'b' || c == 'B') { p->s++; return rn_new(p, c == 'b' ? R_WORDB : R_NWORDB); }
        if (c >= '1' && c <= '9') { n = rn_new(p, R_BREF); while (p->s < p->e && *p->s >= '0' && *p->s <= '9' && n->g < 1000) n->g = n->g * 10 + *p->s++ - '0'; return n; }
        if (c == 'k' && p->s + 1 < p->e && p->s[1] == '<') {
            const char *a = p->s += 2;
            while (p->s < p->e && *p->s != '>') p->s++;
            n = rn_new(p, R_BREF); n->g = 1000;
            for (int i = 0; i < p->x->nnames; i++) if (strlen(p->x->names[i]) == (size_t)(p->s - a) && !memcmp(p->x->names[i], a, (size_t)(p->s - a))) n->g = p->x->name_g[i];
            if (p->s < p->e) p->s++;
            return n;
        }
        if (c == 'p' || c == 'P') {                          /* \p{L}: наближено - усе, крім ASCII-нелітер */
            struct bset *b = kmalloc(sizeof *b);
            if (!b) { p->err = "out of memory"; return rn_new(p, R_EMPTY); }
            b->n = 0;
            p->s++;
            int num = p->s + 1 < p->e && p->s[1] == 'N';
            while (p->s < p->e && *p->s != '}') p->s++;
            if (p->s < p->e) p->s++;
            if (num) add(b, '0', '9'); else { add(b, 'A', 'Z'); add(b, 'a', 'z'); add(b, 0xC0, 0x24F); add(b, 0x370, 0x1FFF); add(b, 0x3040, 0xD7FF); }
            n = set_node(p, b, c == 'P'); kfree(b);
            return n;
        }
        n = rn_new(p, R_CHAR); n->c = escape(p);
        return n;
    }
    if (c == '*' || c == '+' || c == '?') { p->err = "Nothing to repeat"; p->s++; return rn_new(p, R_EMPTY); }
    n = rn_new(p, R_CHAR); n->c = get_cp(&p->s, p->e);
    return n;
}
static struct rn *cat(struct rp *p) {
    struct rn *n = rn_new(p, R_CAT), **tail = &n->a;
    while (p->s < p->e && *p->s != '|' && *p->s != ')' && !p->err) {
        int g = p->x->ngroups + 1;
        struct rn *a = atom_(p);
        char c = p->s < p->e ? *p->s : 0;
        int mn = -1, mx = -1;
        if (c == '*') { mn = 0; mx = 1 << 30; p->s++; } else if (c == '+') { mn = 1; mx = 1 << 30; p->s++; } else if (c == '?') { mn = 0; mx = 1; p->s++; }
        else if (c == '{') {
            const char *q = p->s + 1; int v = 0, d = 0;
            for (; q < p->e && *q >= '0' && *q <= '9'; q++, d = 1) if (v < 100000) v = v * 10 + *q - '0';
            if (d) {
                int z = v;
                if (q < p->e && *q == ',') { q++; z = 1 << 30; if (q < p->e && *q >= '0' && *q <= '9') for (z = 0; q < p->e && *q >= '0' && *q <= '9'; q++) if (z < 100000) z = z * 10 + *q - '0'; }
                if (q < p->e && *q == '}') { mn = v; mx = z; p->s = q + 1; if (mx < mn) p->err = "Numbers out of order in {} quantifier"; }
            }
        }
        if (mn >= 0) {
            struct rn *r = rn_new(p, R_REP);
            r->a = a; r->min = mn; r->max = mx; r->g = g; r->g1 = p->x->ngroups;
            if (p->s < p->e && *p->s == '?') { r->lazy = 1; p->s++; }
            a = r;
        }
        *tail = a; tail = &a->next;
    }
    return n;
}
static struct rn *alt(struct rp *p) {
    if (++p->depth > 60) { p->err = "Regular expression too complex"; p->depth--; p->s = p->e; return rn_new(p, R_EMPTY); }
    struct rn *first = cat(p);
    if (p->s < p->e && *p->s == '|') {
        struct rn *n = rn_new(p, R_ALT), **tail = &first->next;
        n->a = first;
        while (p->s < p->e && *p->s == '|') { p->s++; struct rn *q = cat(p); *tail = q; tail = &q->next; }
        first = n;
    }
    p->depth--;
    return first;
}
struct rx *rx_compile(struct js *j, const char *s, uint32_t n, const char *flags, const char **err) {
    struct rx *x = pool_alloc(&j->pool, sizeof *x);
    struct rp p = { j, x, s, s + n, 0, 0 };
    x->pool = &j->pool;                                     /* дерева однакових літералів спільні (кеш у jslib), тож живуть до закриття сторінки */
    ks_cpy(x->flags, flags, sizeof x->flags);
    x->icase = rx_flag(x, 'i'); x->multi = rx_flag(x, 'm'); x->dotall = rx_flag(x, 's');
    x->root = alt(&p);
    if (!p.err && p.s < p.e) p.err = "Unmatched ')'";
    *err = p.err;
    return p.err ? 0 : x;
}
void rx_free(struct js *j, struct rx *r) { (void)j; (void)r; }
int rx_groups(const struct rx *r) { return r->ngroups; }
const char *rx_name(const struct rx *r, int g) { for (int i = 0; i < r->nnames; i++) if (r->name_g[i] == g) return r->names[i]; return 0; }
int rx_flag(const struct rx *r, char f) { for (const char *s = r->flags; *s; s++) if (*s == f) return 1; return 0; }

/* ================= пошук ================= */
/* Продовження: що ще має збігтися після поточного вузла. Живе на стеку C */
struct cont { const struct rn *n; const struct cont *up; int kind, cnt; const char *at; };      /* kind: 0 - список вузлів n, 1 - кінець групи, 2 - ще раз REP */
struct mx { struct js *j; const struct rx *x; const char *b, *e; int *cap; int steps; };
static int go(struct mx *m, const struct rn *n, const char *s, const struct cont *k);

static int resume(struct mx *m, const char *s, const struct cont *k) {
    if (!k) { m->cap[1] = (int)(s - m->b); return 1; }
    if (k->kind == 0) return go(m, k->n, s, k->up);
    if (k->kind == 1) {
        int *c = &m->cap[k->n->g * 2], o0 = c[0], o1 = c[1];
        c[0] = (int)(k->at - m->b); c[1] = (int)(s - m->b);
        if (resume(m, s, k->up)) return 1;
        c[0] = o0; c[1] = o1;
        return 0;
    }
    const struct rn *r = k->n;                               /* повторення */
    if (k->at == s && k->cnt > r->min) return 0;             /* порожня ітерація нічого не дасть */
    struct cont again = { r, k->up, 2, k->cnt + 1, s };
    if (k->cnt < r->min) return go(m, r->a, s, &again);
    if (r->lazy) return resume(m, s, k->up) || (k->cnt < r->max && go(m, r->a, s, &again));
    return (k->cnt < r->max && go(m, r->a, s, &again)) || resume(m, s, k->up);
}
static int one(const struct mx *m, const struct rn *n, uint32_t c) {      /* вузол, що з'їдає рівно один символ */
    if (n->op == R_ANY) return m->x->dotall || (c != '\n' && c != '\r');
    if (n->op == R_CHAR) return c == n->c || (m->x->icase && fold(c) == fold(n->c));
    int hit = 0;
    for (int i = 0; i < n->nr && !hit; i++) hit = c >= n->r[i].a && c <= n->r[i].b;
    if (!hit && m->x->icase) {
        uint32_t f = fold(c), u = c >= 'a' && c <= 'z' ? c - 32 : c >= 0x430 && c <= 0x44F ? c - 32 : c;
        for (int i = 0; i < n->nr && !hit; i++) hit = (f >= n->r[i].a && f <= n->r[i].b) || (u >= n->r[i].a && u <= n->r[i].b);
    }
    return hit != n->neg;
}
/* Перевірка наперед чи назад. Окремою функцією: її великий масив не має займати стек у кожному виклику go() */
__attribute__((noinline)) static int look(struct mx *m, const struct rn *n, const char *s) {
    int save[404], nc = (m->x->ngroups + 1) * 2, ok = 0;
    memcpy(save, m->cap, (size_t)nc * sizeof(int));
    if (n->op == R_LOOK) ok = go(m, n->a, s, 0);
    else for (const char *t = s; !ok && t >= m->b; t--) {      /* назад: шукаємо початок, з якого вираз закінчується саме тут */
        const char *oe = m->e;
        if (t < m->e && ((uint8_t)*t & 0xC0) == 0x80) continue;
        m->e = s; ok = go(m, n->a, t, 0) && m->cap[1] == (int)(s - m->b); m->e = oe;
        if (m->steps < 0) return 0;
    }
    int end = save[1];
    if (!ok || n->neg) memcpy(m->cap, save, (size_t)nc * sizeof(int));
    m->cap[1] = end;
    return ok != n->neg;
}
static int go(struct mx *m, const struct rn *n, const char *s, const struct cont *k) {      /* n - вузол разом із наступними (next) */
    if (--m->steps < 0 || (uintptr_t)__builtin_frame_address(0) < m->j->stack_lim) { m->steps = -1; return 0; }
    for (; n; n = n->next) {
        switch (n->op) {
        case R_CHAR: case R_ANY: case R_SET: { if (s >= m->e) return 0; const char *t = s; if (!one(m, n, get_cp(&t, m->e))) return 0; s = t; continue; }
        case R_EMPTY: continue;
        case R_BOL: if (s != m->b && !(m->x->multi && s[-1] == '\n')) return 0; continue;
        case R_EOL: if (s != m->e && !(m->x->multi && *s == '\n')) return 0; continue;
        case R_WORDB: case R_NWORDB: { int a = s > m->b && is_word((uint8_t)s[-1]), b = s < m->e && is_word((uint8_t)*s); if ((a != b) != (n->op == R_WORDB)) return 0; continue; }
        case R_BREF: {
            if (n->g > m->x->ngroups || m->cap[n->g * 2] < 0) continue;
            const char *t = m->b + m->cap[n->g * 2], *te = m->b + m->cap[n->g * 2 + 1];
            while (t < te) { if (s >= m->e) return 0; uint32_t a = get_cp(&t, te), b = get_cp(&s, m->e); if (a != b && !(m->x->icase && fold(a) == fold(b))) return 0; }
            continue;
        }
        case R_LOOK: case R_BEHIND: if (!look(m, n, s)) return 0; continue;
        case R_CAT: { struct cont c = { n->next, k, 0, 0, 0 }; return go(m, n->a, s, n->next ? &c : k); }
        case R_GROUP: { struct cont c = { n->next, k, 0, 0, 0 }, g = { n, n->next ? &c : k, 1, 0, s }; return go(m, n->a, s, &g); }
        case R_ALT: {
            struct cont c = { n->next, k, 0, 0, 0 };
            const struct cont *q = n->next ? &c : k;
            for (const struct rn *a = n->a; a; a = a->next) if (go(m, a->a, s, q)) return 1; else if (m->steps < 0) return 0;      /* a - R_CAT: його дітей */
            return 0;
        }
        case R_REP: {
            const struct rn *a = n->a;
            struct cont c = { n->next, k, 0, 0, 0 };
            const struct cont *q = n->next ? &c : k;
            if (a->op <= R_SET) {                            /* простий символ повторюємо циклом, без рекурсії */
                int cnt = 0; const char *t = s;
                while (cnt < n->min) { if (t >= m->e || !one(m, a, get_cp(&t, m->e))) return 0; cnt++; }
                if (n->lazy) for (;;) { if (resume(m, t, q)) return 1; if (m->steps < 0 || cnt++ >= n->max || t >= m->e || !one(m, a, get_cp(&t, m->e))) return 0; }
                const char *lo = t;
                while (cnt < n->max && t < m->e) { const char *u = t; if (!one(m, a, get_cp(&u, m->e))) break; t = u; cnt++; }
                for (;;) {
                    if (resume(m, t, q)) return 1;
                    if (t <= lo || --m->steps < 0) return 0;
                    do t--; while (t > lo && ((uint8_t)*t & 0xC0) == 0x80);
                }
            }
            struct cont r = { n, q, 2, 0, 0 };
            return resume(m, s, &r);
        }
        default: return 0;
        }
    }
    return resume(m, s, k);
}
int rx_exec(struct js *j, const struct rx *x, const char *s, uint32_t n, uint32_t at, int *cap) {
    struct mx m = { j, x, s, s + n, cap, 3000000 };
    int sticky = rx_flag(x, 'y');
    for (const char *t = s + at; t <= m.e; t++) {
        if (t > s && t < m.e && ((uint8_t)*t & 0xC0) == 0x80) continue;
        for (int i = 0; i < (x->ngroups + 1) * 2; i++) cap[i] = -1;
        cap[0] = (int)(t - s);
        if (go(&m, x->root, t, 0)) return 1;
        if (m.steps < 0) { throw_err(j, ERR_RANGE, "Regular expression too complex", 0); return 0; }
        if (sticky) return 0;
    }
    return 0;
}
