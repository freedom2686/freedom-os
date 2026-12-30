/* Рушій JavaScript: купа зі збирачем сміття, значення, об'єкти і виконання обходом дерева.
 * Збирач - mark & sweep. Корені - глобальні об'єкти, дерево сторінки і стеки C (їх переглядаємо консервативно:
 * будь-яке число, схоже на адресу об'єкта, його втримує). Тому код нижче вільно тримає вказівники в локальних
 * змінних, але НЕ повинен ховати єдиний вказівник на об'єкт у пам'яті пулу.
 * Генератори і async-функції виконуються на власних стеках (coro). */
#include "jsint.h"
#include "dom.h"

#define CO_STACK (192u * 1024)
#define CO_MAX   128
#define NOSAN __attribute__((no_sanitize("address", "undefined"), noinline))

/* ================= перемикання стеків ================= */
__asm__(".text\n.globl js_switch\njs_switch:\n"            /* js_switch(void **save, void *to) */
        "    push %rbp\n    push %rbx\n    push %r12\n    push %r13\n    push %r14\n    push %r15\n"
        "    mov %rsp, (%rdi)\n    mov %rsi, %rsp\n"
        "    pop %r15\n    pop %r14\n    pop %r13\n    pop %r12\n    pop %rbx\n    pop %rbp\n    ret\n");
void js_switch(void **save, void *to);

/* ================= збирач сміття ================= */
static int cls_of(size_t n) { return n <= 512 ? (int)((n + 31) / 32) : 0; }

static void obj_free(struct js *j, struct gch *g) {
    struct pool *p = &j->pool;
    j->live -= g->size; j->nobj--;
    if (g->kind == K_STR) { struct jstr *s = (struct jstr *)g; if (s->s && s->s != s->u.in) { pool_free(p, s->s, s->len + 1u); j->live -= s->len; } return; }
    if (g->kind != K_OBJ) return;
    struct jobj *o = (struct jobj *)g;
    pool_free(p, o->p, o->cp * sizeof *o->p);
    pool_free(p, o->idx, o->nidx * sizeof *o->idx);
    j->live -= o->cp * sizeof *o->p;
    switch (g->cls) {
    case C_ARR: pool_free(p, o->u.a.v, o->u.a.cap * sizeof(jv)); j->live -= o->u.a.cap * sizeof(jv); break;
    case C_MAP: pool_free(p, o->u.m.e, o->u.m.cap * sizeof *o->u.m.e); pool_free(p, o->u.m.h, o->u.m.nh * sizeof *o->u.m.h); j->live -= o->u.m.cap * sizeof *o->u.m.e; break;
    case C_REGEX: rx_free(j, o->u.r.rx); break;
    case C_NODE: if (o->u.node && o->u.node->js == o) o->u.node->js = 0; break;
    case C_GEN: {
        struct coro *c = o->u.co, **q = &j->coros;
        if (!c) break;
        while (*q && *q != c) q = &(*q)->next;
        if (*q) *q = c->next;
        kfree(c->stack); pool_free(p, c, sizeof *c); j->ncoro--;
        break;
    }
    default: break;
    }
}
void *gc_alloc(struct js *j, int kind, size_t n) {
    int c = cls_of(n);
#ifdef GC_STRESS                                            /* для налагодження: збирати сміття раз на GC_STRESS виділень */
    static int cnt;
    if (++cnt % GC_STRESS == 0 && !j->gc_off) gc_run(j);
#endif
    if (j->live > j->next_gc && !j->gc_off) gc_run(j);
    if (!c || !j->fl[c]) {
        size_t cell = c ? (size_t)c * 32 : n, bs = c ? GC_BLOCK : n + sizeof(struct gblk) + 16;
        struct gblk *b = pool_alloc(&j->pool, bs);
        b->csz = (uint32_t)cell; b->n = c ? (uint32_t)((GC_BLOCK - sizeof *b - 16) / cell) : 1;
        b->next = j->blk[c]; j->blk[c] = b;
        uint8_t *m = (uint8_t *)(b + 1);
        for (uint32_t i = b->n; i--;) { struct gch *g = (struct gch *)(m + i * cell); *(void **)(g + 1) = j->fl[c]; j->fl[c] = g; }
    }
    struct gch *g = j->fl[c];
    j->fl[c] = *(void **)(g + 1);
    memset(g, 0, n);
    g->kind = (uint8_t)kind; g->size = (uint32_t)n;
    j->live += n; j->nobj++;
    return g;
}

struct marker { struct js *j; struct gch **st; uint32_t n, cap; struct gblk **b; uint32_t nb; };

static void mark(struct marker *m, void *p) {
    struct gch *g = p;
    if (!g || g->mark) return;
    g->mark = 1;
    if (m->n < m->cap) m->st[m->n++] = g;
}
static void mark_v(struct marker *m, jv v) { if (v.t >= V_STR && v.t <= V_OBJ) mark(m, v.v.o); }
/* Адреса десь усередині живого об'єкта? */
NOSAN static void mark_word(struct marker *m, uintptr_t w) {
    uint32_t lo = 0, hi = m->nb;
    while (lo < hi) { uint32_t k = (lo + hi) / 2; if ((uintptr_t)m->b[k] <= w) lo = k + 1; else hi = k; }
    if (!lo) return;
    struct gblk *b = m->b[lo - 1];
    uintptr_t a = (uintptr_t)(b + 1);
    if (w < a || w >= a + (uintptr_t)b->n * b->csz) return;
    struct gch *g = (struct gch *)(a + (w - a) / b->csz * b->csz);
    if (g->kind != K_FREE) mark(m, g);
}
NOSAN static void mark_stack(struct marker *m, uintptr_t lo, uintptr_t hi) {
    for (lo = (lo + 7) & ~(uintptr_t)7; lo + 8 <= hi; lo += 8) mark_word(m, *(uintptr_t *)lo);
}
static void mark_tree(struct marker *m, struct node *root) {
    for (struct node *n = root; n; n = dom_next(n, root)) if (n->js) mark(m, n->js);
}
static void mark_children(struct marker *m, struct gch *g) {
    if (g->kind == K_STR) { struct jstr *s = (struct jstr *)g; if (!s->s) { mark(m, s->u.r.a); mark(m, s->u.r.b); } return; }
    if (g->kind == K_ENV) { struct env *e = (struct env *)g; mark(m, e->up); for (uint32_t i = 0; i < (g->size - sizeof *e) / sizeof(jv); i++) mark_v(m, e->v[i]); return; }
    struct jobj *o = (struct jobj *)g;
    mark(m, o->proto);
    for (uint32_t i = 0; i < o->np; i++) { mark(m, o->p[i].k); mark_v(m, o->p[i].v); }
    switch (g->cls) {
    case C_ARR: for (uint32_t i = 0; i < o->u.a.n; i++) mark_v(m, o->u.a.v[i]); break;
    case C_FUNC: mark(m, o->u.f.env); mark_v(m, o->u.f.self); mark(m, o->u.f.home); break;
    case C_BOUND: case C_PROXY: mark_v(m, o->u.b.fn); mark_v(m, o->u.b.self); mark(m, o->u.b.args); break;
    case C_MAP: for (uint32_t i = 0; i < o->u.m.n; i++) { mark_v(m, o->u.m.e[i].k); mark_v(m, o->u.m.e[i].v); } break;
    case C_REGEX: mark(m, o->u.r.src); mark(m, o->u.r.flags); break;
    case C_BOX: mark_v(m, o->u.box); break;
    case C_NODE: if (o->u.node) {                            /* від'єднане дерево живе, поки живе хоч одна обгортка */
        struct node *t = o->u.node;
        while (t->parent) t = t->parent;
        if (t != m->j->d->root && !t->mark) { t->mark = 1; mark_tree(m, t); }
        break;
    }
    /* fallthrough */
    case C_GEN: if (g->cls == C_GEN && o->u.co) {
        struct coro *c = o->u.co;
        mark_v(m, c->fr.self); mark(m, c->fr.fn); mark(m, c->fr.newt); mark(m, c->fr.env); mark(m, c->args); mark_v(m, c->in); mark_v(m, c->out);
        if (c->state == 1) mark_stack(m, (uintptr_t)c->sp, (uintptr_t)c->stack + CO_STACK);
        break;
    }
    /* fallthrough */
    default: break;
    }
}
NOSAN void gc_run(struct js *j) {
    struct marker m;
    uintptr_t regs[8];
    memset(&m, 0, sizeof m);
    __asm__ volatile("mov %%rbx, 0(%0)\n mov %%rbp, 8(%0)\n mov %%r12, 16(%0)\n mov %%r13, 24(%0)\n mov %%r14, 32(%0)\n mov %%r15, 40(%0)" : : "r"(regs) : "memory");
    m.j = j;
    for (int c = 0; c < GC_CLASSES; c++) for (struct gblk *b = j->blk[c]; b; b = b->next) m.nb++;
    m.cap = (uint32_t)j->nobj + 16;
    m.st = kmalloc((uint32_t)(m.cap * sizeof *m.st)); m.b = kmalloc((uint32_t)(m.nb * sizeof *m.b + 8));
    if (!m.st || !m.b) { kfree(m.st); kfree(m.b); j->next_gc = j->live + j->live / 2; return; }      /* не цього разу */
    uint32_t k = 0;
    for (int c = 0; c < GC_CLASSES; c++) for (struct gblk *b = j->blk[c]; b; b = b->next) m.b[k++] = b;
    for (uint32_t gap = m.nb / 2; gap; gap /= 2) for (uint32_t i = gap; i < m.nb; i++) {      /* за адресами - для двійкового пошуку */
        struct gblk *t = m.b[i]; uint32_t q = i;
        for (; q >= gap && m.b[q - gap] > t; q -= gap) m.b[q] = m.b[q - gap];
        m.b[q] = t;
    }
    for (struct node *n = j->d->all; n; n = n->allnext) n->mark = 0;

    void *roots[] = { j->global, j->ob_p, j->fn_p, j->arr_p, j->str_p, j->num_p, j->bool_p, j->sym_p, j->err_p, j->rx_p, j->map_p, j->set_p, j->gen_p, j->iter_p, j->node_p, j->priv };
    for (uint32_t i = 0; i < sizeof roots / sizeof roots[0]; i++) mark(&m, roots[i]);
    for (int i = 0; i < 6; i++) mark(&m, j->errs[i]);
    for (int i = 0; i < 4; i++) mark(&m, j->np[i]);
    mark_v(&m, j->exc); mark_v(&m, j->ret);
    for (int i = 0; i < 128; i++) mark(&m, j->ch[i]);
    for (uint32_t i = 0; i < j->ctab; i++) for (struct jstr *s = j->tab[i]; s; s = s->hnext) if (s->pinned) mark(&m, s);
    mark_tree(&m, j->d->root);
    mark_stack(&m, (uintptr_t)regs, (uintptr_t)(regs + 6));
    uintptr_t here = (uintptr_t)__builtin_frame_address(0);
    for (struct coro *c = j->co; c; c = c->up) {             /* зараз на стеку генератора: переглянути і тих, хто його чекає */
        mark(&m, c->obj);
        mark_stack(&m, here, (uintptr_t)c->stack + CO_STACK);
        here = (uintptr_t)c->back;
    }
    mark_stack(&m, here, j->stack_hi);
    while (m.n) mark_children(&m, m.st[--m.n]);

    /* від'єднані дерева, на які ніхто не посилається */
    for (struct node *n = j->d->all, *nx; n; n = nx) {
        nx = n->allnext;
        if (n->parent || n->mark || n == j->d->root) continue;
        for (struct node *q = n; q; q = dom_next(q, n)) if (q->js) { ((struct jobj *)q->js)->u.node = 0; q->js = 0; }
        while (nx && dom_contains(n, nx)) nx = nx->allnext;
        dom_free_tree(j->d, n);
    }
    for (uint32_t i = 0; i < j->ctab; i++) for (struct jstr **q = &j->tab[i]; *q;) if (!(*q)->g.mark) { *q = (*q)->hnext; j->ntab--; } else q = &(*q)->hnext;
    for (int c = 0; c < GC_CLASSES; c++) for (struct gblk **pb = &j->blk[c], *b; (b = *pb);) {
        uint8_t *a = (uint8_t *)(b + 1);
        int dead = 0;
        for (uint32_t i = 0; i < b->n; i++) {
            struct gch *g = (struct gch *)(a + (size_t)i * b->csz);
            if (g->mark) { g->mark = 0; continue; }
            if (g->kind == K_FREE) continue;
            obj_free(j, g);
            g->kind = K_FREE;
#ifdef GC_STRESS
            memset(g + 1, 0xDD, b->csz - sizeof *g);
#endif
            if (!c) dead = 1; else { *(void **)(g + 1) = j->fl[c]; j->fl[c] = g; }
        }
        if (dead) { *pb = b->next; pool_free(&j->pool, b, b->csz + sizeof *b + 16); } else pb = &b->next;
    }
    kfree(m.st); kfree(m.b);
    j->next_gc = j->live * 2 > 4u * 1024 * 1024 ? j->live * 2 : 4u * 1024 * 1024;
}

/* ================= рядки ================= */
static void str_meta(struct jstr *s) {                      /* довжина в символах: астральні рахуємо за один */
    uint32_t c = 0;
    for (uint32_t i = 0; i < s->len; i++) if (((uint8_t)s->s[i] & 0xC0) != 0x80) c++;
    s->chars = c;
}
static struct jstr *str_raw(struct js *j, size_t n) {
    if (n > 64u * 1024 * 1024) { throw_err(j, ERR_RANGE, "Invalid string length", 0); n = 0; }
    struct jstr *s = gc_alloc(j, K_STR, sizeof *s);
    if (n < sizeof s->u.in) s->s = s->u.in;
    else { s->s = pool_alloc(&j->pool, n + 1); j->live += n; }
    s->len = (uint32_t)n;
    return s;
}
struct jstr *str_new(struct js *j, const char *p, size_t n) {
    struct jstr *s = str_raw(j, n);
    memcpy(s->s, p, s->len);
    str_meta(s);
    return s;
}
struct jstr *str_z(struct js *j, const char *s) { return str_new(j, s, strlen(s)); }
const char *str_c(struct js *j, struct jstr *s) {
    if (s->s) return s->s;
    char *b = pool_alloc(&j->pool, s->len + 1u);             /* розплутати мотузку справа наліво власним стеком */
    uint32_t w = s->len, n = 0, cap = 64;
    struct jstr *loc[64], **st = loc;
    st[n++] = s;
    while (n) {
        struct jstr *q = st[--n];
        if (q->s) { w -= q->len; memcpy(b + w, q->s, q->len); continue; }
        if (n + 2 > cap) {
            struct jstr **ns = pool_alloc(&j->pool, cap * 2 * sizeof *ns);
            memcpy(ns, st, n * sizeof *ns);
            if (st != loc) pool_free(&j->pool, st, cap * sizeof *ns);
            st = ns; cap *= 2;
        }
        st[n++] = q->u.r.a; st[n++] = q->u.r.b;
    }
    if (st != loc) pool_free(&j->pool, st, cap * sizeof *st);
    s->s = b; j->live += s->len;
    return b;
}
struct jstr *str_cat(struct js *j, struct jstr *a, struct jstr *b) {
    if (!a->len) return b;
    if (!b->len) return a;
    size_t n = (size_t)a->len + b->len;
    if (n < 64) {
        const char *x = str_c(j, a), *y = str_c(j, b);
        struct jstr *s = str_raw(j, n);
        memcpy(s->s, x, a->len); memcpy(s->s + a->len, y, b->len);
        s->chars = a->chars + b->chars;
        return s;
    }
    if (n > 64u * 1024 * 1024) { throw_err(j, ERR_RANGE, "Invalid string length", 0); return a; }
    struct jstr *s = gc_alloc(j, K_STR, sizeof *s);
    s->len = (uint32_t)n; s->chars = a->chars + b->chars; s->u.r.a = a; s->u.r.b = b;
    return s;
}
struct jstr *intern(struct js *j, struct jstr *s) {
    if (s->interned) return s;
    const char *c = str_c(j, s);
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < s->len; i++) h = (h ^ (uint8_t)c[i]) * 16777619u;
    h ^= h >> 15;
    if (j->ntab >= j->ctab) {
        uint32_t nc = j->ctab ? j->ctab * 2 : 1024;
        struct jstr **t = pool_alloc(&j->pool, nc * sizeof *t);
        for (uint32_t i = 0; i < j->ctab; i++) for (struct jstr *q = j->tab[i], *n; q; q = n) { n = q->hnext; q->hnext = t[q->hash & (nc - 1)]; t[q->hash & (nc - 1)] = q; }
        pool_free(&j->pool, j->tab, j->ctab * sizeof *t);
        j->tab = t; j->ctab = nc;
    }
    for (struct jstr *q = j->tab[h & (j->ctab - 1)]; q; q = q->hnext) if (q->hash == h && q->len == s->len && !memcmp(q->s, c, s->len)) return q;
    s->hash = h; s->interned = 1; s->hnext = j->tab[h & (j->ctab - 1)]; j->tab[h & (j->ctab - 1)] = s; j->ntab++;
    return s;
}
struct jstr *atom(struct js *j, const char *s) { struct jstr *a = intern(j, str_z(j, s)); a->pinned = 1; return a; }

/* ================= об'єкти ================= */
struct jobj *obj_new(struct js *j, int cls, struct jobj *proto) {
    struct jobj *o = gc_alloc(j, K_OBJ, sizeof *o);
    o->g.cls = (uint8_t)cls; o->proto = proto;
    return o;
}
struct jobj *arr_new(struct js *j, uint32_t n) {
    struct jobj *o = obj_new(j, C_ARR, j->arr_p);
    if (n) { o->u.a.v = pool_alloc(&j->pool, n * sizeof(jv)); o->u.a.cap = n; j->live += n * sizeof(jv); }
    return o;
}
static void arr_room(struct js *j, struct jobj *a, uint32_t need) {
    if (need <= a->u.a.cap) return;
    uint32_t c = a->u.a.cap ? a->u.a.cap * 2 : 8;
    while (c < need) c *= 2;
    jv *v = pool_alloc(&j->pool, (size_t)c * sizeof(jv));
    memcpy(v, a->u.a.v, a->u.a.n * sizeof(jv));
    pool_free(&j->pool, a->u.a.v, a->u.a.cap * sizeof(jv));
    j->live += (c - a->u.a.cap) * sizeof(jv);
    a->u.a.v = v; a->u.a.cap = c;
}
void arr_push(struct js *j, struct jobj *a, jv v) { arr_room(j, a, a->u.a.n + 1); a->u.a.v[a->u.a.n++] = v; }
static int arr_len(struct js *j, struct jobj *a, double d) {      /* присвоєння length */
    if (d < 0 || d > 50000000 || d != (double)(uint32_t)d) { throw_err(j, ERR_RANGE, "Invalid array length", 0); return 0; }
    uint32_t n = (uint32_t)d;
    if (n > a->u.a.n) { arr_room(j, a, n); for (uint32_t i = a->u.a.n; i < n; i++) a->u.a.v[i] = (jv){ V_HOLE, { .u = 0 } }; }
    a->u.a.n = n;
    return 1;
}
static uint32_t slot_of(const struct jstr *k, uint32_t mask) { return (uint32_t)(((uintptr_t)k >> 5) ^ ((uintptr_t)k >> 14)) & mask; }
static void reindex(struct js *j, struct jobj *o, uint32_t n) {
    if (n != o->nidx) { pool_free(&j->pool, o->idx, o->nidx * sizeof *o->idx); o->idx = 0; o->nidx = 0; o->idx = pool_alloc(&j->pool, n * sizeof *o->idx); o->nidx = n; }
    else memset(o->idx, 0, n * sizeof *o->idx);
    for (uint32_t i = 0; i < o->np; i++) { uint32_t s = slot_of(o->p[i].k, n - 1); while (o->idx[s]) s = (s + 1) & (n - 1); o->idx[s] = (uint16_t)(i + 1); }
}
struct prop *prop_find(struct jobj *o, struct jstr *k) {
    if (o->nidx) {
        for (uint32_t s = slot_of(k, o->nidx - 1); o->idx[s]; s = (s + 1) & (o->nidx - 1)) if (o->p[o->idx[s] - 1].k == k) return &o->p[o->idx[s] - 1];
        return 0;
    }
    for (uint32_t i = 0; i < o->np; i++) if (o->p[i].k == k) return &o->p[i];
    return 0;
}
static struct prop *prop_add(struct js *j, struct jobj *o, struct jstr *k) {
    if (o->np == o->cp) {
        uint32_t c = o->cp ? o->cp * 2 : 4;
        struct prop *p = pool_alloc(&j->pool, c * sizeof *p);
        memcpy(p, o->p, o->np * sizeof *p);
        pool_free(&j->pool, o->p, o->cp * sizeof *p);
        j->live += (c - o->cp) * sizeof *p;
        o->p = p; o->cp = c;
    }
    if (o->np >= 65000) { throw_err(j, ERR_RANGE, "Too many properties", 0); return 0; }
    struct prop *p = &o->p[o->np++];
    memset(p, 0, sizeof *p);
    p->k = k;
    if (o->np > 8) {
        if (o->np * 2 > o->nidx) reindex(j, o, o->nidx ? o->nidx * 2 : 32);
        else { uint32_t s = slot_of(k, o->nidx - 1); while (o->idx[s]) s = (s + 1) & (o->nidx - 1); o->idx[s] = (uint16_t)o->np; }
    }
    return p;
}
void prop_def(struct js *j, struct jobj *o, struct jstr *k, jv v, int fl) {
    struct prop *p = prop_find(o, k);
    if (!p) p = prop_add(j, o, k);
    if (p) { p->v = v; p->fl = (uint8_t)fl; }
}
void acc_def(struct js *j, struct jobj *o, struct jstr *k, jv get, jv set, int fl) {
    struct prop *p = prop_find(o, k);
    struct jobj *a = p && (p->fl & P_ACC) ? p->v.v.o : 0;
    if (!a) { a = arr_new(j, 2); a->u.a.n = 2; prop_def(j, o, k, jobjv(a), fl | P_ACC); }
    if (get.t != V_HOLE) a->u.a.v[0] = get;
    if (set.t != V_HOLE) a->u.a.v[1] = set;
}
int prop_del(struct js *j, struct jobj *o, struct jstr *k) {
    struct prop *p = prop_find(o, k);
    if (!p) return 1;
    if (!(p->fl & P_CONF) || (o->g.fl & O_FROZEN)) return 0;
    uint32_t i = (uint32_t)(p - o->p);
    memmove(p, p + 1, (o->np - i - 1) * sizeof *p);
    o->np--;
    if (o->nidx) reindex(j, o, o->nidx);
    return 1;
}
static int deep(struct js *j);
/* ---- Proxy ---- */
static inline jv keyv(struct jstr *k) { return (jv){ k->interned ? V_STR : V_SYM, { .s = k } }; }
jv px_trap(struct js *j, struct jobj *o, const char *name) {
    if (j->thrown || deep(j)) return UNDEF;
    if (o->u.b.self.t != V_OBJ) return throw_err(j, ERR_TYPE, "Cannot use a proxy that has been revoked", 0);
    jv t = get_k(j, o->u.b.self, atom(j, name));
    return callable(t) ? t : UNDEF;
}
static jv px_call(struct js *j, struct jobj *o, jv trap, struct jstr *k, jv a, jv b) { jv v[4] = { o->u.b.fn, keyv(k), a, b }; return call(j, trap, o->u.b.self, 4, v); }
int del_key(struct js *j, struct jobj *o, struct jstr *k) {
    uint32_t i;
    if (o->g.cls == C_PROXY) { jv t = px_trap(j, o, "deleteProperty"); if (j->thrown) return 0; return t.t == V_OBJ ? truthy(px_call(j, o, t, k, UNDEF, UNDEF)) : del_key(j, o->u.b.fn.v.o, k); }
    if (o->g.cls == C_ARR && arr_index(k, &i)) { if (i < o->u.a.n) o->u.a.v[i].t = V_HOLE; return 1; }
    return prop_del(j, o, k);
}
struct jobj *proto_get(struct js *j, struct jobj *o) {
    while (o->g.cls == C_PROXY) {
        jv t = px_trap(j, o, "getPrototypeOf");
        if (j->thrown) return 0;
        if (t.t == V_OBJ) { jv r = call(j, t, o->u.b.self, 1, &o->u.b.fn); return r.t == V_OBJ ? r.v.o : 0; }
        o = o->u.b.fn.v.o;
    }
    return o->proto;
}
int arr_index(const struct jstr *k, uint32_t *i) {
    if (!k->s || !k->len || k->len > 9 || k->s[0] < '0' || k->s[0] > '9' || (k->s[0] == '0' && k->len > 1)) return 0;
    uint32_t v = 0;
    for (uint32_t n = 0; n < k->len; n++) { if (k->s[n] < '0' || k->s[n] > '9') return 0; v = v * 10 + (uint32_t)(k->s[n] - '0'); }
    *i = v;
    return 1;
}
struct jstr *to_key(struct js *j, jv k) {
    if (k.t == V_SYM) return k.v.s;
    if (k.t == V_OBJ) { k = to_prim(j, k, 1); if (k.t == V_SYM) return k.v.s; }
    return intern(j, to_str(j, k));
}
static struct jobj *proto_of(struct js *j, jv v) {
    switch (v.t) {
    case V_OBJ: return v.v.o;
    case V_STR: return j->str_p;
    case V_NUM: return j->num_p;
    case V_BOOL: return j->bool_p;
    case V_SYM: return j->sym_p;
    default: return 0;
    }
}
static jv utf8_at(struct js *j, struct jstr *s, uint32_t i) {      /* i-й символ */
    const char *c = str_c(j, s);
    if (i >= s->chars) return UNDEF;
    uint32_t b = i;
    if (s->chars != s->len) for (b = 0; i; i--) { b++; while (((uint8_t)c[b] & 0xC0) == 0x80) b++; }
    uint32_t e = b + 1;
    while (e < s->len && ((uint8_t)c[e] & 0xC0) == 0x80) e++;
    if (e == b + 1 && !((uint8_t)c[b] & 0x80)) return jstrv(j->ch[(uint8_t)c[b]]);
    return jstrv(str_new(j, c + b, e - b));
}
static jv lookup(struct js *j, struct jobj *o, struct jstr *k, jv self) {
    for (; o; o = o->proto) {
        if (o->g.cls == C_PROXY) {
            jv t = px_trap(j, o, "get");
            if (j->thrown) return UNDEF;
            return t.t == V_OBJ ? px_call(j, o, t, k, self, UNDEF) : lookup(j, o->u.b.fn.v.o, k, self);
        }
        struct prop *p = prop_find(o, k);
        if (p) { if (!(p->fl & P_ACC)) return p->v; jv g = p->v.v.o->u.a.v[0]; return g.t == V_OBJ ? call(j, g, self, 0, 0) : UNDEF; }
        uint32_t i;
        if (o->g.cls == C_ARR) {
            if (k == j->k_length) return jnum(o->u.a.n);
            if (arr_index(k, &i) && i < o->u.a.n && o->u.a.v[i].t != V_HOLE) return o->u.a.v[i];
        }
    }
    return UNDEF;
}
jv get_on(struct js *j, struct jobj *o, struct jstr *k, jv self) { return lookup(j, o, k, self); }
jv get_k(struct js *j, jv o, struct jstr *k) {
    struct jobj *p = proto_of(j, o);
    if (!p) {
        if (!j->thrown) { ks_cpy(j->tmp, o.t == V_NULL ? "Cannot read properties of null (reading '" : "Cannot read properties of undefined (reading '", 200); ks_cat(j->tmp, k->s, 200); ks_cat(j->tmp, "')", 206); throw_err(j, ERR_TYPE, j->tmp, 0); }
        return UNDEF;
    }
    if (o.t == V_STR) { uint32_t i; if (k == j->k_length) return jnum(o.v.s->chars); if (arr_index(k, &i) && i < o.v.s->chars) return utf8_at(j, o.v.s, i); }
    return lookup(j, p, k, o);
}
jv get_v(struct js *j, jv o, jv k) {
    if (k.t == V_NUM && k.v.n >= 0 && k.v.n < 4e9 && k.v.n == (double)(uint32_t)k.v.n) {
        uint32_t i = (uint32_t)k.v.n;
        if (is_cls(o, C_ARR) && i < o.v.o->u.a.n && o.v.o->u.a.v[i].t != V_HOLE) return o.v.o->u.a.v[i];
        if (o.t == V_STR && i < o.v.s->chars) return utf8_at(j, o.v.s, i);
    }
    if (is_nullish(o)) { struct jstr *s = k.t == V_SYM ? k.v.s : to_str(j, k); return get_k(j, o, intern(j, s)); }
    struct jstr *s = to_key(j, k);
    return j->thrown ? UNDEF : get_k(j, o, s);
}
static void set_idx(struct js *j, struct jobj *o, uint32_t i, jv v) {
    if (o->g.fl & (O_FROZEN | O_NOEXT)) { if ((o->g.fl & O_FROZEN) || i >= o->u.a.n) { throw_err(j, ERR_TYPE, "Cannot assign to read only property of a frozen array", 0); return; } }
    if (i >= o->u.a.n) {
        if (i > o->u.a.n + 5000000) { throw_err(j, ERR_RANGE, "Array is too sparse", 0); return; }
        arr_room(j, o, i + 1);
        for (uint32_t q = o->u.a.n; q < i; q++) o->u.a.v[q] = (jv){ V_HOLE, { .u = 0 } };
        o->u.a.n = i + 1;
    }
    o->u.a.v[i] = v;
}
void set_k(struct js *j, jv ov, struct jstr *k, jv v) {
    struct jobj *o = proto_of(j, ov);
    if (!o) {
        if (!j->thrown) { ks_cpy(j->tmp, ov.t == V_NULL ? "Cannot set properties of null (setting '" : "Cannot set properties of undefined (setting '", 200); ks_cat(j->tmp, k->s, 200); ks_cat(j->tmp, "')", 206); throw_err(j, ERR_TYPE, j->tmp, 0); }
        return;
    }
    uint32_t i;
    if (ov.t == V_OBJ && o->g.cls == C_ARR) {
        if (k == j->k_length) { arr_len(j, o, to_num(j, v)); return; }
        if (arr_index(k, &i)) { set_idx(j, o, i, v); return; }
    }
    for (struct jobj *q = o; q; q = q->proto) {
        while (q->g.cls == C_PROXY) {
            jv t = px_trap(j, q, "set");
            if (j->thrown) return;
            if (t.t == V_OBJ) { if (!truthy(px_call(j, q, t, k, v, ov)) && !j->thrown) throw_err(j, ERR_TYPE, "'set' on proxy: trap returned falsish for property '%s'", k->s ? k->s : ""); return; }
            if (q == o) { set_k(j, q->u.b.fn, k, v); return; }
            q = q->u.b.fn.v.o;
        }
        struct prop *p = prop_find(q, k);
        if (!p) continue;
        if (p->fl & P_ACC) { jv s = p->v.v.o->u.a.v[1]; if (s.t == V_OBJ) call(j, s, ov, 1, &v); return; }
        if (!(p->fl & P_WRITE) || (q == o && (o->g.fl & O_FROZEN))) { throw_err(j, ERR_TYPE, "Cannot assign to read only property '%s'", k->s ? k->s : ""); return; }
        if (q == o) { p->v = v; return; }
        break;
    }
    if (ov.t != V_OBJ) return;                               /* властивість примітива нікуди записати */
    if (o->g.fl & (O_NOEXT | O_FROZEN)) { throw_err(j, ERR_TYPE, "Cannot add property '%s', object is not extensible", k->s ? k->s : ""); return; }
    struct prop *p = prop_add(j, o, k);
    if (p) { p->v = v; p->fl = P_ALL; }
}
void set_v(struct js *j, jv o, jv k, jv v) {
    if (k.t == V_NUM && is_cls(o, C_ARR) && k.v.n >= 0 && k.v.n < 4e9 && k.v.n == (double)(uint32_t)k.v.n) { set_idx(j, o.v.o, (uint32_t)k.v.n, v); return; }
    struct jstr *s = to_key(j, k);
    if (!j->thrown) set_k(j, o, s, v);
}
int has_prop(struct js *j, struct jobj *o, jv k, int own) {
    struct jstr *s = to_key(j, k); uint32_t i;
    for (; o; o = o->proto) {
        if (j->thrown) return 0;
        if (o->g.cls == C_PROXY) {
            jv t = px_trap(j, o, own ? "getOwnPropertyDescriptor" : "has");
            if (j->thrown) return 0;
            if (t.t != V_OBJ) return has_prop(j, o->u.b.fn.v.o, k, own);
            jv r = px_call(j, o, t, s, UNDEF, UNDEF);
            return own ? r.t == V_OBJ : truthy(r);
        }
        if (prop_find(o, s)) return 1;
        if (o->g.cls == C_ARR && (s == j->k_length || (arr_index(s, &i) && i < o->u.a.n && o->u.a.v[i].t != V_HOLE))) return 1;
        if (own) return 0;
    }
    return 0;
}

/* ================= перетворення ================= */
int truthy(jv v) { return v.t == V_BOOL ? (int)v.v.u : v.t == V_NUM ? v.v.n != 0 && v.v.n == v.v.n : v.t == V_STR ? v.v.s->len != 0 : v.t == V_OBJ || v.t == V_SYM; }
static const long double p10[] = { 1e1L, 1e2L, 1e4L, 1e8L, 1e16L, 1e32L, 1e64L, 1e128L, 1e256L, 1e512L };
static long double scale10(long double v, int e) {
    int n = e < 0 ? -e : e;
    if (n > 1000) n = 1000;
    for (int i = 0; n; i++, n >>= 1) if (n & 1) v = e < 0 ? v / p10[i] : v * p10[i];
    return v;
}
double str_num(const char *s, uint32_t n, uint32_t *used) {
    uint32_t i = 0; uint64_t m = 0; int e = 0, d = 0, neg = 0, dot = 0;
    *used = 0;
    if (i < n && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-';
    if (n - i >= 8 && !memcmp(s + i, "Infinity", 8)) { *used = i + 8; return neg ? -__builtin_inf() : __builtin_inf(); }
    for (; i < n; i++) {
        if (s[i] == '.' && !dot) { dot = 1; continue; }
        if (s[i] < '0' || s[i] > '9') break;
        d = 1;
        if (m < 1000000000000000000ull) { m = m * 10 + (uint64_t)(s[i] - '0'); if (dot) e--; } else if (!dot) e++;
    }
    if (!d) return 0;
    if (i < n && (s[i] | 32) == 'e') {
        uint32_t q = i + 1; int en = 0, v = 0, ok = 0;
        if (q < n && (s[q] == '+' || s[q] == '-')) en = s[q++] == '-';
        for (; q < n && s[q] >= '0' && s[q] <= '9'; q++, ok = 1) if (v < 10000) v = v * 10 + s[q] - '0';
        if (ok) { i = q; e += en ? -v : v; }
    }
    *used = i;
    double r = m ? (double)scale10((long double)m, e) : 0;
    return neg ? -r : r;
}
static uint32_t skip_sp(const char *s, uint32_t n) {
    uint32_t i = 0;
    while (i < n) {
        uint8_t c = (uint8_t)s[i];
        if (c == ' ' || (c >= 9 && c <= 13)) i++;
        else if (c == 0xC2 && i + 1 < n && (uint8_t)s[i + 1] == 0xA0) i += 2;
        else if (c == 0xEF && i + 2 < n && (uint8_t)s[i + 1] == 0xBB && (uint8_t)s[i + 2] == 0xBF) i += 3;
        else break;
    }
    return i;
}
double to_num(struct js *j, jv v) {
    switch (v.t) {
    case V_NUM: return v.v.n;
    case V_BOOL: return (double)v.v.u;
    case V_NULL: return 0;
    case V_STR: {
        const char *s = str_c(j, v.v.s); uint32_t n = v.v.s->len, i = skip_sp(s, n), u;
        s += i; n -= i;
        while (n && (s[n - 1] == ' ' || (s[n - 1] >= 9 && s[n - 1] <= 13))) n--;
        if (!n) return 0;
        if (n > 2 && s[0] == '0' && ((s[1] | 32) == 'x' || (s[1] | 32) == 'b' || (s[1] | 32) == 'o')) {
            int base = (s[1] | 32) == 'x' ? 16 : (s[1] | 32) == 'b' ? 2 : 8; double r = 0;
            for (i = 2; i < n; i++) { char c = s[i] | 32; int d = s[i] >= '0' && s[i] <= '9' ? s[i] - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 99; if (d >= base) return __builtin_nan(""); r = r * base + d; }
            return r;
        }
        double r = str_num(s, n, &u);
        return u == n ? r : __builtin_nan("");
    }
    case V_OBJ: v = to_prim(j, v, 0); return j->thrown ? 0 : v.t == V_OBJ ? __builtin_nan("") : to_num(j, v);
    case V_SYM: throw_err(j, ERR_TYPE, "Cannot convert a Symbol value to a number", 0); return 0;
    default: return __builtin_nan("");
    }
}
int32_t to_i32(struct js *j, jv v) {
    double d = to_num(j, v);
    if (d >= -2147483648.0 && d <= 2147483647.0) return (int32_t)d;
    if (d != d || d - d != 0) return 0;
    double m = __builtin_fabs(d);
    uint64_t bits; __builtin_memcpy(&bits, &m, 8);           /* ціла частина за модулем 2^32 - прямо з бітів */
    int e = (int)(bits >> 52) - 1075;
    uint64_t f = (bits & 0xFFFFFFFFFFFFFull) | 0x10000000000000ull;
    uint32_t r = e >= 32 ? 0 : e >= 0 ? (uint32_t)(f << e) : (uint32_t)(f >> -e);
    return (int32_t)(d < 0 ? 0u - r : r);
}
double to_int(struct js *j, jv v) {
    double d = to_num(j, v);
    if (d != d) return 0;
    if (d > -9e15 && d < 9e15) return (double)(int64_t)d;
    return d;
}
struct jstr *num_str(struct js *j, double d) {
    char b[40]; int n = 0;
    if (d != d) return str_z(j, "NaN");
    if (d == 0) return j->ch['0'];
    if (d < 0) { b[n++] = '-'; d = -d; }
    if (d - d != 0) { ks_cpy(b + n, "Infinity", 20); return str_z(j, b); }
    if (d < 9007199254740992.0 && d == (double)(uint64_t)d) {
        char t[24]; int i = 24; uint64_t v = (uint64_t)d;
        do { t[--i] = (char)('0' + v % 10); v /= 10; } while (v);
        if (!n && i == 23) return j->ch[(uint8_t)t[23]];
        memcpy(b + n, t + i, (size_t)(24 - i));
        return str_new(j, b, (size_t)(n + 24 - i));
    }
    int e = 0;                                               /* найкоротший запис, який читається назад у те саме число */
    long double x = d;
    { double q = d; while (q >= 10) { if (q >= 1e16) { q /= 1e16; e += 16; } else { q /= 10; e++; } } while (q < 1) { if (q < 1e-15) { q *= 1e16; e -= 16; } else { q *= 10; e--; } } }
    char dg[20]; int nd = 0;
    for (int p = 1; p <= 17; p++) {
        if (p < 15 && p != 1 && p != 3 && p != 6 && p != 10 && p < 14) continue;      /* спершу грубо, далі вкорочуємо нулями */
        uint64_t lim = 1, m;
        int ee = e;
        for (int i = 0; i < p; i++) lim *= 10;
        m = (uint64_t)(scale10(x, p - 1 - ee) + 0.5L);
        if (m >= lim) { m /= 10; ee++; }
        else if (m < lim / 10) { ee--; m = (uint64_t)(scale10(x, p - 1 - ee) + 0.5L); }      /* порядок оцінено на одиницю завелико */
        if ((double)scale10((long double)m, ee - (p - 1)) != d && p < 17) continue;
        nd = p; e = ee;
        for (int i = p; i--;) { dg[i] = (char)('0' + m % 10); m /= 10; }
        break;
    }
    while (nd > 1 && dg[nd - 1] == '0') nd--;
    if (e >= 0 && e < 21) {
        for (int i = 0; i <= e || i < nd; i++) { if (i == e + 1) b[n++] = '.'; b[n++] = i < nd ? dg[i] : '0'; }
    } else if (e < 0 && e >= -6) {
        b[n++] = '0'; b[n++] = '.';
        for (int i = -1; i > e; i--) b[n++] = '0';
        memcpy(b + n, dg, (size_t)nd); n += nd;
    } else {
        b[n++] = dg[0];
        if (nd > 1) { b[n++] = '.'; memcpy(b + n, dg + 1, (size_t)(nd - 1)); n += nd - 1; }
        b[n++] = 'e'; b[n++] = e < 0 ? '-' : '+';
        b[n] = 0; ks_catu(b, (uint32_t)(e < 0 ? -e : e), sizeof b); n = (int)strlen(b);
    }
    return str_new(j, b, (size_t)n);
}
jv to_prim(struct js *j, jv v, int want_str) {
    if (v.t != V_OBJ) return v;
    jv p = j->k_toprim ? get_k(j, v, j->k_toprim) : UNDEF;
    if (callable(p)) { jv h = jstrv(atom(j, want_str == 1 ? "string" : want_str ? "default" : "number")); return call(j, p, v, 1, &h); }
    for (int i = 0; i < 2; i++) {
        jv f = get_k(j, v, (want_str == 1) == (i == 0) ? j->k_toString : j->k_valueOf);
        if (j->thrown) return UNDEF;
        if (!callable(f)) continue;
        jv r = call(j, f, v, 0, 0);
        if (j->thrown || r.t != V_OBJ) return r;
    }
    throw_err(j, ERR_TYPE, "Cannot convert object to primitive value", 0);
    return UNDEF;
}
struct jstr *to_str(struct js *j, jv v) {
    switch (v.t) {
    case V_STR: return v.v.s;
    case V_NUM: return num_str(j, v.v.n);
    case V_BOOL: return atom(j, v.v.u ? "true" : "false");
    case V_NULL: return atom(j, "null");
    case V_OBJ: v = to_prim(j, v, 1); return j->thrown || v.t == V_OBJ ? j->k_empty : to_str(j, v);
    case V_SYM: throw_err(j, ERR_TYPE, "Cannot convert a Symbol value to a string", 0); return j->k_empty;
    default: return atom(j, "undefined");
    }
}
static int str_eq(struct js *j, struct jstr *a, struct jstr *b) { return a == b || (a->len == b->len && !(a->interned && b->interned) && !memcmp(str_c(j, a), str_c(j, b), a->len)); }
int strict_eq(struct js *j, jv a, jv b) {
    if (a.t != b.t) return 0;
    switch (a.t) { case V_NUM: return a.v.n == b.v.n; case V_STR: return str_eq(j, a.v.s, b.v.s); case V_UNDEF: case V_NULL: return 1; default: return a.v.u == b.v.u; }
}
int same_zero(struct js *j, jv a, jv b) { return strict_eq(j, a, b) || (a.t == V_NUM && b.t == V_NUM && a.v.n != a.v.n && b.v.n != b.v.n); }
static int loose_eq(struct js *j, jv a, jv b) {
    if (a.t == b.t) return strict_eq(j, a, b);
    if (is_nullish(a) || is_nullish(b)) return is_nullish(a) && is_nullish(b);
    if (a.t == V_OBJ && b.t != V_OBJ) return loose_eq(j, to_prim(j, a, 2), b);
    if (b.t == V_OBJ && a.t != V_OBJ) return loose_eq(j, a, to_prim(j, b, 2));
    if (a.t == V_SYM || b.t == V_SYM) return 0;
    return to_num(j, a) == to_num(j, b);
}
static int str_cmp(struct js *j, struct jstr *a, struct jstr *b) {      /* порядок байтів UTF-8 збігається з порядком кодів */
    uint32_t n = a->len < b->len ? a->len : b->len;
    int c = memcmp(str_c(j, a), str_c(j, b), n);
    return c ? c : a->len < b->len ? -1 : a->len > b->len;
}

/* ================= Map і Set ================= */
static uint32_t hash_v(struct js *j, jv v) {
    if (v.t == V_STR) return intern(j, v.v.s)->hash;
    if (v.t == V_NUM) { double d = v.v.n == 0 ? 0 : v.v.n; uint64_t b; __builtin_memcpy(&b, &d, 8); if (d != d) b = 1; return (uint32_t)(b ^ b >> 29 ^ b >> 47); }
    return (uint32_t)(v.v.u ^ v.v.u >> 7 ^ v.v.u >> 15) + (uint32_t)v.t;
}
static void map_rehash(struct js *j, struct jobj *m) {
    uint32_t w = 0, nh = 16, cap;
    if (m->u.m.live != m->u.m.n) {                           /* прибрати видалені, лише коли ніхто зараз не обходить (див. jslib) */
        for (uint32_t i = 0; i < m->u.m.n; i++) if (m->u.m.e[i].k.t != V_HOLE) m->u.m.e[w++] = m->u.m.e[i];
        m->u.m.n = w;
    }
    while (nh < m->u.m.n * 2 + 2) nh *= 2;
    cap = nh / 2 + 1;
    if (cap > m->u.m.cap) {
        struct ment *e = pool_alloc(&j->pool, cap * sizeof *e);
        memcpy(e, m->u.m.e, m->u.m.n * sizeof *e);
        pool_free(&j->pool, m->u.m.e, m->u.m.cap * sizeof *e);
        j->live += (cap - m->u.m.cap) * sizeof *e;
        m->u.m.e = e; m->u.m.cap = cap;
    }
    pool_free(&j->pool, m->u.m.h, m->u.m.nh * sizeof *m->u.m.h);
    m->u.m.h = 0; m->u.m.nh = 0;
    m->u.m.h = pool_alloc(&j->pool, nh * sizeof *m->u.m.h); m->u.m.nh = nh;
    for (uint32_t i = 0; i < m->u.m.n; i++) { uint32_t h = hash_v(j, m->u.m.e[i].k) & (nh - 1); m->u.m.e[i].next = m->u.m.h[h]; m->u.m.h[h] = i + 1; }
}
struct ment *map_get(struct js *j, struct jobj *m, jv k) {
    if (!m->u.m.nh) return 0;
    for (uint32_t i = m->u.m.h[hash_v(j, k) & (m->u.m.nh - 1)]; i; i = m->u.m.e[i - 1].next) if (same_zero(j, m->u.m.e[i - 1].k, k)) return &m->u.m.e[i - 1];
    return 0;
}
void map_set(struct js *j, struct jobj *m, jv k, jv v) {
    struct ment *e = map_get(j, m, k);
    if (e) { e->v = v; return; }
    if (k.t == V_NUM && k.v.n == 0) k.v.n = 0;
    if (m->u.m.n >= m->u.m.cap) map_rehash(j, m);
    e = &m->u.m.e[m->u.m.n++];
    uint32_t h = hash_v(j, k) & (m->u.m.nh - 1);
    e->k = k; e->v = v; e->next = m->u.m.h[h]; m->u.m.h[h] = m->u.m.n; m->u.m.live++;
}
int map_del(struct js *j, struct jobj *m, jv k) {
    struct ment *e = map_get(j, m, k);
    if (!e) return 0;
    uint32_t id = (uint32_t)(e - m->u.m.e) + 1, *q = &m->u.m.h[hash_v(j, k) & (m->u.m.nh - 1)];
    while (*q && *q != id) q = &m->u.m.e[*q - 1].next;
    if (*q) *q = e->next;
    e->k = (jv){ V_HOLE, { .u = 0 } }; e->v = UNDEF; m->u.m.live--;
    return 1;
}

/* ================= помилки ================= */
struct jobj *err_new(struct js *j, int type, struct jstr *msg) {
    struct jobj *e = obj_new(j, C_ERROR, j->errs[type]);
    prop_def(j, e, j->k_message, jstrv(msg), P_WRITE | P_CONF);
    char b[400]; b[0] = 0;
    uint32_t line = j->line; int k = 0;
    const char *file = j->name;
    for (struct frame *f = j->fr; k < 6; f = f->up, k++) {   /* хто кого викликав */
        struct fn *fn = f && f->fn && f->fn->g.cls == C_FUNC ? f->fn->u.f.fn : 0;
        ks_cat(b, k ? " < " : "at ", sizeof b);
        if (fn && fn->name->len) { ks_cat(b, fn->name->s, sizeof b); ks_cat(b, " ", sizeof b); }
        ks_cat(b, fn && fn->file ? fn->file : file ? file : "script", sizeof b); ks_cat(b, ":", sizeof b); ks_catu(b, line, sizeof b);
        if (!f) break;
        line = f->up ? f->up->line : 0;
        file = 0;
        if (!f->up) break;
    }
    prop_def(j, e, j->k_stack, jstrv(str_z(j, b)), P_WRITE | P_CONF);
    return e;
}
jv throw_err(struct js *j, int type, const char *fmt, const char *arg) {
    if (j->thrown) return UNDEF;
    char b[320]; uint32_t w = 0;
    for (; *fmt && w + 2 < sizeof b; fmt++) {
        if (fmt[0] == '%' && fmt[1] == 's' && arg) { while (*arg && w + 2 < 200) b[w++] = *arg++; fmt++; continue; }
        b[w++] = *fmt;
    }
    b[w] = 0;
    j->exc = jobjv(err_new(j, type, str_z(j, b)));
    j->thrown = 1;
    return UNDEF;
}
static int burn(struct js *j) {                             /* раз на багато кроків питаємо, чи не час зупинитись */
    if (--j->fuel > 0) return 0;
    j->fuel = 2000;
    if (j->fatal || j->h.stop(j->h.u)) {
        if (!j->fatal) { j->fatal = 1; j->thrown = 0; throw_err(j, ERR_ERROR, "Script stopped: it ran for too long", 0); }
        j->thrown = 1;
        return 1;
    }
    return 0;
}

static int deep(struct js *j) {
    if ((uintptr_t)__builtin_frame_address(0) > j->stack_lim) return 0;
    throw_err(j, ERR_RANGE, "Maximum call stack size exceeded", 0);
    return 1;
}

/* ================= виконання ================= */
enum { X_NORMAL, X_BREAK, X_CONT, X_RETURN, X_THROW };
static jv ev(struct js *j, const struct an *n, struct frame *f);
static int ex(struct js *j, const struct an *n, struct frame *f);

static struct env *env_new(struct js *j, struct scope *sc, struct env *up) {
    struct env *e = gc_alloc(j, K_ENV, sizeof *e + sc->n * sizeof(jv));
    e->up = up; e->sc = sc;
    for (uint32_t i = 0; i < sc->n; i++) if (sc->kind[i] == D_LET || sc->kind[i] == D_CONST) e->v[i].t = V_TDZ;
    return e;
}
/* Області, з яких не втекло жодне замикання, звільняємо одразу - без них рекурсія не засмічує пам'ять */
static void env_drop(struct js *j, struct env *e, const struct scope *sc) {
    if (sc->captured || !e) return;
    int c = cls_of(e->g.size);
    if (!c) return;
    j->live -= e->g.size; j->nobj--;
    e->g.kind = K_FREE;
    *(void **)(&e->g + 1) = j->fl[c]; j->fl[c] = e;
}
static jv make_fn(struct js *j, struct fn *fn, struct frame *f, struct jobj *home) {
    struct jobj *o = obj_new(j, C_FUNC, j->fn_p);
    o->u.f.fn = fn; o->u.f.env = f->env; o->u.f.home = home;
    if (fn->self) { struct env *e = env_new(j, fn->self, f->env); e->v[0] = jobjv(o); o->u.f.env = e; }
    if (fn->arrow) { o->u.f.self = f->self; o->u.f.home = f->fn && f->fn->g.cls == C_FUNC ? f->fn->u.f.home : 0; }
    prop_def(j, o, j->k_length, jnum(fn->nparams), P_CONF);
    prop_def(j, o, j->k_name, jstrv(fn->name), P_CONF);
    if (!fn->arrow && !fn->method && !fn->async && !fn->gen) {
        struct jobj *p = obj_new(j, C_OBJ, j->ob_p);
        prop_def(j, p, j->k_ctor, jobjv(o), P_WRITE | P_CONF);
        prop_def(j, o, j->k_proto, jobjv(p), P_WRITE);
        o->g.fl |= O_CTOR;
    } else if (fn->gen) prop_def(j, o, j->k_proto, jobjv(obj_new(j, C_OBJ, j->gen_p)), P_WRITE);
    return jobjv(o);
}
static void hoist(struct js *j, const struct scope *sc, struct frame *f) {      /* оголошення функцій діють від початку області */
    for (const struct an *d = sc->fdecl; d; d = d->next) {
        jv v = make_fn(j, d->b->u.fn, f, 0);
        struct jstr *k = d->a->u.str;
        struct env *e = f->env;
        for (; e; e = e->up) { uint32_t i = 0; while (i < e->sc->n && e->sc->names[i] != k) i++; if (i < e->sc->n) { e->v[i] = v; break; } }
        if (!e) prop_def(j, j->global, k, v, P_ALL);
    }
}
/* Де живе змінна: слот у ланцюжку областей (запам'ятовуємо у вузлі) або 0 - глобальна */
static jv *slot(struct js *j, const struct an *cn, struct frame *f, struct env **where) {
    struct an *n = (struct an *)(uintptr_t)cn;
    struct env *e = f->env;
    (void)j;
    if (n->res == 1) { for (int h = n->hops; h; h--) e = e->up; *where = e; return &e->v[n->slot]; }
    if (n->res == 2) return 0;
    for (uint32_t h = 0; e; e = e->up, h++)
        for (uint32_t i = 0; i < e->sc->n; i++) if (e->sc->names[i] == n->u.str) { if (h < 65535) { n->res = 1; n->hops = (uint16_t)h; n->slot = (uint16_t)i; } *where = e; return &e->v[i]; }
    n->res = 2;
    return 0;
}
/* Усередині with: об'єкт, серед властивостей якого є це ім'я (0 - звичайна змінна) */
static struct jobj *in_with(struct js *j, const struct an *n, struct frame *f) {
    for (struct env *e = f->env; e; e = e->up) {
        if (e->sc->func == 3) { if (e->v[0].t == V_OBJ && has_prop(j, e->v[0].v.o, jstrv(n->u.str), 0)) return e->v[0].v.o; continue; }
        for (uint32_t i = 0; i < e->sc->n; i++) if (e->sc->names[i] == n->u.str) return 0;
    }
    return 0;
}
static jv get_var(struct js *j, const struct an *n, struct frame *f, int soft) {
    if (n->fl) { struct jobj *w = in_with(j, n, f); if (w) return get_k(j, jobjv(w), n->u.str); }
    struct env *e; jv *v = slot(j, n, f, &e);
    if (v) { if (v->t == V_TDZ) { j->line = n->line; return throw_err(j, ERR_REF, "Cannot access '%s' before initialization", n->u.str->s); } return *v; }
    struct prop *p = prop_find(j->global, n->u.str);
    if (p && !(p->fl & P_ACC)) return p->v;
    if (p || has_prop(j, j->global, jstrv(n->u.str), 0)) return get_k(j, jobjv(j->global), n->u.str);
    struct node *el = dom_by_id(j->d, n->u.str->s);           /* елементи з id видно як глобальні змінні */
    if (el) return node_wrap(j, el);
    if (soft) return UNDEF;
    j->line = n->line;
    return throw_err(j, ERR_REF, "%s is not defined", n->u.str->s);
}
static void set_var(struct js *j, const struct an *n, struct frame *f, jv val, int decl) {
    if (n->fl && !decl) { struct jobj *w = in_with(j, n, f); if (w) { set_k(j, jobjv(w), n->u.str, val); return; } }
    struct env *e; jv *v = slot(j, n, f, &e);
    if (!v) { set_k(j, jobjv(j->global), n->u.str, val); return; }
    if (!decl) {
        j->line = n->line;
        if (v->t == V_TDZ) { throw_err(j, ERR_REF, "Cannot access '%s' before initialization", n->u.str->s); return; }
        if (e->sc->kind[v - e->v] == D_CONST) { throw_err(j, ERR_TYPE, "Assignment to constant variable '%s'", n->u.str->s); return; }
    }
    *v = val;
}
static jv ref_key(struct js *j, const struct an *n, struct frame *f) { return n->op == E_DOT ? jstrv(n->u.str) : ev(j, n->b, f); }
static jv home_proto(struct frame *f) { struct jobj *h = f->fn && f->fn->g.cls == C_FUNC ? f->fn->u.f.home : 0; return h && h->proto ? jobjv(h->proto) : UNDEF; }

static void assign_to(struct js *j, const struct an *t, jv v, struct frame *f, int decl);
struct collect { struct js *j; struct jobj *a; };
static int push_cb(struct js *j, void *u, jv v) { arr_push(j, u, v); return 0; }
static void destructure(struct js *j, const struct an *t, jv v, struct frame *f, int decl) {
    if (t->op == E_ARRAY) {
        struct jobj *a;
        if (is_cls(v, C_ARR)) a = v.v.o; else { a = arr_new(j, 4); iterate(j, v, push_cb, a); }
        uint32_t i = 0;
        for (const struct an *q = t->a; q && !j->thrown; q = q->next, i++) {
            if (q->op == E_HOLE) continue;
            if (q->op == E_SPREAD) { struct jobj *r = arr_new(j, 4); for (; i < a->u.a.n; i++) arr_push(j, r, a->u.a.v[i]); assign_to(j, q->a, jobjv(r), f, decl); return; }
            jv x = i < a->u.a.n ? a->u.a.v[i] : UNDEF;
            if (x.t == V_HOLE) x = UNDEF;
            assign_to(j, q, x, f, decl);
        }
        return;
    }
    if (is_nullish(v)) { throw_err(j, ERR_TYPE, v.t == V_NULL ? "Cannot destructure null" : "Cannot destructure undefined", 0); return; }
    struct jobj *seen = arr_new(j, 4);
    for (const struct an *q = t->a; q && !j->thrown; q = q->next) {
        if ((q->fl & 15) == PR_SPREAD) {
            struct jobj *r = obj_new(j, C_OBJ, j->ob_p);
            if (is_cls(v, C_PROXY)) {
                struct jobj *ks = own_keys(j, v, K_KEYS);
                for (uint32_t i = 0; i < ks->u.a.n && !j->thrown; i++) {
                    struct jstr *k = to_key(j, ks->u.a.v[i]); int skip = 0;
                    for (uint32_t s = 0; s < seen->u.a.n; s++) if (seen->u.a.v[s].v.s == k) skip = 1;
                    if (!skip) prop_def(j, r, k, get_k(j, v, k), P_ALL);
                }
            } else if (v.t == V_OBJ) {
                struct jobj *o = v.v.o;
                for (uint32_t i = 0; o->g.cls == C_ARR && i < o->u.a.n; i++) set_v(j, jobjv(r), jstrv(num_str(j, i)), o->u.a.v[i]);
                for (uint32_t i = 0; i < o->np; i++) {
                    int skip = !(o->p[i].fl & P_ENUM);
                    for (uint32_t s = 0; s < seen->u.a.n; s++) if (seen->u.a.v[s].v.s == o->p[i].k) skip = 1;
                    if (!skip) { struct jstr *k = o->p[i].k; prop_def(j, r, k, get_k(j, v, k), P_ALL); }
                }
            }
            assign_to(j, q->b, jobjv(r), f, decl);
            return;
        }
        struct jstr *k = q->fl & PR_COMP ? to_key(j, ev(j, q->a, f)) : q->a->u.str;
        if (j->thrown) return;
        arr_push(j, seen, (jv){ V_STR, { .s = k } });
        assign_to(j, q->b, get_k(j, v, k), f, decl);
    }
}
static void assign_to(struct js *j, const struct an *t, jv v, struct frame *f, int decl) {
    if (j->thrown || deep(j)) return;
    switch (t->op) {
    case E_IDENT: set_var(j, t, f, v, decl); break;
    case E_DOT: case E_INDEX: { jv o = ev(j, t->a, f), k; if (j->thrown) return; k = ref_key(j, t, f); if (!j->thrown) set_v(j, o, k, v); break; }
    case E_ASSIGN: if (v.t == V_UNDEF) v = ev(j, t->b, f); if (!j->thrown) assign_to(j, t->a, v, f, decl); break;
    case E_ARRAY: case E_OBJECT: destructure(j, t, v, f, decl); break;
    default: throw_err(j, ERR_SYNTAX, "Invalid assignment target", 0);
    }
}

static double fmod_(double a, double b) {                   /* fprem: точна остача зі знаком діленого */
    if (b == 0 || a != a || b != b || a - a != 0) return __builtin_nan("");
    if (b - b != 0) return a;
    if (a > -9e15 && a < 9e15 && b > -9e15 && b < 9e15 && a == (double)(int64_t)a && b == (double)(int64_t)b) { int64_t r = (int64_t)a % (int64_t)b; return r ? (double)r : __builtin_copysign(0.0, a); }
    long double x = a, y = b; uint16_t sw;
    do __asm__ volatile("fprem\n fnstsw %%ax" : "+t"(x), "=a"(sw) : "u"(y) : "cc"); while (sw & 0x400);
    return (double)x;
}
double js_pow(double a, double b);                           /* jslib.c */
static jv arith(struct js *j, int op, jv a, jv b) {
    if (op == '+') {
        if (a.t == V_NUM && b.t == V_NUM) return jnum(a.v.n + b.v.n);
        a = to_prim(j, a, 2); if (j->thrown) return UNDEF;
        b = to_prim(j, b, 2); if (j->thrown) return UNDEF;
        if (a.t == V_STR || b.t == V_STR) { struct jstr *x = to_str(j, a), *y = to_str(j, b); return j->thrown ? UNDEF : jstrv(str_cat(j, x, y)); }
        return jnum(to_num(j, a) + to_num(j, b));
    }
    switch (op) {
    case 'E': return jbool(strict_eq(j, a, b));
    case 'N': return jbool(!strict_eq(j, a, b));
    case 'e': return jbool(loose_eq(j, a, b));
    case 'n': return jbool(!loose_eq(j, a, b));
    case '<': case '>': case 'l': case 'g':
        if (a.t != V_NUM || b.t != V_NUM) {
            a = to_prim(j, a, 0); if (j->thrown) return UNDEF;
            b = to_prim(j, b, 0); if (j->thrown) return UNDEF;
            if (a.t == V_STR && b.t == V_STR) { int c = str_cmp(j, a.v.s, b.v.s); return jbool(op == '<' ? c < 0 : op == '>' ? c > 0 : op == 'l' ? c <= 0 : c >= 0); }
        }
        { double x = to_num(j, a), y = to_num(j, b); return jbool(op == '<' ? x < y : op == '>' ? x > y : op == 'l' ? x <= y : x >= y); }
    case 'i': {
        if (!callable(b)) return throw_err(j, ERR_TYPE, "Right-hand side of 'instanceof' is not callable", 0);
        while (is_cls(b, C_BOUND) || is_cls(b, C_PROXY)) b = b.v.o->u.b.fn;
        struct prop *hi = j->k_hasinst ? prop_find(b.v.o, j->k_hasinst) : 0;
        if (hi && callable(hi->v)) return jbool(truthy(call(j, hi->v, b, 1, &a)));
        jv p = get_k(j, b, j->k_proto);
        if (a.t == V_OBJ && p.t == V_OBJ) for (struct jobj *o = proto_get(j, a.v.o); o && !j->thrown; o = proto_get(j, o)) if (o == p.v.o) return jbool(1);
        return jbool(0);
    }
    case 'o': if (b.t != V_OBJ) return throw_err(j, ERR_TYPE, "Cannot use 'in' operator to search in a non-object", 0); return jbool(has_prop(j, b.v.o, a, 0));
    default: break;
    }
    double x = to_num(j, a), y;
    if (j->thrown) return UNDEF;
    y = to_num(j, b);
    if (j->thrown) return UNDEF;
    switch (op) {
    case '-': return jnum(x - y);
    case '*': return jnum(x * y);
    case '/': return jnum(x / y);
    case '%': return jnum(fmod_(x, y));
    case 'p': return jnum(js_pow(x, y));
    case '&': return jnum(to_i32(j, jnum(x)) & to_i32(j, jnum(y)));
    case '|': return jnum(to_i32(j, jnum(x)) | to_i32(j, jnum(y)));
    case '^': return jnum(to_i32(j, jnum(x)) ^ to_i32(j, jnum(y)));
    case 'L': return jnum((int32_t)((uint32_t)to_i32(j, jnum(x)) << (to_i32(j, jnum(y)) & 31)));
    case 'R': return jnum(to_i32(j, jnum(x)) >> (to_i32(j, jnum(y)) & 31));
    case 'U': return jnum((uint32_t)to_i32(j, jnum(x)) >> (to_i32(j, jnum(y)) & 31));
    default: return UNDEF;
    }
}

static const char *callee_name(const struct an *n, char *b, uint32_t max) {      /* для повідомлення "x.y is not a function" */
    b[0] = 0;
    if (n->op == E_IDENT) ks_cat(b, n->u.str->s, max);
    else if (n->op == E_THIS) ks_cat(b, "this", max);
    else if (n->op == E_DOT) { callee_name(n->a, b, max - 40 < max ? max - 40 : 0); ks_cat(b, ".", max); ks_cat(b, n->u.str->s, max); }
    else if (n->op == E_CALL) { callee_name(n->a, b, max - 40 < max ? max - 40 : 0); ks_cat(b, "(...)", max); }
    else ks_cat(b, "(intermediate value)", max);
    return b;
}
static jv not_fn(struct js *j, const struct an *n, const char *fmt);
static void add_arg(struct js *j, struct jobj *a, const struct an *n, struct frame *f) {
    if (n->op == E_SPREAD) { jv v = ev(j, n->a, f); if (!j->thrown) iterate(j, v, push_cb, a); } else { jv v = ev(j, n, f); if (!j->thrown) arr_push(j, a, v); }
}
static jv class_make(struct js *j, const struct an *n, struct frame *f);
static jv run_fields(struct js *j, struct jobj *cls, jv self);
static jv yield_(struct js *j, jv v);

static jv do_call(struct js *j, const struct an *n, struct frame *f, jv fn, jv self, int nw) {
    int argc = 0, sp = 0;
    f->line = n->line;
    for (const struct an *a = n->b; a; a = a->next) { argc++; if (a->op == E_SPREAD) sp = 1; }
    if (sp || argc > 32) {
        struct jobj *l = arr_new(j, 8);
        for (const struct an *a = n->b; a && !j->thrown; a = a->next) add_arg(j, l, a, f);
        if (j->thrown) return UNDEF;
        j->line = n->line;
        return nw ? construct(j, fn, (int)l->u.a.n, l->u.a.v, nw == 2 ? self : fn) : call(j, fn, self, (int)l->u.a.n, l->u.a.v);
    }
    jv v[argc ? argc : 1];
    int i = 0;
    for (const struct an *a = n->b; a; a = a->next) { v[i++] = ev(j, a, f); if (j->thrown) return UNDEF; }
    j->line = n->line;
    return nw ? construct(j, fn, argc, v, nw == 2 ? self : fn) : call(j, fn, self, argc, v);
}
/* Виклик a.b(), a(), super(), a?.() ... *shortc = 1 - ланцюжок ?. обірвався */
static jv ev_ref(struct js *j, const struct an *n, struct frame *f, jv *self, int *shortc) {
    jv o;
    *self = UNDEF;
    if (n->op == E_DOT || n->op == E_INDEX) {
        if (n->a->op == E_SUPER) { o = home_proto(f); *self = f->self; }
        else { jv s; o = n->a->op == E_DOT || n->a->op == E_INDEX || n->a->op == E_CALL ? ev_ref(j, n->a, f, &s, shortc) : ev(j, n->a, f); *self = o; }
        if (j->thrown || *shortc) return UNDEF;
        if (n->fl && is_nullish(o)) { *shortc = 1; return UNDEF; }
        j->line = n->line;
        if (n->op == E_DOT) return n->a->op == E_SUPER && o.t == V_OBJ ? lookup(j, o.v.o, n->u.str, f->self) : get_k(j, o, n->u.str);
        jv k = ev(j, n->b, f);
        return j->thrown ? UNDEF : get_v(j, o, k);
    }
    if (n->op == E_CALL) {
        jv s, fn;
        if (n->a->op == E_SUPER) {                           /* super(...): створити this батьківським конструктором */
            struct jobj *me = f->fn;
            jv p = me && me->u.f.home && f->newt ? jobjv(f->newt) : UNDEF, parent = UNDEF;
            if (me && me->g.cls == C_FUNC && me->proto) parent = jobjv(me->proto);
            if (p.t != V_OBJ || !callable(parent)) return throw_err(j, ERR_SYNTAX, "'super' call is not allowed here", 0);
            jv r = do_call(j, n, f, parent, p, 2);
            if (j->thrown) return UNDEF;
            f->self = r;
            run_fields(j, me, r);
            return r;
        }
        fn = n->a->op == E_DOT || n->a->op == E_INDEX || n->a->op == E_CALL ? ev_ref(j, n->a, f, &s, shortc) : (s = UNDEF, ev(j, n->a, f));
        if (n->a->op == E_CALL) s = UNDEF;
        if (n->a->op == E_IDENT && n->a->fl) { struct jobj *w = in_with(j, n->a, f); if (w) s = jobjv(w); }
        if (j->thrown || *shortc) return UNDEF;
        if (n->fl && is_nullish(fn)) { *shortc = 1; return UNDEF; }
        if (!callable(fn)) return not_fn(j, n, "%s is not a function");
        return do_call(j, n, f, fn, s, 0);
    }
    return ev(j, n, f);
}
static jv ev_assign(struct js *j, const struct an *n, struct frame *f) {
    const struct an *t = n->a;
    if (!n->fl) {
        if (t->op == E_DOT || t->op == E_INDEX) {            /* порядок: об'єкт, ключ, значення */
            jv o = t->a->op == E_SUPER ? f->self : ev(j, t->a, f), k, v;
            if (j->thrown) return UNDEF;
            k = ref_key(j, t, f); if (j->thrown) return UNDEF;
            v = ev(j, n->b, f); if (j->thrown) return UNDEF;
            j->line = n->line;
            if (t->op == E_DOT) set_k(j, o, t->u.str, v); else set_v(j, o, k, v);
            return v;
        }
        jv v = ev(j, n->b, f);
        if (!j->thrown) assign_to(j, t, v, f, 0);
        return v;
    }
    jv o = UNDEF, k = UNDEF, old, v;
    if (t->op == E_IDENT) old = get_var(j, t, f, 0);
    else { o = ev(j, t->a, f); if (j->thrown) return UNDEF; k = ref_key(j, t, f); if (j->thrown) return UNDEF; if (k.t == V_OBJ) k = jstrv(to_key(j, k)); old = get_v(j, o, k); }
    if (j->thrown) return UNDEF;
    if ((n->fl == 'A' && !truthy(old)) || (n->fl == 'O' && truthy(old)) || (n->fl == 'Q' && !is_nullish(old))) return old;
    v = ev(j, n->b, f);
    if (j->thrown) return UNDEF;
    j->line = n->line;
    if (n->fl != 'A' && n->fl != 'O' && n->fl != 'Q') v = arith(j, n->fl, old, v);
    if (j->thrown) return UNDEF;
    if (t->op == E_IDENT) set_var(j, t, f, v, 0); else set_v(j, o, k, v);
    return v;
}
static jv ev_object(struct js *j, const struct an *n, struct frame *f) {
    struct jobj *o = obj_new(j, C_OBJ, j->ob_p);
    for (const struct an *q = n->a; q && !j->thrown; q = q->next) {
        int kind = q->fl & 15;
        if (kind == PR_SPREAD) {
            jv s = ev(j, q->b, f);
            if (j->thrown) return UNDEF;
            if (s.t == V_STR) for (uint32_t i = 0; i < s.v.s->chars; i++) set_v(j, jobjv(o), jnum(i), utf8_at(j, s.v.s, i));
            if (s.t != V_OBJ) continue;
            struct jobj *so = s.v.o;
            if (so->g.cls == C_PROXY) { struct jobj *ks = own_keys(j, s, K_KEYS); for (uint32_t i = 0; i < ks->u.a.n && !j->thrown; i++) { struct jstr *k = to_key(j, ks->u.a.v[i]); prop_def(j, o, k, get_k(j, s, k), P_ALL); } continue; }
            for (uint32_t i = 0; so->g.cls == C_ARR && i < so->u.a.n; i++) if (so->u.a.v[i].t != V_HOLE) set_v(j, jobjv(o), jnum(i), so->u.a.v[i]);
            for (uint32_t i = 0; i < so->np && !j->thrown; i++) if (so->p[i].fl & P_ENUM) { struct jstr *k = so->p[i].k; prop_def(j, o, k, get_k(j, s, k), P_ALL); }
            continue;
        }
        struct jstr *k = q->fl & PR_COMP ? to_key(j, ev(j, q->a, f)) : q->a->u.str;
        if (j->thrown) return UNDEF;
        jv v = q->b->op == E_FUNC && kind != PR_INIT ? make_fn(j, q->b->u.fn, f, o) : ev(j, q->b, f);
        if (j->thrown) return UNDEF;
        jv hole = { V_HOLE, { .u = 0 } };
        if (kind == PR_GET) acc_def(j, o, k, v, hole, P_ENUM | P_CONF);
        else if (kind == PR_SET) acc_def(j, o, k, hole, v, P_ENUM | P_CONF);
        else if (kind == PR_INIT && k->len == 9 && !(q->fl & PR_COMP) && ks_eq(k->s, "__proto__")) { if (v.t == V_OBJ) o->proto = v.v.o; else if (v.t == V_NULL) o->proto = 0; }
        else prop_def(j, o, k, v, P_ALL);
    }
    return jobjv(o);
}

/* Рідкісні гілки з великими локальними масивами - окремо: ev() рекурсивна, і її кадр має бути малим */
__attribute__((noinline)) static jv ev_tagged(struct js *j, const struct an *n, struct frame *f) {
    jv self, fn; int sc = 0, k = 1;
    fn = ev_ref(j, n->a, f, &self, &sc);
    if (j->thrown) return UNDEF;
    struct jobj *l = arr_new(j, 4), *raw = arr_new(j, 4);
    jv v[33];
    for (const struct an *q = n->b->a; q; q = q->next) if (q->op == E_STR) { arr_push(j, l, jstrv(q->u.str)); arr_push(j, raw, jstrv(q->u.str)); } else if (k < 33) { v[k++] = ev(j, q, f); if (j->thrown) return UNDEF; }
    prop_def(j, l, j->k_raw, jobjv(raw), 0);
    v[0] = jobjv(l);
    return call(j, fn, self, k, v);
}
__attribute__((noinline)) static jv not_fn(struct js *j, const struct an *n, const char *fmt) { char b[160]; j->line = n->line; return throw_err(j, ERR_TYPE, fmt, callee_name(n->a, b, sizeof b)); }
static jv ev(struct js *j, const struct an *n, struct frame *f) {
    jv a, b;
    if (deep(j)) return UNDEF;
    switch (n->op) {
    case E_NUM: return jnum(n->u.num);
    case E_STR: return jstrv(n->u.str);
    case E_IDENT: return get_var(j, n, f, 0);
    case E_THIS: if (f->fn && f->fn->g.cls == C_FUNC && f->self.t == V_TDZ) return throw_err(j, ERR_REF, "Must call super constructor before accessing 'this'", 0); return f->self;
    case E_NULL: return JNULL;
    case E_TRUE: return jbool(1);
    case E_FALSE: return jbool(0);
    case E_TMPL: {
        struct jstr *s = n->a->u.str;
        for (const struct an *q = n->a->next; q; q = q->next) {
            a = ev(j, q, f);
            if (j->thrown) return UNDEF;
            struct jstr *t = to_str(j, a);
            if (j->thrown) return UNDEF;
            s = str_cat(j, s, t);
        }
        return jstrv(s);
    }
    case E_TAGGED: return ev_tagged(j, n, f);
    case E_REGEX: return make_regex(j, n->u.str, n->a->u.str);
    case E_ARRAY: {
        struct jobj *l = arr_new(j, 4);
        for (const struct an *q = n->a; q && !j->thrown; q = q->next) if (q->op == E_HOLE) arr_push(j, l, (jv){ V_HOLE, { .u = 0 } }); else add_arg(j, l, q, f);
        return jobjv(l);
    }
    case E_OBJECT: return ev_object(j, n, f);
    case E_FUNC: return make_fn(j, n->u.fn, f, 0);
    case E_CLASS: return class_make(j, n, f);
    case E_UN:
        if (n->fl == 't') {
            a = n->a->op == E_IDENT ? get_var(j, n->a, f, 1) : ev(j, n->a, f);
            static const char *const tn[] = { "undefined", "object", "boolean", "number", "string", "symbol", "object", "undefined", "undefined" };
            return j->thrown ? UNDEF : jstrv(atom(j, callable(a) ? "function" : tn[a.t]));
        }
        if (n->fl == 'd') {
            const struct an *t = n->a->op == E_CHAIN ? n->a->a : n->a;
            if (t->op != E_DOT && t->op != E_INDEX) return jbool(1);
            a = ev(j, t->a, f); if (j->thrown) return UNDEF;
            b = ref_key(j, t, f); if (j->thrown) return UNDEF;
            if (a.t != V_OBJ) return jbool(1);
            struct jstr *k = to_key(j, b);
            return del_key(j, a.v.o, k) ? jbool(1) : j->thrown ? UNDEF : throw_err(j, ERR_TYPE, "Cannot delete property '%s'", k->s);
        }
        a = ev(j, n->a, f);
        if (j->thrown) return UNDEF;
        switch (n->fl) { case '!': return jbool(!truthy(a)); case '-': return jnum(-to_num(j, a)); case '+': return jnum(to_num(j, a)); case '~': return jnum(~to_i32(j, a)); default: return UNDEF; }
    case E_INC: {
        jv o = UNDEF, k = UNDEF; const struct an *t = n->a;
        if (t->op == E_IDENT) a = get_var(j, t, f, 0);
        else { o = ev(j, t->a, f); if (j->thrown) return UNDEF; k = ref_key(j, t, f); if (j->thrown) return UNDEF; a = get_v(j, o, k); }
        if (j->thrown) return UNDEF;
        double d = to_num(j, a), r = n->fl & 1 ? d + 1 : d - 1;
        if (j->thrown) return UNDEF;
        if (t->op == E_IDENT) set_var(j, t, f, jnum(r), 0); else set_v(j, o, k, jnum(r));
        return jnum(n->fl & 2 ? d : r);
    }
    case E_BIN: {
        a = ev(j, n->a, f); if (j->thrown) return UNDEF;
        b = ev(j, n->b, f); if (j->thrown) return UNDEF;
        if (a.t == V_NUM && b.t == V_NUM) switch (n->fl) {
        case '+': return jnum(a.v.n + b.v.n);
        case '-': return jnum(a.v.n - b.v.n);
        case '*': return jnum(a.v.n * b.v.n);
        case '<': return jbool(a.v.n < b.v.n);
        case '>': return jbool(a.v.n > b.v.n);
        case 'E': return jbool(a.v.n == b.v.n);
        default: break;
        }
        j->line = n->line;
        return arith(j, n->fl, a, b);
    }
    case E_AND: a = ev(j, n->a, f); return j->thrown || !truthy(a) ? a : ev(j, n->b, f);
    case E_OR: a = ev(j, n->a, f); return j->thrown || truthy(a) ? a : ev(j, n->b, f);
    case E_NULLISH: a = ev(j, n->a, f); return j->thrown || !is_nullish(a) ? a : ev(j, n->b, f);
    case E_COND: a = ev(j, n->a, f); return j->thrown ? UNDEF : ev(j, truthy(a) ? n->b : n->c, f);
    case E_ASSIGN: return ev_assign(j, n, f);
    case E_SEQ: a = UNDEF; for (const struct an *q = n->a; q && !j->thrown; q = q->next) a = ev(j, q, f); return a;
    case E_DOT: case E_INDEX: case E_CALL: { jv s; int sc = 0; return ev_ref(j, n, f, &s, &sc); }
    case E_CHAIN: { jv s; int sc = 0; a = ev_ref(j, n->a, f, &s, &sc); return sc ? UNDEF : a; }
    case E_NEW:
        a = ev(j, n->a, f);
        if (j->thrown) return UNDEF;
        if (!callable(a)) return not_fn(j, n, "%s is not a constructor");
        return do_call(j, n, f, a, UNDEF, 1);
    case E_NEWT: return f->newt ? jobjv(f->newt) : UNDEF;
    case E_YIELD:
        if (n->fl) {                                         /* yield*: переглянути вкладений ітератор */
            a = ev(j, n->a, f); if (j->thrown) return UNDEF;
            jv it = call(j, get_k(j, a, j->k_iter), a, 0, 0); if (j->thrown) return UNDEF;
            for (jv in = UNDEF;;) {
                jv nx = get_k(j, it, j->k_next); if (j->thrown) return UNDEF;
                jv r = call(j, nx, it, 1, &in); if (j->thrown) return UNDEF;
                if (truthy(get_k(j, r, j->k_done))) return get_k(j, r, j->k_value);
                jv v = get_k(j, r, j->k_value); if (j->thrown) return UNDEF;
                in = yield_(j, v); if (j->thrown) return UNDEF;
            }
        }
        a = n->a ? ev(j, n->a, f) : UNDEF;
        return j->thrown ? UNDEF : yield_(j, a);
    case E_AWAIT: a = ev(j, n->a, f); return j->thrown ? UNDEF : yield_(j, a);
    case E_SUPER: return throw_err(j, ERR_SYNTAX, "'super' keyword unexpected here", 0);
    default: return throw_err(j, ERR_SYNTAX, "Unexpected expression", 0);
    }
}

static int is_my_label(struct js *j, struct jstr *const *lb, int n) { for (int i = 0; i < n; i++) if (lb[i] == j->label) return 1; return 0; }
/* Що робити циклу після тіла: 0 - далі, 1 - вийти з циклу нормально, 2 - передати r назовні */
static int after_body(struct js *j, int *r, struct jstr *const *lb, int nl) {
    if (*r == X_NORMAL) return 0;
    if (*r == X_BREAK) { if (!j->label) { *r = X_NORMAL; return 1; } return 2; }      /* break з міткою циклу обробить S_LABEL */
    if (*r == X_CONT) { if (!j->label || is_my_label(j, lb, nl)) { j->label = 0; *r = X_NORMAL; return 0; } return 2; }
    return 2;
}
static int ex_list(struct js *j, const struct an *n, struct frame *f) { int r = X_NORMAL; for (; n && r == X_NORMAL; n = n->next) r = ex(j, n, f); return r; }
static int ex_block(struct js *j, const struct scope *sc, const struct an *list, struct frame *f) {
    struct env *o = f->env, *e = 0;
    if (sc->n) f->env = e = env_new(j, (struct scope *)(uintptr_t)sc, o);
    if (sc->fdecl) hoist(j, sc, f);
    int r = ex_list(j, list, f);
    f->env = o;
    if (e) env_drop(j, e, sc);
    return r;
}
static void bind_loop(struct js *j, const struct an *d, jv v, struct frame *f) {      /* for (const x of ...) */
    if (d->op == S_VAR) assign_to(j, d->a->a, v, f, 1); else assign_to(j, d, v, f, 0);
}
struct loop { const struct an *n; struct frame *f; int r; struct jstr *const *lb; int nl; };
static int forof_cb(struct js *j, void *u, jv v) {
    struct loop *l = u;
    struct env *o = l->f->env, *e = 0;
    if (burn(j)) { l->r = X_THROW; return 1; }
    if (l->n->u.sc->n) l->f->env = e = env_new(j, l->n->u.sc, o);
    bind_loop(j, l->n->a, v, l->f);
    l->r = j->thrown ? X_THROW : ex(j, l->n->c, l->f);
    l->f->env = o;
    if (e) env_drop(j, e, l->n->u.sc);
    return after_body(j, &l->r, l->lb, l->nl);
}
static int ex_for(struct js *j, const struct an *n, struct frame *f, struct jstr *const *lb, int nl) {
    int r = X_NORMAL;
    const struct scope *sc = n->u.sc;
    struct env *o = f->env, *e = 0;
    if (n->op == S_FOROF || n->op == S_FORIN) {
        if (sc->n) f->env = e = env_new(j, n->u.sc, o);      /* TDZ: змінна циклу у виразі ще недоступна */
        jv v = ev(j, n->b, f);
        f->env = o;
        if (e) env_drop(j, e, sc);
        if (j->thrown) return X_THROW;
        struct loop l = { n, f, X_NORMAL, lb, nl };
        if (n->op == S_FOROF) { iterate(j, v, forof_cb, &l); return j->thrown ? X_THROW : l.r; }
        struct jobj *keys = arr_new(j, 8);
        if (v.t == V_STR) for (uint32_t i = 0; i < v.v.s->chars; i++) arr_push(j, keys, jstrv(num_str(j, i)));
        for (struct jobj *p = v.t == V_OBJ ? v.v.o : 0; p && !j->thrown; p = proto_get(j, p)) {
            if (p->g.cls == C_PROXY) { struct jobj *ks = own_keys(j, jobjv(p), K_KEYS); for (uint32_t i = 0; i < ks->u.a.n; i++) arr_push(j, keys, ks->u.a.v[i]); continue; }
            for (uint32_t i = 0; p->g.cls == C_ARR && i < p->u.a.n; i++) if (p->u.a.v[i].t != V_HOLE) arr_push(j, keys, jstrv(num_str(j, i)));
            uint32_t base = keys->u.a.n;
            for (uint32_t i = 0; i < p->np; i++) {
                if (!(p->p[i].fl & P_ENUM) || !p->p[i].k->interned) continue;
                int dup = 0;
                if (p != v.v.o) for (uint32_t q = 0; q < base; q++) if (str_eq(j, keys->u.a.v[q].v.s, p->p[i].k)) dup = 1;
                if (!dup) arr_push(j, keys, jstrv(p->p[i].k));
            }
        }
        for (uint32_t i = 0; i < keys->u.a.n; i++) {
            if (v.t == V_OBJ && !has_prop(j, v.v.o, keys->u.a.v[i], 0)) continue;      /* видалено під час обходу */
            if (forof_cb(j, &l, keys->u.a.v[i])) break;
        }
        return j->thrown ? X_THROW : l.r;
    }
    if (sc->n) f->env = e = env_new(j, n->u.sc, o);
    if (n->a) { if (n->a->op == S_VAR) r = ex(j, n->a, f); else ev(j, n->a, f); if (j->thrown) r = X_THROW; }
    while (r == X_NORMAL) {
        if (burn(j)) { r = X_THROW; break; }
        if (n->b->a) { jv c = ev(j, n->b->a, f); if (j->thrown) { r = X_THROW; break; } if (!truthy(c)) break; }
        r = ex(j, n->c, f);
        if (after_body(j, &r, lb, nl)) break;
        if (e && sc->captured) {                             /* замикання тіла мають бачити свою копію змінних циклу */
            struct env *c = env_new(j, n->u.sc, o);
            memcpy(c->v, e->v, sc->n * sizeof(jv));
            f->env = e = c;
        }
        if (n->b->b) { ev(j, n->b->b, f); if (j->thrown) r = X_THROW; }
    }
    f->env = o;
    if (e) env_drop(j, e, sc);
    return r;
}
static int ex_while(struct js *j, const struct an *n, struct frame *f, struct jstr *const *lb, int nl) {
    int r = X_NORMAL, first = n->op == S_DO;
    for (;;) {
        if (burn(j)) return X_THROW;
        if (!first) { jv c = ev(j, n->a, f); if (j->thrown) return X_THROW; if (!truthy(c)) return X_NORMAL; }
        first = 0;
        r = ex(j, n->b, f);
        if (after_body(j, &r, lb, nl)) return r;
    }
}
static int ex_try(struct js *j, const struct an *n, struct frame *f) {
    struct env *o = f->env;
    int r = ex(j, n->a, f);
    f->env = o;
    if (r == X_THROW && n->b && !j->fatal && !(j->co && j->co->state == 4)) {      /* 4: генератор згортають через return() */
        jv x = j->exc;
        struct env *e = 0;
        j->thrown = 0; j->exc = UNDEF;
        if (n->b->u.sc->n) f->env = e = env_new(j, n->b->u.sc, o);
        if (n->b->a) assign_to(j, n->b->a, x, f, 1);
        r = j->thrown ? X_THROW : ex(j, n->b->b, f);
        f->env = o;
        if (e) env_drop(j, e, n->b->u.sc);
    }
    if (n->c && !j->fatal) {
        jv x = j->exc, ret = j->ret; int t = j->thrown; struct jstr *lb = j->label;
        j->thrown = 0; j->label = 0;
        int q = ex(j, n->c, f);
        f->env = o;
        if (q != X_NORMAL) return q;
        j->exc = x; j->ret = ret; j->thrown = t; j->label = lb;
    }
    return r;
}
static int ex_switch(struct js *j, const struct an *n, struct frame *f) {
    jv v = ev(j, n->a, f);
    if (j->thrown) return X_THROW;
    struct env *o = f->env, *e = 0;
    if (n->u.sc->n) f->env = e = env_new(j, n->u.sc, o);
    if (n->u.sc->fdecl) hoist(j, n->u.sc, f);
    const struct an *hit = 0; int r = X_NORMAL;
    for (const struct an *c = n->b; c && !hit; c = c->next) if (!c->fl) { jv x = ev(j, c->a, f); if (j->thrown) { r = X_THROW; break; } if (strict_eq(j, v, x)) hit = c; }
    if (!hit && r == X_NORMAL) for (const struct an *c = n->b; c; c = c->next) if (c->fl) hit = c;
    for (; hit && r == X_NORMAL; hit = hit->next) r = ex_list(j, hit->b, f);
    if (r == X_BREAK && !j->label) r = X_NORMAL;
    f->env = o;
    if (e) env_drop(j, e, n->u.sc);
    return r;
}
static int ex(struct js *j, const struct an *n, struct frame *f) {
    if (deep(j)) return X_THROW;
    switch (n->op) {
    case S_EXPR: j->ret = ev(j, n->a, f); return j->thrown ? X_THROW : X_NORMAL;
    case S_VAR:
        for (const struct an *d = n->a; d; d = d->next) {
            if (!d->b && n->fl == D_VAR) continue;
            jv v = d->b ? ev(j, d->b, f) : UNDEF;
            if (!j->thrown) assign_to(j, d->a, v, f, 1);
            if (j->thrown) return X_THROW;
        }
        return X_NORMAL;
    case S_RETURN: { jv v = n->a ? ev(j, n->a, f) : UNDEF; if (j->thrown) return X_THROW; j->ret = v; return X_RETURN; }
    case S_IF: { jv c = ev(j, n->a, f); if (j->thrown) return X_THROW; if (truthy(c)) return ex(j, n->b, f); return n->c ? ex(j, n->c, f) : X_NORMAL; }
    case S_FOR: case S_FORIN: case S_FOROF: return ex_for(j, n, f, 0, 0);
    case S_WHILE: case S_DO: return ex_while(j, n, f, 0, 0);
    case S_BREAK: j->label = n->u.str; return X_BREAK;
    case S_CONT: j->label = n->u.str; return X_CONT;
    case S_THROW: { jv v = ev(j, n->a, f); if (!j->thrown) { j->exc = v; j->thrown = 1; j->line = n->line; } return X_THROW; }
    case S_TRY: return ex_try(j, n, f);
    case S_SWITCH: return ex_switch(j, n, f);
    case S_BLOCK: return ex_block(j, n->u.sc, n->a, f);
    case S_LABEL: {
        struct jstr *lb[8]; int nl = 0, r;
        while (n->op == S_LABEL) { if (nl < 8) lb[nl++] = n->u.str; n = n->a; }
        r = n->op == S_FOR || n->op == S_FORIN || n->op == S_FOROF ? ex_for(j, n, f, lb, nl) : n->op == S_WHILE || n->op == S_DO ? ex_while(j, n, f, lb, nl) : ex(j, n, f);
        if (r == X_BREAK && j->label && is_my_label(j, lb, nl)) { j->label = 0; r = X_NORMAL; }
        return r;
    }
    case S_WITH: {
        jv o = ev(j, n->a, f);
        if (!j->thrown && is_nullish(o)) throw_err(j, ERR_TYPE, "Cannot convert undefined or null to object", 0);
        if (j->thrown) return X_THROW;
        struct env *up = f->env, *e = env_new(j, n->u.sc, up);
        e->v[0] = o; f->env = e;
        int r = ex(j, n->b, f);
        f->env = up;
        return r;
    }
    case S_CLASS: { jv v = class_make(j, n->b, f); if (!j->thrown) set_var(j, n->a, f, v, 1); return j->thrown ? X_THROW : X_NORMAL; }
    default: return X_NORMAL;
    }
}

/* ================= класи ================= */
/* Поля екземпляра: [ключ, функція-значення] у прихованому масиві функції-конструктора (властивість " fields") */
static jv run_fields(struct js *j, struct jobj *cls, jv self) {
    struct prop *p = prop_find(cls, atom(j, " fields"));
    if (!p) return UNDEF;
    struct jobj *l = p->v.v.o;
    for (uint32_t i = 0; i + 1 < l->u.a.n && !j->thrown; i += 2) {
        jv v = call(j, l->u.a.v[i + 1], self, 0, 0);
        if (!j->thrown && self.t == V_OBJ) prop_def(j, self.v.o, to_key(j, l->u.a.v[i]), v, P_ALL);
    }
    return UNDEF;
}
static jv class_make(struct js *j, const struct an *n, struct frame *f) {
    jv parent = UNDEF; struct jobj *pp = j->ob_p, *fp = j->fn_p;
    struct env *o = f->env;
    f->env = env_new(j, n->u.sc, o);
    if (n->a) {
        parent = ev(j, n->a, f);
        if (!j->thrown && parent.t != V_NULL && !callable(parent)) throw_err(j, ERR_TYPE, "Class extends value is not a constructor", 0);
        if (j->thrown) { f->env = o; return UNDEF; }
        if (parent.t == V_NULL) pp = 0;
        else { jv q = get_k(j, parent, j->k_proto); pp = q.t == V_OBJ ? q.v.o : 0; fp = parent.v.o; }
    }
    struct jobj *proto = obj_new(j, C_OBJ, pp), *c = 0, *fields = 0;
    for (const struct an *m = n->b; m; m = m->next) if (m->b->op == E_FUNC && m->b->u.fn->ctor) c = make_fn(j, m->b->u.fn, f, proto).v.o;
    if (!c) {                                                /* конструктор за замовчуванням */
        c = obj_new(j, C_NATIVE, j->fn_p);
        c->u.n.fn = 0; c->u.n.magic = n->a && parent.t == V_OBJ;
        prop_def(j, c, j->k_name, jstrv(n->c->u.str), P_CONF);
        prop_def(j, c, j->k_length, jnum(0), P_CONF);
    }
    c->proto = fp; c->g.fl |= O_CTOR | (n->a && parent.t == V_OBJ ? O_DERIVED : 0) | O_SET;      /* O_SET тут: клас не можна викликати без new */
    prop_def(j, c, j->k_proto, jobjv(proto), 0);
    prop_def(j, proto, j->k_ctor, jobjv(c), P_WRITE | P_CONF);
    if (n->u.sc->n) f->env->v[0] = jobjv(c);
    for (const struct an *m = n->b; m && !j->thrown; m = m->next) {
        int kind = m->fl & 15, st = m->fl & PR_STATIC;
        struct jobj *t = st ? c : proto;
        if (m->b->op == E_FUNC && m->b->u.fn->ctor) continue;
        jv v = make_fn(j, m->b->u.fn, f, t);
        if (kind == PR_SPREAD) { call(j, v, jobjv(c), 0, 0); continue; }      /* static { } */
        struct jstr *k = m->fl & PR_COMP ? to_key(j, ev(j, m->a, f)) : m->a->u.str;
        if (j->thrown) break;
        jv hole = { V_HOLE, { .u = 0 } };
        if (m->fl & PR_FIELD) {
            if (st) { jv x = call(j, v, jobjv(c), 0, 0); if (!j->thrown) prop_def(j, c, k, x, P_ALL); continue; }
            if (!fields) { fields = arr_new(j, 4); prop_def(j, c, atom(j, " fields"), jobjv(fields), 0); }
            arr_push(j, fields, (jv){ k->interned ? V_STR : V_SYM, { .s = k } }); arr_push(j, fields, v);
        } else if (kind == PR_GET) acc_def(j, t, k, v, hole, P_CONF);
        else if (kind == PR_SET) acc_def(j, t, k, hole, v, P_CONF);
        else prop_def(j, t, k, v, P_WRITE | P_CONF);
    }
    f->env = o;
    return j->thrown ? UNDEF : jobjv(c);
}

/* ================= виклики ================= */
static jv run_body(struct js *j, struct fn *fn, struct frame *f) {      /* область уже створено, параметри - в f->argv */
    struct env *e = f->env;
    if (fn->args_slot >= 0) { struct jobj *a = arr_new(j, (uint32_t)f->argc); memcpy(a->u.a.v, f->argv, (size_t)f->argc * sizeof(jv)); a->u.a.n = (uint32_t)f->argc; e->v[fn->args_slot] = jobjv(a); }
    if (fn->simple) { int i = 0; for (const struct an *p = fn->params; p; p = p->next, i++) if (i < f->argc) e->v[i] = f->argv[i]; }
    else {
        int i = 0;
        for (const struct an *p = fn->params; p && !j->thrown; p = p->next, i++) {
            if (p->op == E_SPREAD) { struct jobj *r = arr_new(j, 4); for (; i < f->argc; i++) arr_push(j, r, f->argv[i]); assign_to(j, p->a, jobjv(r), f, 1); }
            else assign_to(j, p, i < f->argc ? f->argv[i] : UNDEF, f, 1);
        }
    }
    if (j->thrown) return UNDEF;
    if (fn->sc->fdecl) hoist(j, fn->sc, f);
    if (fn->expr) return ev(j, fn->body, f);
    int r = ex_list(j, fn->body, f);
    jv v = r == X_RETURN ? j->ret : UNDEF;
    j->ret = UNDEF;
    return v;
}
static jv start_coro(struct js *j, struct jobj *fo, jv self, int argc, jv *argv);
static jv invoke(struct js *j, struct jobj *fo, jv *self, int argc, jv *argv, struct jobj *newt) {
    struct fn *fn = fo->u.f.fn;
    if (burn(j) || deep(j)) return UNDEF;
    if (fn->gen || fn->async) return start_coro(j, fo, fn->arrow ? fo->u.f.self : *self, argc, argv);
    struct frame f;
    f.self = fn->arrow ? fo->u.f.self : *self; f.fn = fo; f.newt = newt; f.argc = argc; f.argv = argv; f.up = j->fr; f.line = 0;
    if (!fn->arrow && !newt && f.self.t == V_UNDEF && !(fo->g.fl & O_SET) && !fn->method) f.self = jobjv(j->global);      /* нестрогий режим: this - window */
    struct env *e = f.env = env_new(j, fn->sc, fo->u.f.env);
    const char *file = j->name;
    j->name = fn->file; j->fr = &f;
    jv r = run_body(j, fn, &f);
    j->fr = f.up;
    if (!j->thrown) j->name = file;                          /* при помилці лишаємо місце, де вона сталась */
    env_drop(j, e, fn->sc);
    *self = f.self;
    return r;
}
jv call(struct js *j, jv fv, jv self, int argc, jv *argv) {
    if (j->thrown) return UNDEF;
    if (!callable(fv)) return throw_err(j, ERR_TYPE, "Value is not a function", 0);
    struct jobj *f = fv.v.o;
    if (f->g.cls == C_PROXY) {
        jv t = px_trap(j, f, "apply");
        if (j->thrown) return UNDEF;
        if (t.t != V_OBJ) return call(j, f->u.b.fn, self, argc, argv);
        struct jobj *a = arr_new(j, 4);
        for (int i = 0; i < argc; i++) arr_push(j, a, argv[i]);
        jv v[3] = { f->u.b.fn, self, jobjv(a) };
        return call(j, t, f->u.b.self, 3, v);
    }
    if (f->g.cls == C_FUNC) { if (f->g.fl & O_SET) return throw_err(j, ERR_TYPE, "Class constructor cannot be invoked without 'new'", 0); return invoke(j, f, &self, argc, argv, 0); }
    if (deep(j)) return UNDEF;
    if (f->g.cls == C_NATIVE) return f->u.n.fn ? f->u.n.fn(j, self, argc, argv, f->u.n.magic) : throw_err(j, ERR_TYPE, "Class constructor cannot be invoked without 'new'", 0);
    struct jobj *a = arr_new(j, 8);
    for (uint32_t i = 0; i < f->u.b.args->u.a.n; i++) arr_push(j, a, f->u.b.args->u.a.v[i]);
    for (int i = 0; i < argc; i++) arr_push(j, a, argv[i]);
    return call(j, f->u.b.fn, f->u.b.self, (int)a->u.a.n, a->u.a.v);
}
jv construct(struct js *j, jv fv, int argc, jv *argv, jv newt) {
    if (j->thrown || deep(j)) return UNDEF;
    if (!callable(fv)) return throw_err(j, ERR_TYPE, "Value is not a constructor", 0);
    struct jobj *f = fv.v.o;
    if (f->g.cls == C_PROXY) {
        jv t = px_trap(j, f, "construct");
        if (j->thrown) return UNDEF;
        if (t.t != V_OBJ) return construct(j, f->u.b.fn, argc, argv, newt.v.o == f ? f->u.b.fn : newt);
        struct jobj *a = arr_new(j, 4);
        for (int i = 0; i < argc; i++) arr_push(j, a, argv[i]);
        jv v[3] = { f->u.b.fn, jobjv(a), newt }, r = call(j, t, f->u.b.self, 3, v);
        return j->thrown || r.t == V_OBJ ? r : throw_err(j, ERR_TYPE, "proxy [[Construct]] must return an object", 0);
    }
    if (f->g.cls == C_BOUND) {
        struct jobj *a = arr_new(j, 8);
        for (uint32_t i = 0; i < f->u.b.args->u.a.n; i++) arr_push(j, a, f->u.b.args->u.a.v[i]);
        for (int i = 0; i < argc; i++) arr_push(j, a, argv[i]);
        return construct(j, f->u.b.fn, (int)a->u.a.n, a->u.a.v, newt.v.o == f ? f->u.b.fn : newt);
    }
    if (!(f->g.fl & O_CTOR)) return throw_err(j, ERR_TYPE, "This function is not a constructor", 0);
    jv self;
    if (f->g.cls == C_NATIVE) {
        if (!f->u.n.fn) {                                    /* клас без constructor() */
            if (f->u.n.magic) self = construct(j, jobjv(f->proto), argc, argv, newt);
            else { jv p = get_k(j, newt, j->k_proto); self = jobjv(obj_new(j, C_OBJ, p.t == V_OBJ ? p.v.o : j->ob_p)); }
            if (!j->thrown) run_fields(j, f, self);
            return self;
        }
        self = f->u.n.fn(j, (jv){ V_TDZ, { .u = 0 } }, argc, argv, f->u.n.magic);      /* self = TDZ - ознака виклику через new */
        if (!j->thrown && self.t == V_OBJ && newt.t == V_OBJ && newt.v.o != f) { jv p = get_k(j, newt, j->k_proto); if (p.t == V_OBJ) self.v.o->proto = p.v.o; }
        return self;
    }
    if (f->g.fl & O_DERIVED) self = (jv){ V_TDZ, { .u = 0 } };
    else {
        jv p = get_k(j, newt, j->k_proto);
        self = jobjv(obj_new(j, C_OBJ, p.t == V_OBJ ? p.v.o : j->ob_p));
        run_fields(j, f, self);
    }
    jv r = invoke(j, f, &self, argc, argv, newt.v.o);
    if (j->thrown) return UNDEF;
    if (r.t == V_OBJ) return r;
    if (self.t == V_TDZ) return throw_err(j, ERR_REF, "Must call super constructor in derived class before returning", 0);
    return self;
}

/* ================= генератори та async ================= */
static void co_entry(void) __attribute__((noreturn, used));
static struct js *co_js;                                     /* рушій один на задачу; потрібен лише на мить запуску */
static void co_entry(void) {
    struct js *j = co_js;
    struct coro *c = j->co;
    jv r = UNDEF;
    if (c->mode == 0) r = run_body(j, c->fr.fn->u.f.fn, &c->fr);
    else if (c->mode == 1) { j->exc = c->in; j->thrown = 1; }
    else r = c->in;
    c->out = r; c->state = 3;                                /* завершено */
    void *dead;
    js_switch(&dead, c->back);
    __builtin_unreachable();
}
static jv start_coro(struct js *j, struct jobj *fo, jv self, int argc, jv *argv) {
    struct fn *fn = fo->u.f.fn;
    if (fn->gen && fn->async) return throw_err(j, ERR_TYPE, "Async generators are not supported", 0);
    if (j->ncoro >= CO_MAX) { if (!j->gc_off) gc_run(j); if (j->ncoro >= CO_MAX) return throw_err(j, ERR_RANGE, "Too many suspended functions", 0); }
    jv pr = fn->gen ? get_k(j, jobjv(fo), j->k_proto) : UNDEF;
    struct jobj *g = obj_new(j, C_GEN, pr.t == V_OBJ ? pr.v.o : j->gen_p);
    struct jobj *a = arr_new(j, (uint32_t)argc);
    memcpy(a->u.a.v, argv, (size_t)argc * sizeof(jv)); a->u.a.n = (uint32_t)argc;
    struct env *e = env_new(j, fn->sc, fo->u.f.env);
    struct coro *c = pool_alloc(&j->pool, sizeof *c);
    c->obj = g; c->args = a; c->fr.self = self; c->fr.fn = fo; c->fr.env = e; c->fr.argc = argc; c->fr.argv = a->u.a.v;
    if (!fn->arrow && self.t == V_UNDEF && !fn->method) c->fr.self = jobjv(j->global);
    g->u.co = c; c->next = j->coros; j->coros = c; j->ncoro++;
    if (fn->gen) return jobjv(g);
    jv drv = get_k(j, jobjv(j->priv), atom(j, "async")), gv = jobjv(g);      /* async: крокує і повертає Promise (jslib.js) */
    return call(j, drv, UNDEF, 1, &gv);
}
static jv yield_(struct js *j, jv v) {                      /* віддати v тому, хто викликав next(), і заснути */
    struct coro *c = j->co;
    if (!c) return throw_err(j, ERR_SYNTAX, "yield outside of a generator", 0);
    c->out = v; c->state = 1;
    js_switch(&c->sp, c->back);
    v = c->in; c->in = UNDEF;
    if (c->mode == 1) { j->exc = v; j->thrown = 1; return UNDEF; }
    if (c->mode == 2) { j->exc = v; j->thrown = 1; c->state = 4; return UNDEF; }      /* return(): розкрутити стек, виконавши finally */
    return v;
}
jv co_resume(struct js *j, struct jobj *g, int mode, jv v) {
    struct coro *c = g->u.co;
    struct jobj *r = obj_new(j, C_OBJ, j->ob_p);
    int done = 1; jv out = UNDEF;
    if (c && (c->state == 2 || c->state == 4)) return throw_err(j, ERR_TYPE, "Generator is already running", 0);
    if (!c || c->state == 3) { if (mode == 1) { j->exc = v; j->thrown = 1; return UNDEF; } if (mode == 2) out = v; }
    else {
        struct coro *up = j->co; uintptr_t lim = j->stack_lim;
        int was = c->state;
        c->mode = mode; c->in = v; c->state = 2;
        if (!was) {
            if (!(c->stack = kmalloc(CO_STACK))) trap_go(*j->pool.trap);
            uintptr_t *sp = (uintptr_t *)(((uintptr_t)c->stack + CO_STACK) & ~(uintptr_t)15);
            *--sp = 0; *--sp = (uintptr_t)co_entry;          /* після ret: RSP % 16 == 8, як одразу після call */
            for (int i = 0; i < 6; i++) *--sp = 0;
            c->sp = sp;
        }
        struct frame *fr = j->fr;
        c->fr.up = fr; j->fr = &c->fr;
        j->co = c; c->up = up; co_js = j; j->stack_lim = (uintptr_t)c->stack + 16384;      /* запас для вбудованих функцій */
        js_switch(&c->back, c->sp);
        j->co = up; c->up = 0; j->stack_lim = lim; j->fr = fr; c->fr.up = 0;
        out = c->out; c->out = UNDEF;
        int ret = mode == 2 && j->thrown && c->state != 1;
        if (c->state == 3 || j->thrown) { c->state = 3; kfree(c->stack); c->stack = 0; c->sp = 0; c->fr.env = 0; c->args = 0; if (ret) { out = j->exc; j->thrown = 0; j->exc = UNDEF; } }
        else done = 0;
        if (j->thrown) return UNDEF;
    }
    prop_def(j, r, j->k_value, out, P_ALL);
    prop_def(j, r, j->k_done, jbool(done), P_ALL);
    return jobjv(r);
}

/* ================= ітерація ================= */
int iterate(struct js *j, jv it, int (*f)(struct js *j, void *u, jv v), void *u) {
    if (is_cls(it, C_ARR) && it.v.o->proto == j->arr_p) {
        for (uint32_t i = 0; i < it.v.o->u.a.n; i++) { jv v = it.v.o->u.a.v[i]; if (f(j, u, v.t == V_HOLE ? UNDEF : v) || j->thrown) return 1; }
        return 0;
    }
    if (it.t == V_STR) {
        const char *s = str_c(j, it.v.s);
        for (uint32_t i = 0; i < it.v.s->len;) { uint32_t e = i + 1; while (e < it.v.s->len && ((uint8_t)s[e] & 0xC0) == 0x80) e++; if (f(j, u, jstrv(str_new(j, s + i, e - i))) || j->thrown) return 1; i = e; }
        return 0;
    }
    jv m = is_nullish(it) ? UNDEF : get_k(j, it, j->k_iter);
    if (j->thrown) return 1;
    if (!callable(m)) { throw_err(j, ERR_TYPE, it.t == V_UNDEF ? "undefined is not iterable" : it.t == V_NULL ? "null is not iterable" : "Object is not iterable", 0); return 1; }
    jv o = call(j, m, it, 0, 0);
    if (j->thrown) return 1;
    jv nx = get_k(j, o, j->k_next);
    while (!j->thrown) {
        jv r = is_cls(o, C_GEN) ? co_resume(j, o.v.o, 0, UNDEF) : call(j, nx, o, 0, 0);
        if (j->thrown) return 1;
        if (r.t != V_OBJ) { throw_err(j, ERR_TYPE, "Iterator result is not an object", 0); return 1; }
        if (truthy(get_k(j, r, j->k_done))) return 0;
        jv v = get_k(j, r, j->k_value);
        if (j->thrown) return 1;
        if (f(j, u, v) || j->thrown) {                       /* вихід достроково: дати ітератору прибрати за собою */
            jv x = j->exc; int t = j->thrown;
            j->thrown = 0;
            jv rf = get_k(j, o, j->k_return);
            if (callable(rf)) call(j, rf, o, 0, 0);
            if (t) { j->exc = x; j->thrown = t; }
            return 1;
        }
    }
    return 1;
}

/* ================= запуск ================= */
jv run_program(struct js *j, const char *src, uint32_t n, const char *name) {
    char *copy = pool_strn(&j->pool, src, n);                 /* текст потрібен і після розбору: Function.toString */
    const char *on = j->name;
    j->name = pool_strn(&j->pool, name, strlen(name));
    struct fn *fn = js_parse(j, copy, n, 0);
    if (!fn) return UNDEF;
    struct frame f; memset(&f, 0, sizeof f);
    f.self = jobjv(j->global);
    for (uint32_t i = 0; i < fn->sc->n; i++) if (!prop_find(j->global, fn->sc->names[i])) prop_def(j, j->global, fn->sc->names[i], UNDEF, P_ENUM | P_WRITE);
    f.up = j->fr; j->fr = &f;
    hoist(j, fn->sc, &f);
    j->ret = UNDEF;
    int r = ex_list(j, fn->body, &f);
    j->fr = f.up;
    jv v = r == X_THROW ? UNDEF : j->ret;
    j->name = on;
    return v;
}
