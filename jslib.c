/* Вбудована бібліотека JavaScript: те, що мусить бути швидким або не записується самою мовою. Решта - у jslib.js. */
#include "jsint.h"

#define ARG(i) ((i) < argc ? argv[i] : UNDEF)
#define FN(name) static jv name(struct js *j, jv self, int argc, jv *argv, int magic)
#define UNUSED (void)j, (void)self, (void)argc, (void)argv, (void)magic

/* ================= реєстрація ================= */
struct jobj *new_native(struct js *j, const char *name, jnative f, int magic, int len) {
    struct jobj *o = obj_new(j, C_NATIVE, j->fn_p);
    o->u.n.fn = f; o->u.n.magic = magic;
    prop_def(j, o, j->k_name, jstrv(atom(j, name)), P_CONF);
    prop_def(j, o, j->k_length, jnum(len), P_CONF);
    return o;
}
void def_fn(struct js *j, struct jobj *o, const char *name, jnative f, int magic, int len) { prop_def(j, o, atom(j, name), jobjv(new_native(j, name, f, magic, len)), P_WRITE | P_CONF); }
struct def { const char *n; jnative f; int16_t magic, len; };
static void defs(struct js *j, struct jobj *o, const struct def *d, int n) { for (int i = 0; i < n; i++) def_fn(j, o, d[i].n, d[i].f, d[i].magic, d[i].len); }
#define DEFS(o, t) defs(j, o, t, (int)(sizeof t / sizeof t[0]))
static struct jobj *ctor(struct js *j, const char *name, jnative f, int magic, int len, struct jobj *proto) {
    struct jobj *c = new_native(j, name, f, magic, len);
    c->g.fl |= O_CTOR;
    prop_def(j, c, j->k_proto, jobjv(proto), 0);
    prop_def(j, proto, j->k_ctor, jobjv(c), P_WRITE | P_CONF);
    prop_def(j, j->global, atom(j, name), jobjv(c), P_WRITE | P_CONF);
    return c;
}

/* ================= рядок, що росте (у пулі: не загубиться при нестачі пам'яті) ================= */
struct jb { struct js *j; char *p; uint32_t n, cap; };
static void jb_add(struct jb *b, const char *s, uint32_t n) {
    if (b->n + n > b->cap) {
        uint32_t c = b->cap ? b->cap : 128;
        while (c < b->n + n) c *= 2;
        char *q = pool_alloc(&b->j->pool, c);
        memcpy(q, b->p, b->n);
        pool_free(&b->j->pool, b->p, b->cap);
        b->p = q; b->cap = c;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
}
static void jb_z(struct jb *b, const char *s) { jb_add(b, s, (uint32_t)strlen(s)); }
static void jb_s(struct jb *b, struct jstr *s) { jb_add(b, str_c(b->j, s), s->len); }
static jv jb_end(struct jb *b) { struct jstr *s = str_new(b->j, b->p ? b->p : "", b->n); pool_free(&b->j->pool, b->p, b->cap); b->p = 0; return jstrv(s); }

/* ================= Math ================= */
static double floor_(double d) { if (d != d || d >= 4503599627370496.0 || d <= -4503599627370496.0 || d == 0) return d; double i = (double)(int64_t)d; return i > d ? i - 1 : i; }
static double ceil_(double d) { double r = -floor_(-d); return r; }
static long double x_log2(long double x) { long double r; __asm__("fyl2x" : "=t"(r) : "0"(x), "u"(1.0L) : "st(1)"); return r; }
static long double x_exp2(long double y) {
    if (y > 20000) return __builtin_infl();
    if (y < -20000) return 0;
    long double n = (long double)(int64_t)(y + (y < 0 ? -0.5L : 0.5L)), f = y - n;
    __asm__("f2xm1" : "+t"(f));
    f += 1;
    __asm__("fscale" : "+t"(f) : "u"(n));
    return f;
}
static double sqrt_(double d) { double r; __asm__("sqrtsd %1, %0" : "=x"(r) : "x"(d)); return r; }
double js_pow(double a, double b) {
    if (b != b) return b;
    if (b == 0) return 1;
    if (a != a) return a;
    if ((a == 1 || a == -1) && b - b != 0) return __builtin_nan("");
    if (b == floor_(b) && b >= -64 && b <= 64) { long double r = 1, x = a; int n = (int)(b < 0 ? -b : b); for (; n; n >>= 1, x *= x) if (n & 1) r *= x; return (double)(b < 0 ? 1 / r : r); }
    if (b == 0.5 && a - a == 0) return sqrt_(a + 0.0);
    int odd = b == floor_(b) && __builtin_fabs(b) < 9007199254740992.0 && ((int64_t)b & 1), neg = __builtin_signbit(a) != 0;
    double m = __builtin_fabs(a), r;
    if (neg && b != floor_(b) && m - m == 0 && m != 0) return __builtin_nan("");
    if (m == 0) r = b < 0 ? __builtin_inf() : 0;
    else if (m - m != 0) r = b < 0 ? 0 : m;
    else if (b - b != 0) r = (m > 1) == (b > 0) ? __builtin_inf() : 0;
    else r = (double)x_exp2((long double)b * x_log2(m));
    return neg && odd ? -r : r;
}
static uint32_t rnd(struct js *j) { uint32_t x = j->seed; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return j->seed = x; }
enum { M_ABS, M_FLOOR, M_CEIL, M_ROUND, M_TRUNC, M_SIGN, M_SQRT, M_CBRT, M_EXP, M_LOG, M_LOG2, M_LOG10, M_SIN, M_COS, M_TAN, M_ATAN, M_ASIN, M_ACOS, M_POW, M_ATAN2, M_MAX, M_MIN, M_HYPOT, M_RANDOM, M_IMUL, M_LOG1P, M_EXPM1, M_SINH, M_COSH, M_TANH, M_CLZ, M_FROUND };
static double atan2_(double y, double x) { long double r; __asm__("fpatan" : "=t"(r) : "0"((long double)x), "u"((long double)y) : "st(1)"); return (double)r; }
FN(math) {
    UNUSED;
    static const long double l2e = 1.4426950408889634073599L, ln2 = 0.6931471805599453094172L;
    double x = argc ? to_num(j, argv[0]) : __builtin_nan(""), y;
    long double t = x;
    if (j->thrown) return UNDEF;
    switch (magic) {
    case M_ABS: return jnum(__builtin_fabs(x));
    case M_FLOOR: return jnum(floor_(x));
    case M_CEIL: return jnum(ceil_(x));
    case M_ROUND: return jnum(x != x || __builtin_fabs(x) >= 4503599627370496.0 ? x : __builtin_copysign(floor_(x + 0.5), x));
    case M_TRUNC: return jnum(x < 0 ? ceil_(x) : floor_(x));
    case M_SIGN: return jnum(x > 0 ? 1 : x < 0 ? -1 : x);
    case M_SQRT: return jnum(sqrt_(x));
    case M_CBRT: return jnum(x == 0 || x - x != 0 ? x : __builtin_copysign((double)x_exp2(x_log2(__builtin_fabs(x)) / 3), x));
    case M_EXP: return jnum(x != x ? x : (double)x_exp2(t * l2e));
    case M_EXPM1: return jnum(x != x ? x : (double)(x_exp2(t * l2e) - 1));
    case M_LOG: case M_LOG2: case M_LOG10: case M_LOG1P:
        if (magic == M_LOG1P) t += 1;
        if (!(t >= 0)) return jnum(__builtin_nan(""));
        if (t == 0) return jnum(-__builtin_inf());
        if (t - t != 0) return jnum((double)t);
        t = x_log2(t);
        return jnum((double)(magic == M_LOG2 ? t : magic == M_LOG10 ? t * 0.3010299956639811952137L : t * ln2));
    case M_SIN: if (x - x != 0) return jnum(__builtin_nan("")); __asm__("fsin" : "+t"(t)); return jnum((double)t);
    case M_COS: if (x - x != 0) return jnum(__builtin_nan("")); __asm__("fcos" : "+t"(t)); return jnum((double)t);
    case M_TAN: { if (x - x != 0) return jnum(__builtin_nan("")); long double c = t; __asm__("fsin" : "+t"(t)); __asm__("fcos" : "+t"(c)); return jnum((double)(t / c)); }
    case M_ATAN: return jnum(x != x ? x : atan2_(x, 1));
    case M_ASIN: return jnum(!(x >= -1 && x <= 1) ? __builtin_nan("") : atan2_(x, sqrt_((1 - x) * (1 + x))));
    case M_ACOS: return jnum(!(x >= -1 && x <= 1) ? __builtin_nan("") : atan2_(sqrt_((1 - x) * (1 + x)), x));
    case M_SINH: return jnum((double)((x_exp2(t * l2e) - x_exp2(-t * l2e)) / 2));
    case M_COSH: return jnum((double)((x_exp2(t * l2e) + x_exp2(-t * l2e)) / 2));
    case M_TANH: { if (x > 20) return jnum(1); if (x < -20) return jnum(-1); long double a = x_exp2(t * l2e), b = x_exp2(-t * l2e); return jnum((double)((a - b) / (a + b))); }
    case M_POW: y = to_num(j, ARG(1)); return jnum(js_pow(x, y));
    case M_ATAN2: y = to_num(j, ARG(1)); return jnum(x != x || y != y ? __builtin_nan("") : atan2_(x, y));
    case M_MAX: case M_MIN: {
        double r = magic == M_MAX ? -__builtin_inf() : __builtin_inf();
        for (int i = 0; i < argc; i++) { y = to_num(j, argv[i]); if (y != y) return jnum(y); if (magic == M_MAX ? y > r : y < r) r = y; }
        return jnum(r);
    }
    case M_HYPOT: { long double s = 0; for (int i = 0; i < argc; i++) { y = to_num(j, argv[i]); s += (long double)y * y; } __asm__("fsqrt" : "+t"(s)); return jnum((double)s); }
    case M_RANDOM: return jnum(((double)rnd(j) * 1048576.0 + (rnd(j) >> 12)) / 4503599627370496.0);
    case M_IMUL: return jnum((int32_t)((uint32_t)to_i32(j, ARG(0)) * (uint32_t)to_i32(j, ARG(1))));
    case M_CLZ: { uint32_t v = (uint32_t)to_i32(j, ARG(0)); return jnum(v ? __builtin_clz(v) : 32); }
    case M_FROUND: return jnum((double)(float)x);
    default: return UNDEF;
    }
}

/* ================= Object ================= */
static jv o_keys(struct js *j, jv self, int argc, jv *argv, int magic);
static struct jobj *to_arr(struct js *j, jv v);
static struct jobj *want_obj(struct js *j, jv v) { if (v.t == V_OBJ) return v.v.o; throw_err(j, ERR_TYPE, "Object expected", 0); return 0; }
FN(o_getdesc);
struct jobj *own_keys(struct js *j, jv v, int which) {      /* Proxy: пастка ownKeys або ключі цілі */
    if (!is_cls(v, C_PROXY)) { jv r = o_keys(j, UNDEF, 1, &v, which); return r.t == V_OBJ ? r.v.o : arr_new(j, 1); }
    struct jobj *o = v.v.o, *r = arr_new(j, 8), *all;
    jv t = px_trap(j, o, "ownKeys"), d = px_trap(j, o, "getOwnPropertyDescriptor");
    if (j->thrown) return r;
    if (t.t != V_OBJ && d.t != V_OBJ) return own_keys(j, o->u.b.fn, which);
    if (t.t == V_OBJ) { jv l = call(j, t, o->u.b.self, 1, &o->u.b.fn); if (j->thrown) return r; all = to_arr(j, l); }
    else all = own_keys(j, o->u.b.fn, which == K_SYMS ? K_SYMS : K_NAMES);
    for (uint32_t i = 0; i < all->u.a.n && !j->thrown; i++) {
        jv k = all->u.a.v[i];
        if ((k.t == V_SYM) != (which == K_SYMS)) continue;
        if (which == K_KEYS) { jv a[2] = { v, k }, ds = o_getdesc(j, UNDEF, 2, a, 0); if (ds.t != V_OBJ || !truthy(get_k(j, ds, atom(j, "enumerable")))) continue; }
        arr_push(j, r, k);
    }
    return r;
}
FN(o_keys) {
    UNUSED;
    struct jobj *r = arr_new(j, 8), *o;
    jv v = ARG(0);
    if (is_nullish(v)) return throw_err(j, ERR_TYPE, "Cannot convert undefined or null to object", 0);
    if (v.t == V_STR) { for (uint32_t i = 0; i < v.v.s->chars; i++) arr_push(j, r, jstrv(num_str(j, i))); return jobjv(r); }
    if (v.t != V_OBJ) return jobjv(r);
    if (is_cls(v, C_PROXY)) return jobjv(own_keys(j, v, magic));
    o = v.v.o;
    if (magic != K_SYMS && o->g.cls == C_ARR) for (uint32_t i = 0; i < o->u.a.n; i++) if (o->u.a.v[i].t != V_HOLE) arr_push(j, r, jstrv(num_str(j, i)));
    uint32_t start = r->u.a.n, nums = 0, x;
    for (int pass = 0; pass < 2; pass++) for (uint32_t i = 0; i < o->np; i++) {      /* цілі ключі йдуть першими, за зростанням */
        struct jstr *k = o->p[i].k;
        if ((magic == K_SYMS) == k->interned || (magic == K_KEYS && !(o->p[i].fl & P_ENUM)) || (k->len && k->s[0] == ' ' && !(o->p[i].fl))) continue;
        int num = arr_index(k, &x);
        if (num != !pass) continue;
        arr_push(j, r, (jv){ k->interned ? V_STR : V_SYM, { .s = k } });
        if (num) nums++;
    }
    for (uint32_t i = start + 1; i < start + nums; i++) for (uint32_t q = i; q > start; q--) { uint32_t a, b; arr_index(r->u.a.v[q - 1].v.s, &a); arr_index(r->u.a.v[q].v.s, &b); if (a <= b) break; jv t = r->u.a.v[q]; r->u.a.v[q] = r->u.a.v[q - 1]; r->u.a.v[q - 1] = t; }
    if (magic == K_NAMES && o->g.cls == C_ARR) arr_push(j, r, jstrv(j->k_length));
    return jobjv(r);
}
FN(o_create) {
    UNUSED;
    jv p = ARG(0);
    if (p.t != V_OBJ && p.t != V_NULL) return throw_err(j, ERR_TYPE, "Object prototype may only be an Object or null", 0);
    return jobjv(obj_new(j, C_OBJ, p.t == V_OBJ ? p.v.o : 0));
}
FN(o_defprop) {
    UNUSED;
    struct jobj *o = want_obj(j, ARG(0)), *d;
    if (!o || !(d = want_obj(j, ARG(2)))) return UNDEF;
    struct jstr *k = to_key(j, ARG(1));
    jv dv = argv[2];
    if (o->g.cls == C_PROXY) {
        jv t = px_trap(j, o, "defineProperty"), a[3] = { o->u.b.fn, k->interned ? jstrv(k) : (jv){ V_SYM, { .s = k } }, dv };
        if (j->thrown) return UNDEF;
        if (t.t != V_OBJ) o_defprop(j, UNDEF, 3, a, 0); else if (!truthy(call(j, t, o->u.b.self, 3, a)) && !j->thrown) throw_err(j, ERR_TYPE, "'defineProperty' on proxy: trap returned falsish", 0);
        return argv[0];
    }
    struct prop *old = prop_find(o, k);
    int fl = old ? old->fl & P_ALL : 0; uint32_t ix;
    static const char *const nm[3] = { "enumerable", "writable", "configurable" };
    if (j->thrown) return UNDEF;
    if (!old && (o->g.fl & (O_NOEXT | O_FROZEN))) return throw_err(j, ERR_TYPE, "Cannot define property, object is not extensible", 0);
    for (int i = 0; i < 3; i++) { struct jstr *a = atom(j, nm[i]); if (has_prop(j, d, jstrv(a), 0)) { if (truthy(get_k(j, dv, a))) fl |= 1 << i; else fl &= ~(1 << i); } }
    int g = has_prop(j, d, jstrv(j->k_get), 0), s = has_prop(j, d, jstrv(j->k_set), 0);
    jv hole = { V_HOLE, { .u = 0 } };
    if (j->thrown) return UNDEF;
    old = prop_find(o, k);
    if (old && (!(old->fl & P_CONF) || (o->g.fl & O_FROZEN))) {      /* непереналаштовувану можна "визначити" лише так само або зробити незаписуваною */
        int was = old->fl, acc = was & P_ACC, bad = ((fl & P_CONF) && !(was & P_CONF)) || ((fl ^ was) & P_ENUM);
        if (o->g.fl & O_FROZEN) was &= ~P_WRITE;
        if (acc) {
            struct jobj *a = old->v.v.o;
            bad |= has_prop(j, d, jstrv(j->k_value), 0) || (g && !strict_eq(j, get_k(j, dv, j->k_get), a->u.a.v[0])) || (s && !strict_eq(j, get_k(j, dv, j->k_set), a->u.a.v[1]));
        } else bad |= g || s || (!(was & P_WRITE) && ((fl & P_WRITE && !(o->g.fl & O_FROZEN)) || (has_prop(j, d, jstrv(j->k_value), 0) && !same_zero(j, get_k(j, dv, j->k_value), old->v))));
        if (j->thrown) return UNDEF;
        if (bad) return throw_err(j, ERR_TYPE, "Cannot redefine property '%s'", k->s);
        if (o->g.fl & O_FROZEN) return argv[0];
    }
    if (g || s) { jv gv = g ? get_k(j, dv, j->k_get) : hole, sv = s ? get_k(j, dv, j->k_set) : hole; if (!j->thrown) acc_def(j, o, k, gv, sv, fl & ~P_WRITE); return argv[0]; }
    int hv = has_prop(j, d, jstrv(j->k_value), 0);
    jv v = hv ? get_k(j, dv, j->k_value) : UNDEF;
    if (j->thrown) return UNDEF;
    if (o->g.cls == C_ARR && (arr_index(k, &ix) || k == j->k_length)) { if (hv) set_k(j, argv[0], k, v); return argv[0]; }
    old = prop_find(o, k);
    if (old && !hv) { if (old->fl & P_ACC) fl = (fl & ~P_WRITE) | P_ACC; old->fl = (uint8_t)fl; return argv[0]; }
    prop_def(j, o, k, v, fl);
    return argv[0];
}
FN(o_getdesc) {
    UNUSED;
    if (is_nullish(ARG(0))) return throw_err(j, ERR_TYPE, "Cannot convert undefined or null to object", 0);
    if (argv[0].t != V_OBJ) return UNDEF;
    if (is_cls(argv[0], C_PROXY)) {
        struct jobj *q = argv[0].v.o; jv t = px_trap(j, q, "getOwnPropertyDescriptor"), a[2] = { q->u.b.fn, ARG(1) };
        if (j->thrown) return UNDEF;
        if (a[1].t != V_SYM) a[1] = jstrv(to_key(j, a[1]));
        return t.t == V_OBJ ? call(j, t, q->u.b.self, 2, a) : o_getdesc(j, UNDEF, 2, a, 0);
    }
    struct jobj *o = argv[0].v.o, *r; struct jstr *k = to_key(j, ARG(1)); struct prop *p = prop_find(o, k); uint32_t i; int fl = P_ALL; jv v = UNDEF;
    if (j->thrown) return UNDEF;
    if (!p) { if (o->g.cls != C_ARR || !((arr_index(k, &i) && i < o->u.a.n && o->u.a.v[i].t != V_HOLE) || k == j->k_length)) return UNDEF; v = get_k(j, argv[0], k); if (k == j->k_length) fl = P_WRITE; }
    else { fl = p->fl; v = p->v; }
    r = obj_new(j, C_OBJ, j->ob_p);
    if (fl & P_ACC) { struct jobj *a = v.v.o; prop_def(j, r, j->k_get, a->u.a.v[0], P_ALL); prop_def(j, r, j->k_set, a->u.a.v[1], P_ALL); }
    else { prop_def(j, r, j->k_value, v, P_ALL); prop_def(j, r, atom(j, "writable"), jbool(fl & P_WRITE), P_ALL); }
    prop_def(j, r, atom(j, "enumerable"), jbool(fl & P_ENUM), P_ALL); prop_def(j, r, atom(j, "configurable"), jbool(fl & P_CONF), P_ALL);
    return jobjv(r);
}
FN(o_getproto) {
    UNUSED;
    jv v = ARG(0);
    struct jobj *p = v.t == V_OBJ ? proto_get(j, v.v.o) : v.t == V_STR ? j->str_p : v.t == V_NUM ? j->num_p : v.t == V_BOOL ? j->bool_p : 0;
    if (is_nullish(v)) return throw_err(j, ERR_TYPE, "Cannot convert undefined or null to object", 0);
    return p ? jobjv(p) : JNULL;
}
FN(o_setproto) {
    UNUSED;
    jv p = ARG(1);
    if (argc < 2 || argv[0].t != V_OBJ) return ARG(0);
    if (is_cls(argv[0], C_PROXY)) { jv a[2] = { argv[0].v.o->u.b.fn, p }; o_setproto(j, UNDEF, 2, a, 0); return argv[0]; }
    for (struct jobj *q = p.t == V_OBJ ? p.v.o : 0; q; q = q->proto) if (q == argv[0].v.o) return throw_err(j, ERR_TYPE, "Cyclic prototype value", 0);
    if (p.t == V_OBJ || p.t == V_NULL) argv[0].v.o->proto = p.t == V_OBJ ? p.v.o : 0;
    return argv[0];
}
FN(o_freeze) {                                              /* 0 freeze, 1 preventExtensions, 2 isFrozen, 3 isExtensible */
    UNUSED;
    jv v = ARG(0);
    if (v.t != V_OBJ) return magic == 2 ? jbool(1) : magic == 3 ? jbool(0) : v;
    if (is_cls(v, C_PROXY)) { jv r = o_freeze(j, UNDEF, 1, &v.v.o->u.b.fn, magic); return magic < 2 ? v : r; }
    if (magic < 2) { v.v.o->g.fl |= magic ? O_NOEXT : O_FROZEN | O_NOEXT; return v; }
    return jbool(magic == 2 ? v.v.o->g.fl & O_FROZEN : !(v.v.o->g.fl & (O_NOEXT | O_FROZEN)));
}
FN(o_hasown) {
    UNUSED;
    jv o = magic ? ARG(0) : self, k = magic ? ARG(1) : ARG(0);
    if (o.t == V_STR) { uint32_t i; struct jstr *s = to_key(j, k); return jbool(s == j->k_length || (arr_index(s, &i) && i < o.v.s->chars)); }
    if (is_nullish(o)) return throw_err(j, ERR_TYPE, "Cannot convert undefined or null to object", 0);
    return jbool(o.t == V_OBJ && has_prop(j, o.v.o, k, 1));
}
FN(o_isenum) { UNUSED; if (self.t != V_OBJ) return jbool(0); if (is_cls(self, C_PROXY)) { jv a[2] = { self, ARG(0) }, d = o_getdesc(j, UNDEF, 2, a, 0); return jbool(d.t == V_OBJ && truthy(get_k(j, d, atom(j, "enumerable")))); } struct jstr *k = to_key(j, ARG(0)); struct prop *p = prop_find(self.v.o, k); uint32_t i; return jbool(p ? p->fl & P_ENUM : self.v.o->g.cls == C_ARR && arr_index(k, &i) && i < self.v.o->u.a.n); }
/* 0 new Proxy(ціль, обробник), 1 відкликати, 2 Reflect.get, 3 Reflect.set, 4 Reflect.deleteProperty */
FN(px_new) {
    UNUSED;
    jv o = ARG(0), r = argc > (magic == 3 ? 3 : 2) ? argv[magic == 3 ? 3 : 2] : o;
    if (o.t != V_OBJ) return throw_err(j, ERR_TYPE, magic ? "Reflect method called on non-object" : "Cannot create proxy with a non-object as target or handler", 0);
    if (magic == 1) { o.v.o->u.b.self = JNULL; return UNDEF; }
    if (!magic) {
        if (ARG(1).t != V_OBJ) return throw_err(j, ERR_TYPE, "Cannot create proxy with a non-object as target or handler", 0);
        struct jobj *p = obj_new(j, C_PROXY, 0);
        p->u.b.fn = o; p->u.b.self = argv[1]; p->u.b.args = 0;
        return jobjv(p);
    }
    struct jstr *k = to_key(j, ARG(1));
    if (j->thrown) return UNDEF;
    if (magic == 2) return get_on(j, o.v.o, k, r);
    if (magic == 4) return jbool(del_key(j, o.v.o, k));
    if (r.t == V_OBJ && r.v.o != o.v.o && !is_cls(o, C_PROXY)) {      /* сетер має побачити this = отримувач (реактивність Vue) */
        for (struct jobj *q = o.v.o; q && q->g.cls != C_PROXY; q = q->proto) {
            struct prop *p = prop_find(q, k);
            if (!p) continue;
            if (p->fl & P_ACC) { jv s = p->v.v.o->u.a.v[1]; if (s.t != V_OBJ) return jbool(0); call(j, s, r, 1, &argv[2]); return jbool(1); }
            break;
        }
        if (!is_cls(r, C_PROXY)) {                           /* власна властивість отримувача, без повторного обходу прототипів */
            struct prop *p = prop_find(r.v.o, k); uint32_t i;
            if (r.v.o->g.cls == C_ARR && (k == j->k_length || arr_index(k, &i))) o = r;
            else if (p ? !(p->fl & P_WRITE) || (p->fl & P_ACC) || (r.v.o->g.fl & O_FROZEN) : r.v.o->g.fl & (O_NOEXT | O_FROZEN)) return jbool(0);
            else { prop_def(j, r.v.o, k, ARG(2), p ? p->fl : P_ALL); return jbool(1); }
        }
    }
    set_k(j, o, k, ARG(2));
    if (j->thrown && !j->fatal && is_cls(j->exc, C_ERROR) && j->exc.v.o->proto == j->errs[ERR_TYPE] && !is_cls(o, C_PROXY)) { j->thrown = 0; j->exc = UNDEF; return jbool(0); }      /* лише для читання */
    return jbool(1);
}
FN(o_isproto) { UNUSED; if (self.t == V_OBJ && ARG(0).t == V_OBJ) for (struct jobj *p = proto_get(j, argv[0].v.o); p && !j->thrown; p = proto_get(j, p)) if (p == self.v.o) return jbool(1); return jbool(0); }
FN(o_tostr) {
    UNUSED;
    static const char *const nm[] = { "Object", "Array", "Function", "Function", "Function", "Error", "RegExp", "Map", "Object", "Object", "Generator", "Object" };
    const char *c = self.t == V_OBJ ? nm[self.v.o->g.cls] : self.t == V_UNDEF ? "Undefined" : self.t == V_NULL ? "Null" : self.t == V_NUM ? "Number" : self.t == V_STR ? "String" : self.t == V_BOOL ? "Boolean" : "Symbol";
    if (is_cls(self, C_PROXY)) c = is_arr(self) ? "Array" : callable(self) ? "Function" : "Object";
    if (is_cls(self, C_BOX)) c = self.v.o->u.box.t == V_NUM ? "Number" : self.v.o->u.box.t == V_STR ? "String" : "Boolean";
    if (is_cls(self, C_MAP) && (self.v.o->g.fl & O_SET)) c = "Set";
    if (self.t == V_OBJ) { jv t = get_v(j, self, get_k(j, get_k(j, jobjv(j->global), atom(j, "Symbol")), atom(j, "toStringTag"))); if (j->thrown) return UNDEF; if (t.t == V_STR) { ks_cpy(j->tmp, str_c(j, t.v.s), 100); c = j->tmp; } }
    char b[128]; ks_cpy(b, "[object ", sizeof b); ks_cat(b, c, sizeof b); ks_cat(b, "]", sizeof b);
    return jstrv(str_z(j, b));
}
FN(ret_self) { UNUSED; (void)j; return self; }
FN(o_ctor) {
    UNUSED;
    jv v = ARG(0);
    if (is_nullish(v)) return jobjv(obj_new(j, C_OBJ, j->ob_p));
    if (v.t == V_OBJ) return v;
    struct jobj *o = obj_new(j, C_BOX, v.t == V_STR ? j->str_p : v.t == V_NUM ? j->num_p : v.t == V_BOOL ? j->bool_p : j->sym_p);
    o->u.box = v;
    return jobjv(o);
}

/* ================= Function ================= */
FN(f_call) { UNUSED; return call(j, self, ARG(0), argc > 1 ? argc - 1 : 0, argv + 1); }
static struct jobj *to_arr(struct js *j, jv v);
FN(f_apply) {
    UNUSED;
    if (magic) { jv f = ARG(0), nt = argc > 2 ? argv[2] : f; struct jobj *a = to_arr(j, ARG(1)); return j->thrown ? UNDEF : construct(j, f, (int)a->u.a.n, a->u.a.v, nt); }      /* Reflect.construct */
    if (is_nullish(ARG(1))) return call(j, self, ARG(0), 0, 0);
    struct jobj *a = to_arr(j, argv[1]);
    return j->thrown ? UNDEF : call(j, self, argv[0], (int)a->u.a.n, a->u.a.v);
}
FN(f_bind) {
    UNUSED;
    if (!callable(self)) return throw_err(j, ERR_TYPE, "Bind must be called on a function", 0);
    struct jobj *o = obj_new(j, C_BOUND, self.v.o->proto), *a;
    o->g.fl |= self.v.o->g.fl & O_CTOR;
    o->u.b.fn = self; o->u.b.self = ARG(0);
    a = arr_new(j, 4); o->u.b.args = a;
    for (int i = 1; i < argc; i++) arr_push(j, a, argv[i]);
    double n = to_num(j, get_k(j, self, j->k_length)) - (argc > 1 ? argc - 1 : 0);
    prop_def(j, o, j->k_length, jnum(n > 0 ? n : 0), P_CONF);
    prop_def(j, o, j->k_name, jstrv(str_cat(j, str_z(j, "bound "), to_str(j, get_k(j, self, j->k_name)))), P_CONF);
    return jobjv(o);
}
FN(f_tostr) {
    UNUSED;
    if (is_cls(self, C_FUNC)) { struct fn *f = self.v.o->u.f.fn; return jstrv(str_new(j, f->text + f->src, f->end > f->src ? f->end - f->src : 0)); }
    if (!callable(self)) return throw_err(j, ERR_TYPE, "Function.prototype.toString requires a function", 0);
    struct jstr *s = str_cat(j, str_z(j, "function "), to_str(j, get_k(j, self, j->k_name)));
    return jstrv(str_cat(j, s, str_z(j, "() { [native code] }")));
}
FN(f_ctor) {                                                /* new Function("a", "b", "return a + b") */
    UNUSED;
    struct jb b = { j, 0, 0, 0 };
    jb_z(&b, "(function anonymous(");
    for (int i = 0; i < argc - 1; i++) { if (i) jb_z(&b, ","); jb_s(&b, to_str(j, argv[i])); }
    jb_z(&b, "\n) {\n"); if (argc) jb_s(&b, to_str(j, argv[argc - 1])); jb_z(&b, "\n})");
    struct jstr *s = jb_end(&b).v.s;
    return j->thrown ? UNDEF : run_program(j, str_c(j, s), s->len, "Function");
}
FN(g_eval) { UNUSED; return ARG(0).t == V_STR ? run_program(j, str_c(j, argv[0].v.s), argv[0].v.s->len, "eval") : ARG(0); }      /* завжди глобальний */

/* ================= Array ================= */
static struct jobj *to_arr(struct js *j, jv v) {            /* масив як є, масивоподібне - копією */
    if (is_cls(v, C_ARR)) return v.v.o;
    struct jobj *r = arr_new(j, 4);
    if (v.t == V_STR) { for (uint32_t i = 0; i < v.v.s->chars; i++) arr_push(j, r, get_v(j, v, jnum(i))); return r; }
    if (is_nullish(v)) { throw_err(j, ERR_TYPE, "Array method called on null or undefined", 0); return r; }
    if (v.t == V_OBJ) { double n = to_int(j, get_k(j, v, j->k_length)); for (uint32_t i = 0; i < n && i < 10000000 && !j->thrown; i++) arr_push(j, r, get_v(j, v, jnum(i))); }
    return r;
}
/* Методи, що змінюють масив, мають так само змінити й масивоподібний об'єкт (jQuery): переписати в нього копію a */
static jv back(struct js *j, jv self, struct jobj *a) {
    if (self.t != V_OBJ || self.v.o == a) return jobjv(a);
    double old = to_int(j, get_k(j, self, j->k_length));
    for (uint32_t i = 0; i < a->u.a.n && !j->thrown; i++) set_v(j, self, jnum(i), a->u.a.v[i]);
    for (uint32_t i = a->u.a.n; i < old && i < 10000000 && !j->thrown; i++) del_key(j, self.v.o, intern(j, to_str(j, jnum(i))));
    if (!j->thrown) set_k(j, self, j->k_length, jnum(a->u.a.n));
    return self;
}
static uint32_t rel(struct js *j, jv v, uint32_t len, uint32_t dflt) {      /* відносний індекс slice() */
    if (v.t == V_UNDEF) return dflt;
    double d = to_int(j, v);
    if (d < 0) d += len;
    return d < 0 ? 0 : d > len ? len : (uint32_t)d;
}
static jv el(const struct jobj *a, uint32_t i) { jv v = a->u.a.v[i]; if (v.t == V_HOLE) v.t = V_UNDEF; return v; }
FN(a_push) {
    UNUSED;
    if (is_cls(self, C_ARR)) { if (self.v.o->g.fl & (O_FROZEN | O_NOEXT)) return throw_err(j, ERR_TYPE, "Cannot add property, object is not extensible", 0); for (int i = 0; i < argc; i++) arr_push(j, self.v.o, argv[i]); return jnum(self.v.o->u.a.n); }
    double n = to_int(j, get_k(j, self, j->k_length));      /* масивоподібні об'єкти (jQuery) */
    for (int i = 0; i < argc && !j->thrown; i++) set_v(j, self, jnum(n + i), argv[i]);
    if (!j->thrown) set_k(j, self, j->k_length, jnum(n + argc));
    return jnum(n + argc);
}
FN(a_pop) { UNUSED; struct jobj *a = to_arr(j, self); if (j->thrown || !a->u.a.n) return UNDEF; if (a->g.fl & O_FROZEN) return throw_err(j, ERR_TYPE, "Cannot modify a frozen array", 0); jv v = el(a, a->u.a.n - 1); a->u.a.n--; back(j, self, a); return v; }
FN(a_shift) { UNUSED; struct jobj *a = to_arr(j, self); if (j->thrown || !a->u.a.n) return UNDEF; if (a->g.fl & O_FROZEN) return throw_err(j, ERR_TYPE, "Cannot modify a frozen array", 0); jv v = el(a, 0); memmove(a->u.a.v, a->u.a.v + 1, --a->u.a.n * sizeof(jv)); back(j, self, a); return v; }
static void splice(struct js *j, struct jobj *a, uint32_t at, uint32_t del, const jv *ins, uint32_t n) {
    uint32_t old = a->u.a.n;
    if (a->g.fl & O_FROZEN) { throw_err(j, ERR_TYPE, "Cannot modify a frozen array", 0); return; }
    for (uint32_t i = del; i < n; i++) arr_push(j, a, UNDEF);
    memmove(a->u.a.v + at + n, a->u.a.v + at + del, (old - at - del) * sizeof(jv));
    if (n) memcpy(a->u.a.v + at, ins, n * sizeof(jv));
    a->u.a.n = old - del + n;
}
FN(a_unshift) { UNUSED; struct jobj *a = to_arr(j, self); if (j->thrown) return UNDEF; splice(j, a, 0, 0, argv, (uint32_t)argc); back(j, self, a); return jnum(a->u.a.n); }
static jv sub_arr(struct js *j, const struct jobj *a, uint32_t s, uint32_t e) { struct jobj *r = arr_new(j, e > s ? e - s : 0); if (e > s) { memcpy(r->u.a.v, a->u.a.v + s, (e - s) * sizeof(jv)); r->u.a.n = e - s; } return jobjv(r); }
FN(a_slice) { UNUSED; struct jobj *a = to_arr(j, self); if (j->thrown) return UNDEF; uint32_t n = a->u.a.n, s = rel(j, ARG(0), n, 0), e = rel(j, ARG(1), n, n); return sub_arr(j, a, s, e); }
FN(a_splice) {
    UNUSED;
    struct jobj *a = to_arr(j, self);
    if (j->thrown || !argc) return jobjv(arr_new(j, 0));
    uint32_t n = a->u.a.n, s = rel(j, argv[0], n, 0), d = n - s;
    if (argc > 1) { double x = to_int(j, argv[1]); d = x < 0 ? 0 : x > n - s ? n - s : (uint32_t)x; }
    if (j->thrown) return UNDEF;
    jv r = sub_arr(j, a, s, s + d);
    splice(j, a, s, d, argv + 2, argc > 2 ? (uint32_t)argc - 2 : 0);
    back(j, self, a);
    return r;
}
FN(a_concat) {
    UNUSED;
    struct jobj *r = arr_new(j, 8);
    for (int i = -1; i < argc; i++) { jv v = i < 0 ? self : argv[i]; if (is_cls(v, C_ARR)) for (uint32_t k = 0; k < v.v.o->u.a.n; k++) arr_push(j, r, v.v.o->u.a.v[k]); else if (is_arr(v)) { struct jobj *a = to_arr(j, v); for (uint32_t k = 0; k < a->u.a.n; k++) arr_push(j, r, a->u.a.v[k]); } else arr_push(j, r, v); }
    return jobjv(r);
}
FN(a_join) {
    UNUSED;
    if (magic && !is_arr(self)) return o_tostr(j, self, 0, 0, 0);      /* Array.prototype.toString не для масиву */
    struct jobj *a = to_arr(j, self);
    if (j->thrown) return UNDEF;
    struct jstr *sep = magic || ARG(0).t == V_UNDEF ? j->ch[','] : to_str(j, argv[0]);
    static int nest;
    if (nest > 50) return jstrv(j->k_empty);                /* масив, що містить себе */
    struct jb b = { j, 0, 0, 0 };
    nest++;
    for (uint32_t i = 0; i < a->u.a.n && !j->thrown; i++) { if (i) jb_s(&b, sep); jv v = a->u.a.v[i]; if (!is_nullish(v)) jb_s(&b, to_str(j, v)); }
    nest--;
    return jb_end(&b);
}
FN(a_reverse) { UNUSED; struct jobj *a = to_arr(j, self); for (uint32_t i = 0; i < a->u.a.n / 2; i++) { jv t = a->u.a.v[i]; a->u.a.v[i] = a->u.a.v[a->u.a.n - 1 - i]; a->u.a.v[a->u.a.n - 1 - i] = t; } return back(j, self, a); }
FN(a_index) {                                               /* 0 indexOf, 1 includes, 2 lastIndexOf */
    UNUSED;
    struct jobj *a = to_arr(j, self); uint32_t n = a->u.a.n;
    if (j->thrown) return UNDEF;
    if (magic == 2) { for (uint32_t i = argc > 1 ? (uint32_t)(rel(j, argv[1], n, n) + 1) : n; i--;) if (i < n && strict_eq(j, a->u.a.v[i], ARG(0))) return jnum(i); return jnum(-1); }
    for (uint32_t i = rel(j, ARG(1), n, 0); i < n; i++) if (magic ? same_zero(j, el(a, i), ARG(0)) : strict_eq(j, a->u.a.v[i], ARG(0))) return magic ? jbool(1) : jnum(i);
    return magic ? jbool(0) : jnum(-1);
}
enum { I_EACH, I_MAP, I_FILTER, I_SOME, I_EVERY, I_FIND, I_FINDI, I_FINDL, I_FINDLI };
FN(a_iter) {
    UNUSED;
    struct jobj *a = to_arr(j, self), *r = 0;
    jv f = ARG(0);
    if (j->thrown) return UNDEF;
    if (!callable(f)) return throw_err(j, ERR_TYPE, "Array callback is not a function", 0);
    if (magic == I_MAP) { r = arr_new(j, a->u.a.n); } else if (magic == I_FILTER) r = arr_new(j, 4);
    uint32_t n = a->u.a.n;
    for (uint32_t c = 0; c < n; c++) {
        uint32_t i = magic >= I_FINDL ? n - 1 - c : c;
        if (i >= a->u.a.n) { if (magic >= I_FINDL) continue; break; }
        if (a->u.a.v[i].t == V_HOLE && magic < I_FIND) { if (r && magic == I_MAP) arr_push(j, r, a->u.a.v[i]); continue; }
        jv v[3] = { el(a, i), jnum(i), self }, x = call(j, f, ARG(1), 3, v);
        if (j->thrown) return UNDEF;
        switch (magic) {
        case I_MAP: arr_push(j, r, x); break;
        case I_FILTER: if (truthy(x)) arr_push(j, r, v[0]); break;
        case I_SOME: if (truthy(x)) return jbool(1); break;
        case I_EVERY: if (!truthy(x)) return jbool(0); break;
        case I_FIND: case I_FINDL: if (truthy(x)) return v[0]; break;
        case I_FINDI: case I_FINDLI: if (truthy(x)) return v[1]; break;
        default: break;
        }
    }
    return r ? jobjv(r) : magic == I_SOME ? jbool(0) : magic == I_EVERY ? jbool(1) : magic == I_FINDI || magic == I_FINDLI ? jnum(-1) : UNDEF;
}
FN(a_reduce) {
    UNUSED;
    struct jobj *a = to_arr(j, self);
    if (j->thrown) return UNDEF;
    uint32_t n = a->u.a.n, c = 0;
    jv acc = ARG(1);
    if (argc < 2) { if (!n) return throw_err(j, ERR_TYPE, "Reduce of empty array with no initial value", 0); acc = el(a, magic ? n - 1 : 0); c = 1; }
    for (; c < n; c++) { uint32_t i = magic ? n - 1 - c : c; if (i >= a->u.a.n || a->u.a.v[i].t == V_HOLE) continue; jv v[4] = { acc, a->u.a.v[i], jnum(i), self }; acc = call(j, ARG(0), UNDEF, 4, v); if (j->thrown) return UNDEF; }
    return acc;
}
static int less(struct js *j, jv f, jv a, jv b) {            /* b строго перед a? */
    if (a.t == V_UNDEF || b.t == V_UNDEF) return a.t == V_UNDEF && b.t != V_UNDEF;
    if (f.t == V_OBJ) { jv v[2] = { a, b }; return to_num(j, call(j, f, UNDEF, 2, v)) > 0; }
    struct jstr *x = to_str(j, a), *y = to_str(j, b);
    uint32_t n = x->len < y->len ? x->len : y->len;
    int c = memcmp(str_c(j, x), str_c(j, y), n);
    return c ? c > 0 : x->len > y->len;
}
FN(a_sort) {                                                /* стабільне злиття; працюємо в копіях - порівняння може чіпати масив */
    UNUSED;
    jv f = ARG(0);
    if (f.t != V_UNDEF && !callable(f)) return throw_err(j, ERR_TYPE, "The comparison function must be a function", 0);
    struct jobj *a = to_arr(j, self);
    if (j->thrown) return UNDEF;
    uint32_t n = a->u.a.n;
    struct jobj *s = sub_arr(j, a, 0, n).v.o, *t = arr_new(j, n);
    for (uint32_t i = 0; i < n; i++) s->u.a.v[i] = el(s, i);
    t->u.a.n = n;
    for (uint32_t w = 1; w < n; w *= 2) {
        for (uint32_t i = 0; i < n; i += 2 * w) {
            uint32_t l = i, m = i + w < n ? i + w : n, r = m, e = i + 2 * w < n ? i + 2 * w : n, k = i;
            while (l < m && r < e) { int b = less(j, f, s->u.a.v[l], s->u.a.v[r]); if (j->thrown) return UNDEF; t->u.a.v[k++] = b ? s->u.a.v[r++] : s->u.a.v[l++]; }
            while (l < m) t->u.a.v[k++] = s->u.a.v[l++];
            while (r < e) t->u.a.v[k++] = s->u.a.v[r++];
        }
        struct jobj *x = s; s = t; t = x;
    }
    memcpy(a->u.a.v, s->u.a.v, (n < a->u.a.n ? n : a->u.a.n) * sizeof(jv));
    return back(j, self, a);
}
FN(a_fill) { UNUSED; struct jobj *a = to_arr(j, self); uint32_t n = a->u.a.n, s = rel(j, ARG(1), n, 0), e = rel(j, ARG(2), n, n); for (; s < e; s++) a->u.a.v[s] = ARG(0); return back(j, self, a); }
FN(a_ctor) {
    UNUSED;
    struct jobj *a = arr_new(j, 4);
    if (argc == 1 && argv[0].t == V_NUM) { set_k(j, jobjv(a), j->k_length, argv[0]); return jobjv(a); }
    for (int i = 0; i < argc; i++) arr_push(j, a, argv[i]);
    return jobjv(a);
}
FN(a_isarr) { UNUSED; (void)j; return jbool(is_arr(ARG(0))); }

/* ================= String ================= */
static struct jstr *this_str(struct js *j, jv self) {
    if (self.t == V_STR) return self.v.s;
    if (is_cls(self, C_BOX) && self.v.o->u.box.t == V_STR) return self.v.o->u.box.v.s;
    if (is_nullish(self)) { throw_err(j, ERR_TYPE, "String method called on null or undefined", 0); return j->k_empty; }
    return to_str(j, self);
}
static uint32_t boff(const struct jstr *s, uint32_t i) {     /* номер символу -> зсув у байтах */
    if (i >= s->chars) return s->len;
    if (s->chars == s->len) return i;
    uint32_t b = 0;
    while (i--) { b++; while (((uint8_t)s->s[b] & 0xC0) == 0x80) b++; }
    return b;
}
static uint32_t coff(const struct jstr *s, uint32_t b) { if (s->chars == s->len) return b; uint32_t c = 0; for (uint32_t i = 0; i < b; i++) if (((uint8_t)s->s[i] & 0xC0) != 0x80) c++; return c; }
static jv sub_str(struct js *j, struct jstr *s, uint32_t a, uint32_t e) { str_c(j, s); if (a >= e) return jstrv(j->k_empty); if (!a && e >= s->chars) return jstrv(s); uint32_t x = boff(s, a), y = boff(s, e); return jstrv(str_new(j, s->s + x, y - x)); }
static uint32_t cp_at(const struct jstr *s, uint32_t b) { const uint8_t *p = (const uint8_t *)s->s + b; uint32_t c = *p; return c < 0x80 ? c : c < 0xE0 ? (c & 31) << 6 | (p[1] & 63) : c < 0xF0 ? (c & 15) << 12 | (uint32_t)(p[1] & 63) << 6 | (p[2] & 63) : (c & 7) << 18 | (uint32_t)(p[1] & 63) << 12 | (uint32_t)(p[2] & 63) << 6 | (p[3] & 63); }
FN(s_char) {                                                /* 0 charAt, 1 charCodeAt, 2 codePointAt, 3 at */
    UNUSED;
    struct jstr *s = this_str(j, self); double d = to_int(j, ARG(0));
    if (j->thrown) return UNDEF;
    if (magic == 3 && d < 0) d += s->chars;
    if (d < 0 || d >= s->chars) return magic == 1 ? jnum(__builtin_nan("")) : magic ? UNDEF : jstrv(j->k_empty);
    if (magic == 0 || magic == 3) return get_v(j, jstrv(s), jnum(d));
    str_c(j, s);
    return jnum(cp_at(s, boff(s, (uint32_t)d)));
}
static int64_t find(const struct jstr *s, const struct jstr *t, uint32_t from) { for (uint32_t i = from; i + t->len <= s->len; i++) if (s->s[i] == t->s[0] || !t->len) if (!memcmp(s->s + i, t->s, t->len)) return i; return -1; }
FN(s_find) {                                                /* 0 indexOf, 1 includes, 2 lastIndexOf, 3 startsWith, 4 endsWith */
    UNUSED;
    struct jstr *s = this_str(j, self), *t = to_str(j, ARG(0));
    if (j->thrown) return UNDEF;
    str_c(j, s); str_c(j, t);
    double d = to_int(j, ARG(1)); uint32_t p = d < 0 ? 0 : d > s->chars ? s->chars : (uint32_t)d;
    if (magic == 3) { uint32_t b = boff(s, p); return jbool(b + t->len <= s->len && !memcmp(s->s + b, t->s, t->len)); }
    if (magic == 4) { uint32_t e = ARG(1).t == V_UNDEF ? s->len : boff(s, p); return jbool(e >= t->len && !memcmp(s->s + e - t->len, t->s, t->len)); }
    if (magic == 2) { if (t->len > s->len) return jnum(-1); uint32_t i = s->len - t->len, lim = ARG(1).t == V_UNDEF ? i : boff(s, p); if (lim < i) i = lim; for (;; i--) { if (!memcmp(s->s + i, t->s, t->len)) return jnum(coff(s, i)); if (!i) return jnum(-1); } }
    int64_t r = find(s, t, boff(s, p));
    return magic ? jbool(r >= 0) : jnum(r < 0 ? -1 : (double)coff(s, (uint32_t)r));
}
FN(s_sub) {                                                 /* 0 slice, 1 substring, 2 substr */
    UNUSED;
    struct jstr *s = this_str(j, self); uint32_t n = s->chars, a, b;
    if (magic == 0) { a = rel(j, ARG(0), n, 0); b = rel(j, ARG(1), n, n); }
    else if (magic == 1) { double x = to_int(j, ARG(0)), y = ARG(1).t == V_UNDEF ? n : to_int(j, argv[1]); a = x < 0 ? 0 : x > n ? n : (uint32_t)x; b = y < 0 ? 0 : y > n ? n : (uint32_t)y; if (a > b) { uint32_t t = a; a = b; b = t; } }
    else { a = rel(j, ARG(0), n, 0); double y = ARG(1).t == V_UNDEF ? n : to_int(j, argv[1]); b = y <= 0 ? a : y > n - a ? n : a + (uint32_t)y; }
    return j->thrown ? UNDEF : sub_str(j, s, a, b);
}
FN(s_case) {
    UNUSED;
    struct jstr *s = this_str(j, self); const char *p = str_c(j, s);
    struct jb b = { j, 0, 0, 0 };
    for (uint32_t i = 0; i < s->len;) {
        uint32_t c = cp_at(s, i), k = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4; char u[4];
        if (magic) c = (c >= 'a' && c <= 'z') || (c >= 0x430 && c <= 0x44F) || (c >= 0xE0 && c <= 0xFE && c != 0xF7) ? c - 32 : c >= 0x450 && c <= 0x45F ? c - 80 : c == 0x491 ? 0x490 : c;
        else c = (c >= 'A' && c <= 'Z') || (c >= 0x410 && c <= 0x42F) || (c >= 0xC0 && c <= 0xDE && c != 0xD7) ? c + 32 : c >= 0x400 && c <= 0x40F ? c + 80 : c == 0x490 ? 0x491 : c;
        jb_add(&b, u, js_utf8(u, c)); i += k;
    }
    (void)p;
    return jb_end(&b);
}
static uint32_t sp_len(const char *s, uint32_t left) { uint8_t c = (uint8_t)*s; if (c == ' ' || (c >= 9 && c <= 13)) return 1; if (left >= 2 && c == 0xC2 && (uint8_t)s[1] == 0xA0) return 2; if (left >= 3 && ((c == 0xEF && (uint8_t)s[1] == 0xBB) || (c == 0xE2 && (uint8_t)s[1] == 0x80 && ((uint8_t)s[2] <= 0x8A || (uint8_t)s[2] == 0xA8)))) return 3; return 0; }
FN(s_trim) {
    UNUSED;
    struct jstr *s = this_str(j, self); const char *p = str_c(j, s); uint32_t a = 0, e = s->len, k;
    if (magic & 1) while (a < e && (k = sp_len(p + a, e - a))) a += k;
    if (magic & 2) for (;;) { uint32_t q = e; if (q <= a) break; do q--; while (q > a && ((uint8_t)p[q] & 0xC0) == 0x80); if (!sp_len(p + q, e - q)) break; e = q; }
    return a || e < s->len ? jstrv(str_new(j, p + a, e - a)) : jstrv(s);
}
FN(s_split) {                                               /* роздільник - рядок; регулярний вираз обробляє jslib.js */
    UNUSED;
    struct jstr *s = this_str(j, self), *t; struct jobj *r = arr_new(j, 4);
    double lim = ARG(1).t == V_UNDEF ? 4e9 : to_num(j, argv[1]);
    if (ARG(0).t == V_UNDEF) { arr_push(j, r, jstrv(s)); return jobjv(r); }
    t = to_str(j, argv[0]);
    if (j->thrown) return UNDEF;
    str_c(j, s); str_c(j, t);
    if (!t->len) { for (uint32_t i = 0; i < s->len && r->u.a.n < lim;) { uint32_t e = i + 1; while (e < s->len && ((uint8_t)s->s[e] & 0xC0) == 0x80) e++; arr_push(j, r, e == i + 1 ? jstrv(j->ch[(uint8_t)s->s[i] & 127]) : jstrv(str_new(j, s->s + i, e - i))); i = e; } return jobjv(r); }
    for (uint32_t a = 0; r->u.a.n < lim;) { int64_t i = find(s, t, a); arr_push(j, r, jstrv(str_new(j, s->s + a, (i < 0 ? s->len : (uint32_t)i) - a))); if (i < 0) break; a = (uint32_t)i + t->len; }
    return jobjv(r);
}
FN(s_repeat) {
    UNUSED;
    struct jstr *s = this_str(j, self), *r = j->k_empty; double n = to_int(j, ARG(0));
    if (n < 0 || n > 1e9 || n * s->len > 6e7) return throw_err(j, ERR_RANGE, "Invalid count value", 0);
    for (uint32_t k = (uint32_t)n; k; k >>= 1) { if (k & 1) r = str_cat(j, r, s); if (k > 1) s = str_cat(j, s, s); }
    return jstrv(r);
}
FN(s_from) { UNUSED; struct jb b = { j, 0, 0, 0 }; for (int i = 0; i < argc; i++) { char u[4]; uint32_t c = (uint32_t)to_i32(j, argv[i]); if (!magic) c &= 0xFFFF; if (c >= 0xD800 && c < 0xDC00 && i + 1 < argc) { uint32_t l = (uint32_t)to_i32(j, argv[i + 1]) & 0xFFFF; if (l >= 0xDC00 && l < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (l - 0xDC00); i++; } } if (c > 0x10FFFF) return throw_err(j, ERR_RANGE, "Invalid code point", 0); jb_add(&b, u, js_utf8(u, c)); } return jb_end(&b); }
FN(sym_tostr);
FN(s_ctor) {
    UNUSED;
    struct jstr *s = argc ? (argv[0].t == V_SYM ? argv[0].v.s : to_str(j, argv[0])) : j->k_empty;
    if (self.t != V_TDZ) return argc && argv[0].t == V_SYM ? sym_tostr(j, argv[0], 0, 0, 0) : jstrv(s);
    struct jobj *o = obj_new(j, C_BOX, j->str_p); o->u.box = jstrv(s);
    prop_def(j, o, j->k_length, jnum(s->chars), 0);
    return jobjv(o);
}
FN(s_valueof) { UNUSED; return jstrv(this_str(j, self)); }
FN(s_cmp) { UNUSED; struct jstr *a = this_str(j, self), *b = to_str(j, ARG(0)); uint32_t n = a->len < b->len ? a->len : b->len; int c = memcmp(str_c(j, a), str_c(j, b), n); return jnum(c ? (c < 0 ? -1 : 1) : a->len < b->len ? -1 : a->len > b->len); }

/* ================= Number ================= */
static double this_num(struct js *j, jv v) { return v.t == V_NUM ? v.v.n : is_cls(v, C_BOX) ? to_num(j, v.v.o->u.box) : (throw_err(j, ERR_TYPE, "Not a number", 0), 0); }
FN(n_ctor) {
    UNUSED;
    double d = argc ? to_num(j, argv[0]) : 0;
    if (self.t != V_TDZ) return j->thrown ? UNDEF : jnum(d);
    struct jobj *o = obj_new(j, C_BOX, j->num_p); o->u.box = jnum(d); return jobjv(o);
}
FN(b_ctor) { UNUSED; jv b = jbool(truthy(ARG(0))); if (self.t != V_TDZ) return b; struct jobj *o = obj_new(j, C_BOX, j->bool_p); o->u.box = b; return jobjv(o); }
FN(box_valueof) { UNUSED; (void)j; return is_cls(self, C_BOX) ? self.v.o->u.box : self; }
FN(b_tostr) { UNUSED; jv v = is_cls(self, C_BOX) ? self.v.o->u.box : self; return jstrv(atom(j, truthy(v) ? "true" : "false")); }
FN(n_tostr) {
    UNUSED;
    double d = this_num(j, self), b = ARG(0).t == V_UNDEF ? 10 : to_int(j, argv[0]);
    if (j->thrown) return UNDEF;
    if (b < 2 || b > 36) return throw_err(j, ERR_RANGE, "toString() radix must be between 2 and 36", 0);
    if (b == 10 || d != d || d - d != 0) return jstrv(num_str(j, d));
    char o[1100]; int n = 0, i = 1090; int neg = d < 0;
    if (neg) d = -d;
    double w = floor_(d), f = d - w;
    char t[1100];
    if (w == 0) t[--i] = '0';
    while (w > 0 && i > 2) { double q = floor_(w / b); int g = (int)(w - q * b); t[--i] = "0123456789abcdefghijklmnopqrstuvwxyz"[g < 0 ? 0 : g > 35 ? 35 : g]; w = q; }
    if (neg) o[n++] = '-';
    memcpy(o + n, t + i, (size_t)(1090 - i)); n += 1090 - i;
    if (f > 0 && n < 1000) { o[n++] = '.'; for (int k = 0; k < 52 && f > 0 && n < 1090; k++) { f *= b; int g = (int)f; o[n++] = "0123456789abcdefghijklmnopqrstuvwxyz"[g]; f -= g; } }
    return jstrv(str_new(j, o, (size_t)n));
}
static jv fixed(struct js *j, double d, int k) {             /* точне десяткове заокруглення через цілі частини */
    char o[64]; int n = 0;
    if (d != d || __builtin_fabs(d) >= 1e21) return jstrv(num_str(j, d));
    if (d < 0) { d = -d; o[n++] = '-'; }
    double w = floor_(d); long double f = (long double)d - w, p = 1;
    for (int i = 0; i < k; i++) p *= 10;
    long double r = f * p; uint64_t fi = (uint64_t)(r > 1.8e19L ? 1.8e19L : r);
    if (r - (long double)fi >= 0.5L) fi++;
    if ((long double)fi >= p) { fi = 0; w += 1; }
    if (n && w == 0 && !fi) n = 0;                           /* (-0.001).toFixed(1) -> "-0.0" у стандарті; тут простіше */
    const struct jstr *ws = num_str(j, w);
    memcpy(o + n, ws->s, ws->len); n += (int)ws->len;
    if (k) { o[n++] = '.'; for (int i = k; i--;) { o[n + i] = (char)('0' + fi % 10); fi /= 10; } n += k; }
    return jstrv(str_new(j, o, (size_t)n));
}
FN(n_fixed) { UNUSED; double d = this_num(j, self), k = to_int(j, ARG(0)); if (j->thrown) return UNDEF; if (k < 0 || k > 100) return throw_err(j, ERR_RANGE, "toFixed() digits argument must be between 0 and 100", 0); return fixed(j, d, k > 19 ? 19 : (int)k); }
FN(n_prec) {                                                /* 0 toPrecision, 1 toExponential */
    UNUSED;
    double d = this_num(j, self), k = to_int(j, ARG(0));
    if (j->thrown) return UNDEF;
    if ((ARG(0).t == V_UNDEF && !magic) || d != d || d - d != 0) return jstrv(num_str(j, d));
    if (magic) k = ARG(0).t == V_UNDEF ? 6 : k + 1;
    if (k < 1 || k > 100) return throw_err(j, ERR_RANGE, "Argument must be between 1 and 100", 0);
    if (k > 17) k = 17;
    int e = 0, p = (int)k, n = 0; char o[64], dg[24]; double a = __builtin_fabs(d);
    if (a != 0) { e = (int)floor_((double)(x_log2(a) * 0.3010299956639811952137L)); }
    long double s = a; int sh = p - 1 - e;
    for (int i = 0; i < (sh < 0 ? -sh : sh); i++) s = sh < 0 ? s / 10 : s * 10;
    uint64_t m = (uint64_t)(s + 0.5L), lim = 1; for (int i = 0; i < p; i++) lim *= 10;
    if (m >= lim) { m = (m + 5) / 10; e++; }
    for (int i = p; i--;) { dg[i] = (char)('0' + m % 10); m /= 10; }
    if (d < 0) o[n++] = '-';
    if (magic || e < -6 || e >= p) {
        o[n++] = dg[0]; if (p > 1) { o[n++] = '.'; memcpy(o + n, dg + 1, (size_t)(p - 1)); n += p - 1; }
        o[n++] = 'e'; o[n++] = e < 0 ? '-' : '+'; o[n] = 0; ks_catu(o, (uint32_t)(e < 0 ? -e : e), sizeof o); n = (int)strlen(o);
    } else if (e < 0) { o[n++] = '0'; o[n++] = '.'; for (int i = -1; i > e; i--) o[n++] = '0'; memcpy(o + n, dg, (size_t)p); n += p; }
    else for (int i = 0; i < p; i++) { if (i == e + 1) o[n++] = '.'; o[n++] = dg[i]; }
    return jstrv(str_new(j, o, (size_t)n));
}
FN(parse_float) { UNUSED; struct jstr *s = to_str(j, ARG(0)); const char *p = str_c(j, s); uint32_t i = 0, u, k; while (i < s->len && (k = sp_len(p + i, s->len - i))) i += k; double d = str_num(p + i, s->len - i, &u); return jnum(u ? d : __builtin_nan("")); }
FN(parse_int) {
    UNUSED;
    struct jstr *s = to_str(j, ARG(0)); const char *p = str_c(j, s); uint32_t i = 0, n = s->len, k; int b = to_i32(j, ARG(1)), neg = 0, any = 0; double r = 0;
    while (i < n && (k = sp_len(p + i, n - i))) i += k;
    if (i < n && (p[i] == '-' || p[i] == '+')) neg = p[i++] == '-';
    if ((b == 0 || b == 16) && n - i >= 2 && p[i] == '0' && (p[i + 1] | 32) == 'x') { i += 2; b = 16; }
    if (!b) b = 10;
    if (b < 2 || b > 36) return jnum(__builtin_nan(""));
    for (; i < n; i++) { char c = p[i] | 32; int d = p[i] >= '0' && p[i] <= '9' ? p[i] - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : 99; if (d >= b) break; r = r * b + d; any = 1; }
    return jnum(!any ? __builtin_nan("") : neg ? -r : r);
}
FN(num_is) {                                                /* 0 isNaN, 1 isFinite, 2 Number.isNaN, 3 Number.isFinite, 4 isInteger, 5 isSafeInteger */
    UNUSED;
    if (magic >= 2 && ARG(0).t != V_NUM) return jbool(0);
    double d = to_num(j, ARG(0));
    int fin = d - d == 0;
    return jbool(magic == 0 || magic == 2 ? d != d : magic == 1 || magic == 3 ? fin : fin && d == floor_(d) && (magic == 4 || __builtin_fabs(d) <= 9007199254740991.0));
}

/* ================= Symbol, Error, Map/Set, генератор ================= */
FN(sym_new) { UNUSED; if (self.t == V_TDZ) return throw_err(j, ERR_TYPE, "Symbol is not a constructor", 0); struct jstr *d = ARG(0).t == V_UNDEF ? j->k_empty : to_str(j, argv[0]), *s; str_c(j, d); s = str_new(j, d->s, d->len); return (jv){ V_SYM, { .s = s } }; }
FN(sym_tostr) { UNUSED; if (is_cls(self, C_BOX)) self = self.v.o->u.box; if (self.t != V_SYM) return throw_err(j, ERR_TYPE, "Not a symbol", 0); struct jstr *d = str_new(j, self.v.s->s, self.v.s->len); return magic ? jstrv(d) : jstrv(str_cat(j, str_cat(j, str_z(j, "Symbol("), d), str_z(j, ")"))); }
FN(e_ctor) {
    UNUSED;
    struct jobj *e = err_new(j, magic, ARG(0).t == V_UNDEF ? j->k_empty : to_str(j, argv[0]));
    if (ARG(0).t == V_UNDEF) prop_del(j, e, j->k_message);
    if (ARG(1).t == V_OBJ && has_prop(j, argv[1].v.o, jstrv(atom(j, "cause")), 0)) prop_def(j, e, atom(j, "cause"), get_k(j, argv[1], atom(j, "cause")), P_WRITE | P_CONF);
    return jobjv(e);
}
FN(e_tostr) {
    UNUSED;
    jv n = get_k(j, self, j->k_name), m = get_k(j, self, j->k_message);
    struct jstr *a = n.t == V_UNDEF ? str_z(j, "Error") : to_str(j, n), *b = m.t == V_UNDEF ? j->k_empty : to_str(j, m);
    if (j->thrown) return UNDEF;
    return jstrv(!a->len ? b : !b->len ? a : str_cat(j, str_cat(j, a, str_z(j, ": ")), b));
}
static int map_cb(struct js *j, void *u, jv v) { struct jobj *m = u; if (m->g.fl & O_SET) map_set(j, m, v, v); else { if (v.t != V_OBJ) { throw_err(j, ERR_TYPE, "Iterator value is not an entry object", 0); return 1; } jv k = get_v(j, v, jnum(0)), x = get_v(j, v, jnum(1)); map_set(j, m, k, x); } return 0; }
FN(map_ctor) {
    UNUSED;
    if (self.t != V_TDZ) return throw_err(j, ERR_TYPE, "Constructor requires 'new'", 0);
    struct jobj *m = obj_new(j, C_MAP, magic ? j->set_p : j->map_p);
    if (magic) m->g.fl |= O_SET;
    if (!is_nullish(ARG(0))) iterate(j, argv[0], map_cb, m);
    return jobjv(m);
}
FN(map_op) {                                                /* 0 get, 1 set, 2 has, 3 delete, 4 clear, 5 size, 6 add, 7 запис з номером: [k, v] | null (видалено) | undefined (кінець) */
    UNUSED;
    if (magic == 7) { self = ARG(0); }
    if (!is_cls(self, C_MAP)) return throw_err(j, ERR_TYPE, "Method called on incompatible receiver", 0);
    struct jobj *m = self.v.o; struct ment *e;
    switch (magic) {
    case 0: e = map_get(j, m, ARG(0)); return e ? e->v : UNDEF;
    case 1: map_set(j, m, ARG(0), ARG(1)); return self;
    case 2: return jbool(map_get(j, m, ARG(0)) != 0);
    case 3: return jbool(map_del(j, m, ARG(0)));
    case 4: for (uint32_t i = 0; i < m->u.m.n; i++) { m->u.m.e[i].k.t = V_HOLE; m->u.m.e[i].v = UNDEF; } if (m->u.m.nh) memset(m->u.m.h, 0, m->u.m.nh * sizeof *m->u.m.h); m->u.m.live = 0; return UNDEF;
    case 5: return jnum(m->u.m.live);
    case 6: map_set(j, m, ARG(0), ARG(0)); return self;
    default: {
        uint32_t i = (uint32_t)to_i32(j, ARG(1));
        if (i >= m->u.m.n) return UNDEF;
        if (m->u.m.e[i].k.t == V_HOLE) return JNULL;
        struct jobj *r = arr_new(j, 2); arr_push(j, r, m->u.m.e[i].k); arr_push(j, r, m->u.m.e[i].v);
        return jobjv(r);
    }
    }
}
FN(gen_op) { UNUSED; if (!is_cls(self, C_GEN)) return throw_err(j, ERR_TYPE, "next method called on incompatible receiver", 0); return co_resume(j, self.v.o, magic, ARG(0)); }

/* ================= RegExp ================= */
jv make_regex(struct js *j, struct jstr *src, struct jstr *flags) {
    src = intern(j, src); flags = intern(j, flags);
    jv cache = get_k(j, jobjv(j->priv), atom(j, "rx"));      /* ті самі вирази в циклах не компілюємо щоразу */
    struct jstr *key = intern(j, str_cat(j, str_cat(j, flags, j->ch['/']), src));
    struct prop *p = prop_find(cache.v.o, key);
    struct rx *x; const char *err;
    if (p) x = p->v.v.o->u.r.rx;
    else {
        x = rx_compile(j, str_c(j, src), src->len, str_c(j, flags), &err);
        if (!x) return throw_err(j, ERR_SYNTAX, "Invalid regular expression: %s", err);
    }
    struct jobj *o = obj_new(j, C_REGEX, j->rx_p);
    o->u.r.rx = x; o->u.r.src = src; o->u.r.flags = flags;
    if (!p) prop_def(j, cache.v.o, key, jobjv(o), P_ALL);
    struct jobj *r = p ? o : obj_new(j, C_REGEX, j->rx_p);
    r->u.r = o->u.r;
    prop_def(j, r, j->k_lastIndex, jnum(0), P_WRITE);
    return jobjv(r);
}
FN(rx_ctor) {
    UNUSED;
    jv p = ARG(0);
    struct jstr *f = ARG(1).t == V_UNDEF ? (is_cls(p, C_REGEX) ? p.v.o->u.r.flags : j->k_empty) : to_str(j, argv[1]);
    struct jstr *s = is_cls(p, C_REGEX) ? p.v.o->u.r.src : p.t == V_UNDEF ? j->k_empty : to_str(j, p);
    return j->thrown ? UNDEF : make_regex(j, s, f);
}
FN(rx_op) {                                                 /* 0 exec, 1 test, 2 toString, 3 source, 4 flags */
    UNUSED;
    if (!is_cls(self, C_REGEX) || !self.v.o->u.r.rx) return magic == 3 || magic == 4 ? UNDEF : throw_err(j, ERR_TYPE, "Receiver is not a RegExp", 0);
    struct jobj *r = self.v.o;
    if (magic == 2) return jstrv(str_cat(j, str_cat(j, str_cat(j, j->ch['/'], r->u.r.src), j->ch['/']), r->u.r.flags));
    if (magic == 3) return jstrv(r->u.r.src);
    if (magic == 4) return jstrv(r->u.r.flags);
    struct jstr *s = to_str(j, ARG(0));
    int g = rx_flag(r->u.r.rx, 'g') || rx_flag(r->u.r.rx, 'y'), cap[404], n = rx_groups(r->u.r.rx);
    const char *c = str_c(j, s);
    double li = g ? to_int(j, get_k(j, self, j->k_lastIndex)) : 0;
    if (j->thrown) return UNDEF;
    int hit = li >= 0 && li <= s->chars && rx_exec(j, r->u.r.rx, c, s->len, boff(s, (uint32_t)li), cap);
    if (j->thrown) return UNDEF;
    if (g) set_k(j, self, j->k_lastIndex, jnum(hit ? (double)coff(s, (uint32_t)cap[1]) : 0));
    if (magic == 1) return jbool(hit);
    if (!hit) return JNULL;
    struct jobj *a = arr_new(j, (uint32_t)n + 1), *grp = 0;
    for (int i = 0; i <= n; i++) {
        jv v = cap[i * 2] < 0 || cap[i * 2 + 1] < 0 ? UNDEF : jstrv(str_new(j, c + cap[i * 2], (size_t)(cap[i * 2 + 1] - cap[i * 2])));
        arr_push(j, a, v);
        const char *nm = i ? rx_name(r->u.r.rx, i) : 0;
        if (nm) { if (!grp) { grp = obj_new(j, C_OBJ, 0); prop_def(j, a, j->k_groups, jobjv(grp), P_ALL); } prop_def(j, grp, intern(j, str_z(j, nm)), v, P_ALL); }
    }
    prop_def(j, a, j->k_index, jnum(coff(s, (uint32_t)cap[0])), P_ALL);
    prop_def(j, a, j->k_input, jstrv(s), P_ALL);
    if (!grp) prop_def(j, a, j->k_groups, UNDEF, P_ALL);
    return jobjv(a);
}

/* ================= JSON ================= */
struct jp { struct js *j; const char *s, *e; int depth; };
static void jws(struct jp *p) { while (p->s < p->e && (*p->s == ' ' || *p->s == '\n' || *p->s == '\r' || *p->s == '\t')) p->s++; }
static jv jbad(struct jp *p) { return throw_err(p->j, ERR_SYNTAX, p->s >= p->e ? "Unexpected end of JSON input" : "Unexpected token in JSON", 0); }
static struct jstr *jstring(struct jp *p) {
    struct js *j = p->j;
    const char *a = ++p->s;
    while (p->s < p->e && *p->s != '"' && *p->s != '\\' && (uint8_t)*p->s >= 32) p->s++;
    if (p->s < p->e && *p->s == '"') return str_new(j, a, (size_t)(p->s++ - a));
    struct jb b = { j, 0, 0, 0 };
    jb_add(&b, a, (uint32_t)(p->s - a));
    while (p->s < p->e && *p->s != '"') {
        if ((uint8_t)*p->s < 32) break;
        if (*p->s != '\\') { jb_add(&b, p->s++, 1); continue; }
        if (++p->s >= p->e) break;
        char c = *p->s++, u[4];
        const char *q = "b\bf\fn\nr\rt\t\"\"\\\\//"; int ok = 0;
        for (; *q; q += 2) if (*q == c) { jb_add(&b, q + 1, 1); ok = 1; break; }
        if (ok) continue;
        uint32_t v = 0;
        for (int k = 0; k < 2; k++) {
            if (c != 'u' || p->e - p->s < 4) { jbad(p); return j->k_empty; }
            uint32_t h = 0;
            for (int i = 0; i < 4; i++) { char d = *p->s++; int x = d >= '0' && d <= '9' ? d - '0' : (d | 32) >= 'a' && (d | 32) <= 'f' ? (d | 32) - 'a' + 10 : -1; if (x < 0) { jbad(p); return j->k_empty; } h = h * 16 + (uint32_t)x; }
            if (k) { v = h >= 0xDC00 && h < 0xE000 ? 0x10000 + ((v - 0xD800) << 10) + (h - 0xDC00) : 0xFFFD; break; }
            v = h;
            if (v < 0xD800 || v > 0xDBFF || p->e - p->s < 6 || p->s[0] != '\\' || p->s[1] != 'u') break;
            p->s += 2;
        }
        if (v >= 0xD800 && v < 0xE000) v = 0xFFFD;
        jb_add(&b, u, js_utf8(u, v));
    }
    if (p->s >= p->e || *p->s != '"') { jbad(p); return j->k_empty; }
    p->s++;
    return jb_end(&b).v.s;
}
static jv jvalue(struct jp *p) {
    struct js *j = p->j; jv r = UNDEF;
    jws(p);
    if (p->s >= p->e || p->depth > 500) return jbad(p);
    if ((uintptr_t)__builtin_frame_address(0) < j->stack_lim) return throw_err(j, ERR_RANGE, "JSON is nested too deeply", 0);
    p->depth++;
    char c = *p->s;
    if (c == '{') {
        struct jobj *o = obj_new(j, C_OBJ, j->ob_p);
        p->s++; jws(p);
        if (p->s < p->e && *p->s == '}') p->s++;
        else for (;;) {
            jws(p);
            if (p->s >= p->e || *p->s != '"') return jbad(p);
            struct jstr *k = intern(j, jstring(p));
            jws(p);
            if (j->thrown) return UNDEF;
            if (p->s >= p->e || *p->s++ != ':') { p->s--; return jbad(p); }
            jv v = jvalue(p);
            if (j->thrown) return UNDEF;
            prop_def(j, o, k, v, P_ALL);
            jws(p);
            if (p->s < p->e && *p->s == ',') { p->s++; continue; }
            if (p->s < p->e && *p->s == '}') { p->s++; break; }
            return jbad(p);
        }
        r = jobjv(o);
    } else if (c == '[') {
        struct jobj *a = arr_new(j, 4);
        p->s++; jws(p);
        if (p->s < p->e && *p->s == ']') p->s++;
        else for (;;) { jv v = jvalue(p); if (j->thrown) return UNDEF; arr_push(j, a, v); jws(p); if (p->s < p->e && *p->s == ',') { p->s++; continue; } if (p->s < p->e && *p->s == ']') { p->s++; break; } return jbad(p); }
        r = jobjv(a);
    } else if (c == '"') r = jstrv(jstring(p));
    else if (c == '-' || (c >= '0' && c <= '9')) { uint32_t u; r = jnum(str_num(p->s, (uint32_t)(p->e - p->s), &u)); if (!u || (c == '-' && p->e - p->s > 1 && p->s[1] == 'I')) return jbad(p); p->s += u; }
    else {
        static const struct { const char *w; int n, t; } w[] = { { "true", 4, 1 }, { "false", 5, 0 }, { "null", 4, 2 } };
        int hit = 0;
        for (int i = 0; i < 3; i++) if (p->e - p->s >= w[i].n && !memcmp(p->s, w[i].w, (size_t)w[i].n)) { p->s += w[i].n; r = w[i].t == 2 ? JNULL : jbool(w[i].t); hit = 1; break; }
        if (!hit) return jbad(p);
    }
    p->depth--;
    return r;
}
FN(json_parse) {
    UNUSED;
    struct jstr *s = to_str(j, ARG(0)); if (j->thrown) return UNDEF;
    struct jp p = { j, str_c(j, s), 0, 0 }; p.e = p.s + s->len;
    jv v = jvalue(&p);
    if (!j->thrown) { jws(&p); if (p.s < p.e) return jbad(&p); }
    return j->thrown ? UNDEF : v;
}
struct jw { struct js *j; struct jb b; jv fn; struct jobj *keys; char ind[12]; int depth; };
static void jquote(struct jb *b, struct jstr *s) {
    const char *p = str_c(b->j, s); uint32_t a = 0;
    jb_add(b, "\"", 1);
    for (uint32_t i = 0; i < s->len; i++) {
        uint8_t c = (uint8_t)p[i];
        if (c >= 32 && c != '"' && c != '\\') continue;
        jb_add(b, p + a, i - a); a = i + 1;
        const char *q = "\bb\ff\nn\rr\tt\"\"\\\\"; int ok = 0;
        for (; *q; q += 2) if ((uint8_t)*q == c) { jb_add(b, "\\", 1); jb_add(b, q + 1, 1); ok = 1; break; }
        if (!ok) { char u[7] = "\\u00"; u[4] = "0123456789abcdef"[c >> 4]; u[5] = "0123456789abcdef"[c & 15]; jb_add(b, u, 6); }
    }
    jb_add(b, p + a, s->len - a);
    jb_add(b, "\"", 1);
}
static void json_nl(struct jw *w) { if (!w->ind[0]) return; jb_z(&w->b, "\n"); for (int i = 0; i < w->depth; i++) jb_z(&w->b, w->ind); }
static int jwrite(struct jw *w, jv holder, jv key, jv v) {   /* 0 = значення пропускається (undefined, функція) */
    struct js *j = w->j;
    if (v.t == V_OBJ) { jv f = get_k(j, v, j->k_toJSON); if (callable(f)) v = call(j, f, v, 1, &key); }
    if (!j->thrown && callable(w->fn)) { jv a[2] = { key, v }; if (key.t == V_NUM) a[0] = jstrv(num_str(j, key.v.n)); v = call(j, w->fn, holder, 2, a); }
    if (j->thrown) return 0;
    if (is_cls(v, C_BOX)) v = v.v.o->u.box;
    switch (v.t) {
    case V_NULL: jb_z(&w->b, "null"); return 1;
    case V_BOOL: jb_z(&w->b, v.v.u ? "true" : "false"); return 1;
    case V_NUM: if (v.v.n - v.v.n != 0) jb_z(&w->b, "null"); else jb_s(&w->b, num_str(j, v.v.n)); return 1;
    case V_STR: jquote(&w->b, v.v.s); return 1;
    case V_OBJ: break;
    default: return 0;
    }
    if (callable(v)) return 0;
    if (++w->depth > 200 || (uintptr_t)__builtin_frame_address(0) < j->stack_lim) { throw_err(j, ERR_TYPE, "Converting circular structure to JSON", 0); return 0; }
    struct jobj *o = v.v.o; int any = 0;
    if (o->g.cls == C_PROXY && is_arr(v)) o = to_arr(j, v);
    if (o->g.cls == C_ARR) {
        jb_z(&w->b, "[");
        for (uint32_t i = 0; i < o->u.a.n && !j->thrown; i++) { if (i) jb_z(&w->b, ","); json_nl(w); if (!jwrite(w, v, jnum(i), el(o, i))) jb_z(&w->b, "null"); any = 1; }
        w->depth--; if (any) json_nl(w);
        jb_z(&w->b, "]");
        return 1;
    }
    jb_z(&w->b, "{");
    struct jobj *ks = w->keys ? w->keys : o_keys(j, UNDEF, 1, &v, K_KEYS).v.o;
    for (uint32_t i = 0; i < ks->u.a.n && !j->thrown; i++) {
        struct jstr *k = to_key(j, ks->u.a.v[i]);
        if (w->keys && !has_prop(j, o, jstrv(k), 1)) continue;
        jv x = get_k(j, v, k);
        uint32_t mark = w->b.n;
        if (any) jb_z(&w->b, ",");
        json_nl(w); jquote(&w->b, k); jb_z(&w->b, w->ind[0] ? ": " : ":");
        if (jwrite(w, v, jstrv(k), x)) any = 1; else w->b.n = mark;
    }
    w->depth--; if (any) json_nl(w);
    jb_z(&w->b, "}");
    return 1;
}
FN(json_str) {
    UNUSED;
    struct jw w; memset(&w, 0, sizeof w);
    w.j = j; w.b.j = j; w.fn = ARG(1);
    if (is_cls(w.fn, C_ARR)) w.keys = w.fn.v.o;
    if (ARG(2).t == V_NUM) { int n = to_i32(j, argv[2]); for (int i = 0; i < n && i < 10; i++) w.ind[i] = ' '; } else if (ARG(2).t == V_STR) ks_cpy(w.ind, str_c(j, argv[2].v.s), 11);
    int r = jwrite(&w, UNDEF, jstrv(j->k_empty), ARG(0));
    if (j->thrown || !r) { pool_free(&j->pool, w.b.p, w.b.cap); return UNDEF; }
    return jb_end(&w.b);
}

/* ================= URI ================= */
FN(uri_enc) {                                               /* 0 encodeURIComponent, 1 encodeURI, 2 escape */
    UNUSED;
    struct jstr *s = to_str(j, ARG(0)); const char *p = str_c(j, s); struct jb b = { j, 0, 0, 0 };
    static const char hx[] = "0123456789ABCDEF";
    for (uint32_t i = 0; i < s->len; i++) {
        uint8_t c = (uint8_t)p[i]; int ok = (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z');
        for (const char *q = magic == 1 ? "-_.!~*'();/?:@&=+$,#" : "-_.!~*'()"; *q && !ok; q++) ok = (uint8_t)*q == c;
        if (ok) jb_add(&b, p + i, 1); else { char u[3] = { '%', hx[c >> 4], hx[c & 15] }; jb_add(&b, u, 3); }
    }
    return jb_end(&b);
}
FN(uri_dec) {
    UNUSED;
    struct jstr *s = to_str(j, ARG(0)); const char *p = str_c(j, s); struct jb b = { j, 0, 0, 0 };
    for (uint32_t i = 0; i < s->len; i++) {
        if (p[i] != '%') { jb_add(&b, p + i, 1); continue; }
        int v = 0;
        for (int k = 1; k < 3; k++) { char c = i + 2 < s->len ? p[i + (uint32_t)k] : 0; int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; if (d < 0) { pool_free(&j->pool, b.p, b.cap); return throw_err(j, ERR_URI, "URI malformed", 0); } v = v * 16 + d; }
        char c = (char)v;
        for (const char *q = magic ? ";/?:@&=+$,#" : ""; *q; q++) if (*q == c) { jb_add(&b, p + i, 3); i += 2; c = 0; v = -1; break; }
        if (v >= 0) { jb_add(&b, &c, 1); i += 2; }
    }
    for (uint32_t i = 0; i < b.n;) {                         /* результат мусить бути коректним UTF-8 */
        uint8_t c = (uint8_t)b.p[i]; uint32_t k = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 9;
        int bad = k == 9 || i + k >= b.n;
        for (uint32_t q = 1; q <= k && !bad; q++) bad = ((uint8_t)b.p[i + q] & 0xC0) != 0x80;
        if (bad && !(k == 0)) { pool_free(&j->pool, b.p, b.cap); return throw_err(j, ERR_URI, "URI malformed", 0); }
        i += k + 1;
    }
    return jb_end(&b);
}
FN(now_ms) { UNUSED; return magic ? jnum(j->h.ms(j->h.u)) : jnum((double)j->h.unix_now(j->h.u) * 1000 + j->h.ms(j->h.u) % 1000); }
FN(log_) { UNUSED; struct jstr *s = to_str(j, ARG(1)); j->h.log(j->h.u, to_i32(j, ARG(0)), str_c(j, s)); return UNDEF; }
/* Двійкові масиви. 0 bytes(числа, вид) -> байти від молодшого; 1 nums(байти, зсув, скільки (-1 - усі), вид). Вид - номер у KINDS (jslib.js) */
FN(ta_conv) {
    UNUSED;
    static const uint8_t sz[9] = { 1, 1, 1, 2, 2, 4, 4, 4, 8 };
    if (!is_cls(ARG(0), C_ARR)) return jobjv(arr_new(j, 1));
    struct jobj *a = argv[0].v.o; int k = to_i32(j, ARG(magic ? 3 : 1)); uint32_t s = k >= 0 && k < 9 ? sz[k] : 1;
    union { uint8_t b[8]; uint16_t h; uint32_t w; float f; double d; } u;
    if (!magic) {
        struct jobj *r = arr_new(j, a->u.a.n * s + 1);
        for (uint32_t i = 0; i < a->u.a.n && !j->thrown; i++) {
            double x = to_num(j, el(a, i));
            u.d = 0;
            if (k == 8) u.d = x; else if (k == 7) u.f = (float)x;
            else if (k == 2) u.b[0] = (uint8_t)(!(x > 0) ? 0 : x >= 255 ? 255 : (int)(x + 0.5));
            else u.w = (uint32_t)to_i32(j, jnum(x));
            for (uint32_t q = 0; q < s; q++) arr_push(j, r, jnum(u.b[q]));
        }
        return jobjv(r);
    }
    double off = to_num(j, ARG(1)), cnt = to_num(j, ARG(2)), most = off >= 0 && off <= a->u.a.n ? (double)((a->u.a.n - (uint32_t)off) / s) : 0;
    uint32_t n = (uint32_t)(cnt < 0 || !(cnt <= most) ? most : cnt), at = most > 0 ? (uint32_t)off : 0;
    struct jobj *r = arr_new(j, n + 1);
    for (uint32_t i = 0; i < n; i++) {
        u.d = 0;
        for (uint32_t q = 0; q < s; q++) { jv v = a->u.a.v[at + i * s + q]; u.b[q] = v.t == V_NUM ? (uint8_t)(int)v.v.n : 0; }
        arr_push(j, r, jnum(k == 8 ? u.d : k == 7 ? (double)u.f : k == 0 ? (double)(int8_t)u.b[0] : k == 3 ? (double)(int16_t)u.h : k == 5 ? (double)(int32_t)u.w : k == 4 ? (double)u.h : k == 6 ? (double)u.w : (double)u.b[0]));
    }
    return jobjv(r);
}
FN(is_type) { UNUSED; (void)j; return jbool(is_cls(ARG(0), magic)); }

/* ================= збирання середовища ================= */
extern const char js_prelude_start[], js_prelude_end[];

void lib_init(struct js *j) {
    static const struct { size_t off; const char *s; } at[] = {
#define A(f, s) { offsetof(struct js, f), s }
        A(k_length, "length"), A(k_proto, "prototype"), A(k_ctor, "constructor"), A(k_next, "next"), A(k_done, "done"), A(k_value, "value"), A(k_name, "name"), A(k_message, "message"), A(k_get, "get"),
        A(k_set, "set"), A(k_index, "index"), A(k_toString, "toString"), A(k_valueOf, "valueOf"), A(k_return, "return"), A(k_raw, "raw"), A(k_stack, "stack"), A(k_lastIndex, "lastIndex"), A(k_empty, ""),
        A(k_toJSON, "toJSON"), A(k_arguments, "arguments"), A(k_anon, "anonymous"), A(k_throw, "throw"), A(k_input, "input"), A(k_groups, "groups") };
    for (uint32_t i = 0; i < sizeof at / sizeof at[0]; i++) *(struct jstr **)((char *)j + at[i].off) = atom(j, at[i].s);
    for (int i = 0; i < 128; i++) { char c = (char)i; j->ch[i] = intern(j, str_new(j, &c, 1)); j->ch[i]->pinned = 1; }
    j->ob_p = obj_new(j, C_OBJ, 0);
    j->fn_p = obj_new(j, C_NATIVE, j->ob_p); j->fn_p->u.n.fn = ret_self;
    j->arr_p = 0; j->arr_p = obj_new(j, C_ARR, j->ob_p);
    struct jobj **ps[] = { &j->str_p, &j->num_p, &j->bool_p, &j->sym_p, &j->err_p, &j->rx_p, &j->map_p, &j->set_p, &j->iter_p, &j->node_p, &j->priv };
    for (uint32_t i = 0; i < sizeof ps / sizeof ps[0]; i++) *ps[i] = obj_new(j, C_OBJ, j->ob_p);
    j->gen_p = obj_new(j, C_OBJ, j->iter_p);
    j->global = obj_new(j, C_OBJ, j->ob_p);
    prop_def(j, j->priv, atom(j, "rx"), jobjv(obj_new(j, C_OBJ, 0)), P_ALL);

    static const struct def om[] = { { "hasOwnProperty", o_hasown, 0, 1 }, { "toString", o_tostr, 0, 0 }, { "toLocaleString", o_tostr, 0, 0 }, { "valueOf", ret_self, 0, 0 }, { "propertyIsEnumerable", o_isenum, 0, 1 }, { "isPrototypeOf", o_isproto, 0, 1 } };
    static const struct def os[] = { { "keys", o_keys, K_KEYS, 1 }, { "getOwnPropertyNames", o_keys, K_NAMES, 1 }, { "getOwnPropertySymbols", o_keys, K_SYMS, 1 }, { "create0", o_create, 0, 1 }, { "defineProperty", o_defprop, 0, 3 },
        { "getOwnPropertyDescriptor", o_getdesc, 0, 2 }, { "getPrototypeOf", o_getproto, 0, 1 }, { "setPrototypeOf", o_setproto, 0, 2 }, { "freeze", o_freeze, 0, 1 }, { "seal", o_freeze, 1, 1 }, { "preventExtensions", o_freeze, 1, 1 },
        { "isFrozen", o_freeze, 2, 1 }, { "isSealed", o_freeze, 2, 1 }, { "isExtensible", o_freeze, 3, 1 }, { "hasOwn", o_hasown, 1, 2 } };
    DEFS(j->ob_p, om); DEFS(ctor(j, "Object", o_ctor, 0, 1, j->ob_p), os);
    static const struct def fm[] = { { "call", f_call, 0, 1 }, { "apply", f_apply, 0, 2 }, { "bind", f_bind, 0, 1 }, { "toString", f_tostr, 0, 0 } };
    DEFS(j->fn_p, fm); ctor(j, "Function", f_ctor, 0, 1, j->fn_p);
    static const struct def am[] = { { "push", a_push, 0, 1 }, { "pop", a_pop, 0, 0 }, { "shift", a_shift, 0, 0 }, { "unshift", a_unshift, 0, 1 }, { "slice", a_slice, 0, 2 }, { "splice", a_splice, 0, 2 }, { "concat", a_concat, 0, 1 },
        { "join", a_join, 0, 1 }, { "toString", a_join, 1, 0 }, { "reverse", a_reverse, 0, 0 }, { "indexOf", a_index, 0, 1 }, { "includes", a_index, 1, 1 }, { "lastIndexOf", a_index, 2, 1 }, { "forEach", a_iter, I_EACH, 1 },
        { "map", a_iter, I_MAP, 1 }, { "filter", a_iter, I_FILTER, 1 }, { "some", a_iter, I_SOME, 1 }, { "every", a_iter, I_EVERY, 1 }, { "find", a_iter, I_FIND, 1 }, { "findIndex", a_iter, I_FINDI, 1 }, { "findLast", a_iter, I_FINDL, 1 },
        { "findLastIndex", a_iter, I_FINDLI, 1 }, { "reduce", a_reduce, 0, 1 }, { "reduceRight", a_reduce, 1, 1 }, { "sort", a_sort, 0, 1 }, { "fill", a_fill, 0, 1 } };
    DEFS(j->arr_p, am); def_fn(j, ctor(j, "Array", a_ctor, 0, 1, j->arr_p), "isArray", a_isarr, 0, 1);
    static const struct def sm[] = { { "charAt", s_char, 0, 1 }, { "charCodeAt", s_char, 1, 1 }, { "codePointAt", s_char, 2, 1 }, { "at", s_char, 3, 1 }, { "indexOf", s_find, 0, 1 }, { "includes", s_find, 1, 1 }, { "lastIndexOf", s_find, 2, 1 },
        { "startsWith", s_find, 3, 1 }, { "endsWith", s_find, 4, 1 }, { "slice", s_sub, 0, 2 }, { "substring", s_sub, 1, 2 }, { "substr", s_sub, 2, 2 }, { "toUpperCase", s_case, 1, 0 }, { "toLowerCase", s_case, 0, 0 },
        { "toLocaleUpperCase", s_case, 1, 0 }, { "toLocaleLowerCase", s_case, 0, 0 }, { "trim", s_trim, 3, 0 }, { "trimStart", s_trim, 1, 0 }, { "trimEnd", s_trim, 2, 0 }, { "trimLeft", s_trim, 1, 0 }, { "trimRight", s_trim, 2, 0 },
        { "split", s_split, 0, 2 }, { "repeat", s_repeat, 0, 1 }, { "toString", s_valueof, 0, 0 }, { "valueOf", s_valueof, 0, 0 }, { "localeCompare", s_cmp, 0, 1 } };
    DEFS(j->str_p, sm);
    static const struct def ss[] = { { "fromCharCode", s_from, 0, 1 }, { "fromCodePoint", s_from, 1, 1 } };
    DEFS(ctor(j, "String", s_ctor, 0, 1, j->str_p), ss);
    static const struct def nm[] = { { "toString", n_tostr, 0, 1 }, { "valueOf", box_valueof, 0, 0 }, { "toFixed", n_fixed, 0, 1 }, { "toPrecision", n_prec, 0, 1 }, { "toExponential", n_prec, 1, 1 } };
    static const struct def ns[] = { { "isNaN", num_is, 2, 1 }, { "isFinite", num_is, 3, 1 }, { "isInteger", num_is, 4, 1 }, { "isSafeInteger", num_is, 5, 1 }, { "parseFloat", parse_float, 0, 1 }, { "parseInt", parse_int, 0, 2 } };
    DEFS(j->num_p, nm);
    struct jobj *n = ctor(j, "Number", n_ctor, 0, 1, j->num_p);
    DEFS(n, ns);
    static const struct { const char *n; double v; } nc[] = { { "MAX_SAFE_INTEGER", 9007199254740991.0 }, { "MIN_SAFE_INTEGER", -9007199254740991.0 }, { "MAX_VALUE", 1.7976931348623157e308 }, { "MIN_VALUE", 5e-324 }, { "EPSILON", 2.220446049250313e-16 } };
    for (int i = 0; i < 5; i++) prop_def(j, n, atom(j, nc[i].n), jnum(nc[i].v), 0);
    prop_def(j, n, atom(j, "POSITIVE_INFINITY"), jnum(__builtin_inf()), 0); prop_def(j, n, atom(j, "NEGATIVE_INFINITY"), jnum(-__builtin_inf()), 0); prop_def(j, n, atom(j, "NaN"), jnum(__builtin_nan("")), 0);
    static const struct def bm[] = { { "toString", b_tostr, 0, 0 }, { "valueOf", box_valueof, 0, 0 } };
    DEFS(j->bool_p, bm); ctor(j, "Boolean", b_ctor, 0, 1, j->bool_p);
    struct jobj *sy = ctor(j, "Symbol", sym_new, 0, 0, j->sym_p);
    def_fn(j, j->sym_p, "toString", sym_tostr, 0, 0); def_fn(j, j->sym_p, "valueOf", ret_self, 0, 0);
    acc_def(j, j->sym_p, atom(j, "description"), jobjv(new_native(j, "description", sym_tostr, 1, 0)), UNDEF, P_CONF);
    static const char *const sn[] = { "iterator", "asyncIterator", "toPrimitive", "toStringTag", "hasInstance", "species", "unscopables", "isConcatSpreadable" };
    for (uint32_t i = 0; i < sizeof sn / sizeof sn[0]; i++) { char d[40]; ks_cpy(d, "Symbol.", sizeof d); ks_cat(d, sn[i], sizeof d); struct jstr *s = str_new(j, d, strlen(d)); if (!i) j->k_iter = s; if (i == 2) j->k_toprim = s; if (i == 4) j->k_hasinst = s; prop_def(j, sy, atom(j, sn[i]), (jv){ V_SYM, { .s = s } }, 0); }
    static const char *const en[] = { "Error", "TypeError", "RangeError", "SyntaxError", "ReferenceError", "URIError" };
    struct jobj *ec = 0;
    for (int i = 0; i < 6; i++) {
        struct jobj *p = i ? obj_new(j, C_OBJ, j->err_p) : j->err_p, *c;
        j->errs[i] = p;
        c = ctor(j, en[i], e_ctor, i, 1, p);
        if (i) c->proto = ec; else ec = c;
        prop_def(j, p, j->k_name, jstrv(atom(j, en[i])), P_WRITE | P_CONF); prop_def(j, p, j->k_message, jstrv(j->k_empty), P_WRITE | P_CONF);
    }
    def_fn(j, j->err_p, "toString", e_tostr, 0, 0); def_fn(j, ec, "captureStackTrace", ret_self, 0, 1);
    static const struct def mm[] = { { "get", map_op, 0, 1 }, { "set", map_op, 1, 2 }, { "has", map_op, 2, 1 }, { "delete", map_op, 3, 1 }, { "clear", map_op, 4, 0 } };
    static const struct def tm[] = { { "add", map_op, 6, 1 }, { "has", map_op, 2, 1 }, { "delete", map_op, 3, 1 }, { "clear", map_op, 4, 0 } };
    DEFS(j->map_p, mm); DEFS(j->set_p, tm);
    ctor(j, "Map", map_ctor, 0, 0, j->map_p); ctor(j, "Set", map_ctor, 1, 0, j->set_p);
    jv sz = jobjv(new_native(j, "size", map_op, 5, 0));
    acc_def(j, j->map_p, atom(j, "size"), sz, UNDEF, P_CONF); acc_def(j, j->set_p, atom(j, "size"), sz, UNDEF, P_CONF);
    static const struct def gm[] = { { "next", gen_op, 0, 1 }, { "throw", gen_op, 1, 1 }, { "return", gen_op, 2, 1 } };
    DEFS(j->gen_p, gm);
    prop_def(j, j->iter_p, j->k_iter, jobjv(new_native(j, "[Symbol.iterator]", ret_self, 0, 0)), P_WRITE | P_CONF);
    static const struct def rm[] = { { "exec", rx_op, 0, 1 }, { "test", rx_op, 1, 1 }, { "toString", rx_op, 2, 0 } };
    DEFS(j->rx_p, rm); ctor(j, "RegExp", rx_ctor, 0, 2, j->rx_p);
    acc_def(j, j->rx_p, atom(j, "source"), jobjv(new_native(j, "source", rx_op, 3, 0)), UNDEF, P_CONF); acc_def(j, j->rx_p, atom(j, "flags"), jobjv(new_native(j, "flags", rx_op, 4, 0)), UNDEF, P_CONF);

    struct jobj *m = obj_new(j, C_OBJ, j->ob_p), *js = obj_new(j, C_OBJ, j->ob_p);
    prop_def(j, j->global, atom(j, "Math"), jobjv(m), P_WRITE | P_CONF); prop_def(j, j->global, atom(j, "JSON"), jobjv(js), P_WRITE | P_CONF);
    static const struct { const char *n; int8_t m; } mf[] = { { "abs", M_ABS }, { "floor", M_FLOOR }, { "ceil", M_CEIL }, { "round", M_ROUND }, { "trunc", M_TRUNC }, { "sign", M_SIGN }, { "sqrt", M_SQRT }, { "cbrt", M_CBRT }, { "exp", M_EXP }, { "log", M_LOG },
        { "log2", M_LOG2 }, { "log10", M_LOG10 }, { "sin", M_SIN }, { "cos", M_COS }, { "tan", M_TAN }, { "atan", M_ATAN }, { "asin", M_ASIN }, { "acos", M_ACOS }, { "pow", M_POW }, { "atan2", M_ATAN2 }, { "max", M_MAX }, { "min", M_MIN },
        { "hypot", M_HYPOT }, { "random", M_RANDOM }, { "imul", M_IMUL }, { "log1p", M_LOG1P }, { "expm1", M_EXPM1 }, { "sinh", M_SINH }, { "cosh", M_COSH }, { "tanh", M_TANH }, { "clz32", M_CLZ }, { "fround", M_FROUND } };
    for (uint32_t i = 0; i < sizeof mf / sizeof mf[0]; i++) def_fn(j, m, mf[i].n, math, mf[i].m, mf[i].m >= M_POW && mf[i].m <= M_HYPOT ? 2 : 1);
    static const struct { const char *n; double v; } mc[] = { { "PI", 3.141592653589793 }, { "E", 2.718281828459045 }, { "LN2", 0.6931471805599453 }, { "LN10", 2.302585092994046 }, { "LOG2E", 1.4426950408889634 }, { "LOG10E", 0.4342944819032518 }, { "SQRT2", 1.4142135623730951 }, { "SQRT1_2", 0.7071067811865476 } };
    for (int i = 0; i < 8; i++) prop_def(j, m, atom(j, mc[i].n), jnum(mc[i].v), 0);
    def_fn(j, js, "parse0", json_parse, 0, 1); def_fn(j, js, "stringify", json_str, 0, 3);
    static const struct def gl[] = { { "parseInt", parse_int, 0, 2 }, { "parseFloat", parse_float, 0, 1 }, { "isNaN", num_is, 0, 1 }, { "isFinite", num_is, 1, 1 }, { "encodeURIComponent", uri_enc, 0, 1 }, { "encodeURI", uri_enc, 1, 1 },
        { "escape", uri_enc, 2, 1 }, { "decodeURIComponent", uri_dec, 0, 1 }, { "decodeURI", uri_dec, 1, 1 }, { "unescape", uri_dec, 0, 1 }, { "eval", g_eval, 0, 1 } };
    DEFS(j->global, gl);
    prop_def(j, j->global, atom(j, "undefined"), UNDEF, 0); prop_def(j, j->global, atom(j, "NaN"), jnum(__builtin_nan("")), 0); prop_def(j, j->global, atom(j, "Infinity"), jnum(__builtin_inf()), 0);
    prop_def(j, j->global, atom(j, "globalThis"), jobjv(j->global), P_WRITE | P_CONF);

    static const struct def pr[] = { { "now", now_ms, 0, 0 }, { "ms", now_ms, 1, 0 }, { "log", log_, 0, 2 }, { "entry", map_op, 7, 2 }, { "construct", f_apply, 1, 3 }, { "isRegex", is_type, C_REGEX, 1 }, { "isMap", is_type, C_MAP, 1 }, { "isError", is_type, C_ERROR, 1 }, { "isNode", is_type, C_NODE, 1 }, { "proxy", px_new, 0, 2 }, { "revoke", px_new, 1, 1 }, { "rget", px_new, 2, 3 }, { "rset", px_new, 3, 4 }, { "rdel", px_new, 4, 2 }, { "bytes", ta_conv, 0, 2 }, { "nums", ta_conv, 1, 4 } };
    DEFS(j->priv, pr);
    prop_def(j, j->priv, atom(j, "IterProto"), jobjv(j->iter_p), P_ALL);
    dom_init_js(j);
    jv f = run_program(j, js_prelude_start, (uint32_t)(js_prelude_end - js_prelude_start), "jslib.js"), pv = jobjv(j->priv);
    if (!j->thrown) call(j, f, UNDEF, 1, &pv);
}
