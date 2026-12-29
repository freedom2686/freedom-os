/* JavaScript: лексер і рекурсивний розбір у дерево (ES2017 і найуживаніше з пізніших версій). Модулів немає. */
#include "jsint.h"

struct lx { uint32_t i, line, start, end; int tok, op, nl; double num; struct jstr *str; int esc; };       /* усе, що треба для відкоту */
struct ps {
    struct js *j;
    const char *s; uint32_t n;
    struct lx t;                                          /* поточна лексема */
    uint32_t prev_end;
    struct scope *sc; struct fn *fn;
    int depth, err, no_in, with;                          /* with > 0: імена шукати й серед властивостей об'єкта */
    char *buf; uint32_t cap;                              /* складання рядків з екрануванням */
};

uint32_t js_utf8(char *o, uint32_t cp) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | cp >> 6); o[1] = (char)(0x80 | (cp & 63)); return 2; }
    if (cp < 0x10000) { o[0] = (char)(0xE0 | cp >> 12); o[1] = (char)(0x80 | ((cp >> 6) & 63)); o[2] = (char)(0x80 | (cp & 63)); return 3; }
    o[0] = (char)(0xF0 | ((cp >> 18) & 7)); o[1] = (char)(0x80 | ((cp >> 12) & 63)); o[2] = (char)(0x80 | ((cp >> 6) & 63)); o[3] = (char)(0x80 | (cp & 63));
    return 4;
}
static struct an *fail(struct ps *p, const char *msg) {
    static struct an dummy;
    if (!p->err) { p->err = 1; p->j->line = p->t.line; throw_err(p->j, ERR_SYNTAX, msg, 0); }
    p->t.tok = TK_EOF;                                     /* далі всі цикли розбору одразу закінчуються */
    memset(&dummy, 0, sizeof dummy);
    dummy.op = E_NULL;
    return &dummy;
}

/* ================= лексер ================= */
static int id_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || (uint8_t)c >= 128; }
static int digit(char c) { return c >= '0' && c <= '9'; }
static int id_ch(char c) { return id_start(c) || digit(c); }
static int hexv(char c) { return digit(c) ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static void put(struct ps *p, uint32_t *k, const char *b, uint32_t n) {
    if (*k + n + 1 > p->cap) {
        uint32_t c = p->cap ? p->cap * 2 : 256;
        while (c < *k + n + 1) c *= 2;
        char *q = pool_alloc(&p->j->pool, c);
        memcpy(q, p->buf, *k);
        pool_free(&p->j->pool, p->buf, p->cap);
        p->buf = q; p->cap = c;
    }
    memcpy(p->buf + *k, b, n);
    *k += n;
}
static struct jstr *pin(struct ps *p, const char *s, uint32_t n) { struct jstr *r = intern(p->j, str_new(p->j, s, n)); r->pinned = 1; return r; }
static char at(const struct ps *p, uint32_t i) { return i < p->n ? p->s[i] : 0; }

static uint32_t hexn(struct ps *p, uint32_t *i, int max) {
    uint32_t v = 0; int k = 0;
    for (; k < max && hexv(at(p, *i)) >= 0; k++, ++*i) v = v * 16 + (uint32_t)hexv(at(p, *i));
    if (max < 7 && k < max) fail(p, "Invalid escape sequence");
    return v;
}
static uint32_t uni(struct ps *p, uint32_t *i) {           /* після "\u" */
    uint32_t v;
    if (at(p, *i) == '{') { ++*i; v = hexn(p, i, 7); if (at(p, *i) != '}') fail(p, "Invalid Unicode escape sequence"); ++*i; return v > 0x10FFFF ? 0xFFFD : v; }
    v = hexn(p, i, 4);
    if (v >= 0xD800 && v < 0xDC00 && at(p, *i) == '\\' && at(p, *i + 1) == 'u') {      /* сурогатна пара */
        uint32_t q = *i + 2, lo = hexv(at(p, q)) >= 0 ? hexn(p, &q, 4) : 0;
        if (lo >= 0xDC00 && lo < 0xE000) { *i = q; return 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00); }
    }
    return v >= 0xD800 && v < 0xE000 ? 0xFFFD : v;
}
static void escape(struct ps *p, uint32_t *i, uint32_t *k) {      /* *i - символ після '\' */
    char c = at(p, *i), u[4];
    ++*i;
    switch (c) {
    case 'n': put(p, k, "\n", 1); break;
    case 't': put(p, k, "\t", 1); break;
    case 'r': put(p, k, "\r", 1); break;
    case 'b': put(p, k, "\b", 1); break;
    case 'f': put(p, k, "\f", 1); break;
    case 'v': put(p, k, "\v", 1); break;
    case '\r': if (at(p, *i) == '\n') ++*i; p->t.line++; break;
    case '\n': p->t.line++; break;
    case 'x': put(p, k, u, js_utf8(u, hexn(p, i, 2))); break;
    case 'u': put(p, k, u, js_utf8(u, uni(p, i))); break;
    default:
        if (c >= '0' && c <= '7') { uint32_t v = (uint32_t)(c - '0'); while (v < 32 && at(p, *i) >= '0' && at(p, *i) <= '7') v = v * 8 + (uint32_t)(p->s[(*i)++] - '0'); put(p, k, u, js_utf8(u, v)); }
        else put(p, k, &c, 1);
    }
}
static void number(struct ps *p) {
    uint32_t i = p->t.i; char c = at(p, i + 1) | 32;
    if (p->s[i] == '0' && (c == 'x' || c == 'b' || c == 'o')) {
        double v = 0; int base = c == 'x' ? 16 : c == 'b' ? 2 : 8;
        for (i += 2; hexv(at(p, i)) >= 0 || at(p, i) == '_'; i++) if (p->s[i] != '_') { int d = hexv(p->s[i]); if (d >= base) break; v = v * base + d; }
        p->t.num = v;
    } else {
        char b[128]; uint32_t k = 0, used;
        int e = 0, dot = 0;
        for (;; i++) {
            c = at(p, i);
            if (c == '_') continue;
            if (!(digit(c) || (c == '.' && !e && !dot++) || ((c | 32) == 'e' && !e) || ((c == '+' || c == '-') && e && (p->s[i - 1] | 32) == 'e'))) break;
            if ((c | 32) == 'e') e = 1;
            if (k < sizeof b - 1) b[k++] = c;
        }
        b[k] = 0;
        p->t.num = str_num(b, k, &used);
        if (used != k) fail(p, "Invalid number");
    }
    if (at(p, i) == 'n') i++;                              /* BigInt читаємо як звичайне число */
    if (id_start(at(p, i))) fail(p, "Invalid number");
    p->t.i = i; p->t.tok = TK_NUM;
}
/* Шаблонний рядок: від позиції після '`' або '}' до "${" чи '`'. op = 1, якщо далі йде вираз */
static void tmpl_part(struct ps *p) {
    uint32_t i = p->t.i, k = 0;
    for (;;) {
        if (i >= p->n) { fail(p, "Unterminated template literal"); return; }
        char c = p->s[i];
        if (c == '`') { p->t.op = 0; i++; break; }
        if (c == '$' && at(p, i + 1) == '{') { p->t.op = 1; i += 2; break; }
        if (c == '\\') { i++; escape(p, &i, &k); if (p->err) return; continue; }
        if (c == '\n') p->t.line++;
        if (c != '\r') put(p, &k, &c, 1);
        i++;
    }
    p->t.str = pin(p, k ? p->buf : "", k); p->t.tok = TK_TMPL; p->t.i = i; p->t.end = i;
}
static void next(struct ps *p) {
    if (p->err) return;
    p->prev_end = p->t.end;
    p->t.nl = 0; p->t.op = 0; p->t.esc = 0;
    for (;;) {                                             /* пропуски й коментарі */
        char c = at(p, p->t.i);
        if (p->t.i >= p->n) break;
        if (c == '\n') { p->t.nl = 1; p->t.line++; p->t.i++; }
        else if (c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f') p->t.i++;
        else if ((uint8_t)c == 0xC2 && (uint8_t)at(p, p->t.i + 1) == 0xA0) p->t.i += 2;
        else if ((uint8_t)c == 0xEF && (uint8_t)at(p, p->t.i + 1) == 0xBB) p->t.i += 3;
        else if ((uint8_t)c == 0xE2 && (uint8_t)at(p, p->t.i + 1) == 0x80 && ((uint8_t)at(p, p->t.i + 2) == 0xA8 || (uint8_t)at(p, p->t.i + 2) == 0xA9)) { p->t.nl = 1; p->t.i += 3; }
        else if (c == '/' && at(p, p->t.i + 1) == '/') { while (p->t.i < p->n && p->s[p->t.i] != '\n') p->t.i++; }
        else if (c == '/' && at(p, p->t.i + 1) == '*') {
            for (p->t.i += 2; p->t.i < p->n && !(p->s[p->t.i] == '*' && at(p, p->t.i + 1) == '/'); p->t.i++) if (p->s[p->t.i] == '\n') { p->t.nl = 1; p->t.line++; }
            p->t.i += 2;
        } else if (c == '<' && p->n - p->t.i > 3 && !memcmp(p->s + p->t.i, "<!--", 4)) { while (p->t.i < p->n && p->s[p->t.i] != '\n') p->t.i++; }
        else if (c == '-' && p->n - p->t.i > 2 && !memcmp(p->s + p->t.i, "-->", 3) && (p->t.nl || !p->t.start)) { while (p->t.i < p->n && p->s[p->t.i] != '\n') p->t.i++; }
        else break;
    }
    uint32_t i = p->t.i;
    p->t.start = i;
    if (i >= p->n) { p->t.tok = TK_EOF; p->t.i = p->t.end = p->n; return; }
    char c = p->s[i];
    if (id_start(c) || c == '\\' || (c == '#' && (id_start(at(p, i + 1)) || i == 0))) {
        if (c == '#' && at(p, i + 1) == '!') { while (p->t.i < p->n && p->s[p->t.i] != '\n') p->t.i++; next(p); return; }
        uint32_t k = 0; int esc = 0;
        uint32_t a = i++;
        if (c == '\\') i--;
        while (id_ch(at(p, i)) || at(p, i) == '\\') if (p->s[i] == '\\') { if (!esc) { put(p, &k, p->s + a, i - a); esc = 1; } i += 2; char u[4]; put(p, &k, u, js_utf8(u, uni(p, &i))); if (p->err) return; } else { if (esc) put(p, &k, p->s + i, 1); i++; }
        p->t.str = esc ? pin(p, p->buf, k) : pin(p, p->s + a, i - a);
        p->t.tok = c == '#' ? TK_PRIV : TK_IDENT; p->t.esc = esc;
        p->t.i = p->t.end = i;
        return;
    }
    if (digit(c) || (c == '.' && digit(at(p, i + 1)))) { number(p); p->t.end = p->t.i; return; }
    if (c == '"' || c == '\'') {
        uint32_t k = 0, a = ++i;
        while (at(p, i) != c && at(p, i) != '\\' && i < p->n && p->s[i] != '\n') i++;
        if (at(p, i) == c) p->t.str = pin(p, p->s + a, i - a);
        else {
            put(p, &k, p->s + a, i - a);
            while (at(p, i) != c) {
                if (i >= p->n || p->s[i] == '\n') { fail(p, "Unterminated string"); return; }
                if (p->s[i] == '\\') { i++; escape(p, &i, &k); if (p->err) return; } else { put(p, &k, p->s + i, 1); i++; }
            }
            p->t.str = pin(p, k ? p->buf : "", k);
        }
        p->t.tok = TK_STR; p->t.i = p->t.end = i + 1;
        return;
    }
    if (c == '`') { p->t.i++; tmpl_part(p); return; }
    static const struct { char s[5]; int16_t tok, op; } ops[] = {      /* довші - раніше */
        { ">>>=", TK_ASSIGN_OP, TK_USHR }, { "...", TK_DOTS, 0 }, { "===", TK_SEQ, 0 }, { "!==", TK_SNE, 0 }, { "**=", TK_ASSIGN_OP, TK_POW }, { "<<=", TK_ASSIGN_OP, TK_SHL }, { ">>=", TK_ASSIGN_OP, TK_SHR },
        { ">>>", TK_USHR, 0 }, { "&&=", TK_ASSIGN_OP, TK_AND }, { "||=", TK_ASSIGN_OP, TK_OR }, { "?\?=", TK_ASSIGN_OP, TK_NULLISH }, { "=>", TK_ARROW, 0 }, { "==", TK_EQ, 0 }, { "!=", TK_NE, 0 },
        { "<=", TK_LE, 0 }, { ">=", TK_GE, 0 }, { "&&", TK_AND, 0 }, { "||", TK_OR, 0 }, { "??", TK_NULLISH, 0 }, { "++", TK_INC, 0 }, { "--", TK_DEC, 0 }, { "<<", TK_SHL, 0 }, { ">>", TK_SHR, 0 },
        { "**", TK_POW, 0 }, { "+=", TK_ASSIGN_OP, '+' }, { "-=", TK_ASSIGN_OP, '-' }, { "*=", TK_ASSIGN_OP, '*' }, { "/=", TK_ASSIGN_OP, '/' }, { "%=", TK_ASSIGN_OP, '%' }, { "&=", TK_ASSIGN_OP, '&' },
        { "|=", TK_ASSIGN_OP, '|' }, { "^=", TK_ASSIGN_OP, '^' } };
    if (c == '?' && at(p, i + 1) == '.' && !digit(at(p, i + 2))) { p->t.tok = TK_OPT; p->t.i = p->t.end = i + 2; return; }
    for (uint32_t k = 0; k < sizeof ops / sizeof ops[0]; k++) {
        uint32_t l = (uint32_t)strlen(ops[k].s);
        if (ops[k].s[0] == c && p->n - i >= l && !memcmp(p->s + i, ops[k].s, l)) { p->t.tok = ops[k].tok; p->t.op = ops[k].op; p->t.i = p->t.end = i + l; return; }
    }
    p->t.tok = (uint8_t)c; p->t.i = p->t.end = i + 1;
}
static uint32_t regex_end(const struct ps *p, uint32_t i) {      /* i - після '/'; місце закривного '/' або 0 */
    for (int cls = 0; i < p->n && p->s[i] != '\n'; i++) {
        if (p->s[i] == '\\') i++;
        else if (p->s[i] == '[') cls = 1; else if (p->s[i] == ']') cls = 0;
        else if (p->s[i] == '/' && !cls) return i;
    }
    return 0;
}

/* ================= допоміжне ================= */
static int word(const struct ps *p, const char *w) { return p->t.tok == TK_IDENT && !p->t.esc && ks_eq(p->t.str->s, w); }
static int eat(struct ps *p, int tok) { if (p->t.tok != tok) return 0; next(p); return 1; }
static int eatw(struct ps *p, const char *w) { if (!word(p, w)) return 0; next(p); return 1; }
static void expect(struct ps *p, int tok) {
    if (eat(p, tok)) return;
    static char m[64]; char c[2] = { (char)tok, 0 };
    ks_cpy(m, p->t.tok == TK_EOF ? "Unexpected end of input, expected '" : "Unexpected token, expected '", sizeof m); ks_cat(m, tok < 256 ? c : "=>", sizeof m); ks_cat(m, "'", sizeof m);
    fail(p, m);
}
static struct an *mk(struct ps *p, int op, struct an *a, struct an *b) {
    struct an *n = pool_alloc(&p->j->pool, sizeof *n);
    n->op = (uint8_t)op; n->a = a; n->b = b; n->line = p->t.line;
    return n;
}
static int reserved(const char *s) {
    static const char *const w[] = { "break", "case", "catch", "class", "const", "continue", "debugger", "default", "delete", "do", "else", "export", "extends", "finally", "for", "function", "if", "import",
        "in", "instanceof", "new", "return", "super", "switch", "this", "throw", "try", "typeof", "var", "void", "while", "with", "null", "true", "false", "enum" };
    for (uint32_t i = 0; i < sizeof w / sizeof w[0]; i++) if (w[i][0] == s[0] && ks_eq(w[i], s)) return 1;
    return 0;
}
static struct jstr *ident(struct ps *p) {
    if (p->t.tok != TK_IDENT || reserved(p->t.str->s)) { fail(p, p->t.tok == TK_EOF ? "Unexpected end of input" : "Unexpected token, expected a name"); return p->j->k_empty; }
    struct jstr *s = p->t.str;
    next(p);
    return s;
}
static void semi(struct ps *p) {                           /* крапка з комою або місце, де її додає мова */
    if (eat(p, ';') || p->t.tok == '}' || p->t.tok == TK_EOF || p->t.nl) return;
    fail(p, "Unexpected token, expected ';'");
}

/* ================= області видимості ================= */
static struct scope *scope_new(struct ps *p, int func) {
    struct scope *s = pool_alloc(&p->j->pool, sizeof *s);
    s->up = p->sc; s->func = func; s->ftail = &s->fdecl; s->fn = p->fn;
    p->sc = s;
    return s;
}
static uint32_t declare(struct ps *p, struct scope *s, struct jstr *name, int kind) {
    for (uint32_t i = 0; i < s->n; i++) if (s->names[i] == name) {
        if ((kind == D_LET || kind == D_CONST) && s->kind[i] != D_PARAM) fail(p, "Identifier has already been declared");
        if (kind == D_LET || kind == D_CONST) s->kind[i] = (uint8_t)kind;
        return i;
    }
    if (s->n >= 60000) { fail(p, "Too many variables"); return 0; }
    if (s->n == s->cap) {
        uint32_t c = s->cap ? s->cap * 2 : 4;
        struct jstr **q = pool_alloc(&p->j->pool, c * sizeof *q);
        uint8_t *k = pool_alloc(&p->j->pool, c);
        memcpy(q, s->names, s->n * sizeof *q); memcpy(k, s->kind, s->n);
        pool_free(&p->j->pool, s->names, s->cap * sizeof *q); pool_free(&p->j->pool, s->kind, s->cap);
        s->names = q; s->kind = k; s->cap = c;
    }
    s->names[s->n] = name; s->kind[s->n] = (uint8_t)kind;
    return s->n++;
}
static struct scope *func_scope(struct ps *p) { struct scope *s = p->sc; while (!s->func || s->func == 3) s = s->up; return s; }
/* Верхній рівень скрипту не має області: його імена - властивості глобального об'єкта */
static void declare_in(struct ps *p, struct jstr *name, int kind) {
    struct scope *s = kind == D_VAR || kind == D_FUNC ? func_scope(p) : p->sc;
    if (s->func == 2) { if (kind == D_VAR) declare(p, s, name, D_VAR); return; }
    declare(p, s, name, kind);
}
static void declare_pat(struct ps *p, struct an *n, int kind) {
    if (!n || p->err) return;
    switch (n->op) {
    case E_IDENT: declare_in(p, n->u.str, kind); break;
    case E_ASSIGN: declare_pat(p, n->a, kind); break;
    case E_SPREAD: declare_pat(p, n->a, kind); break;
    case E_ARRAY: for (struct an *q = n->a; q; q = q->next) declare_pat(p, q, kind); break;
    case E_OBJECT: for (struct an *q = n->a; q; q = q->next) declare_pat(p, q->b, kind); break;
    case E_HOLE: break;
    default: fail(p, "Invalid destructuring target");
    }
}
static int valid_target(const struct an *n) {
    if (n->op == E_IDENT || n->op == E_DOT || n->op == E_INDEX) return 1;
    if (n->paren) return 0;
    if (n->op == E_ASSIGN) return !n->fl && valid_target(n->a);
    if (n->op == E_SPREAD) return valid_target(n->a);
    if (n->op == E_HOLE) return 1;
    if (n->op == E_ARRAY) { for (const struct an *q = n->a; q; q = q->next) if (!valid_target(q)) return 0; return 1; }
    if (n->op == E_OBJECT) { for (const struct an *q = n->a; q; q = q->next) if (((q->fl & 15) != PR_INIT && (q->fl & 15) != PR_SPREAD) || !valid_target(q->b)) return 0; return 1; }
    return 0;
}

/* ================= функції ================= */
static struct an *expr(struct ps *p);
static struct an *assign(struct ps *p);
static struct an *stmt(struct ps *p);
static struct an *stmts(struct ps *p, int end);
static struct an *primary(struct ps *p);
static struct an *binding(struct ps *p) {                   /* ім'я або шаблон деструктуризації */
    if (p->t.tok == '[' || p->t.tok == '{') { struct an *n = primary(p); if (!p->err && !valid_target(n)) fail(p, "Invalid destructuring pattern"); return n; }
    struct an *n = mk(p, E_IDENT, 0, 0);
    n->u.str = ident(p);
    return n;
}
static struct fn *fn_begin(struct ps *p, struct fn **of, struct scope **os) {
    struct fn *f = pool_alloc(&p->j->pool, sizeof *f);
    for (struct scope *s = p->sc; s; s = s->up) s->captured = 1;       /* змінні назовні може втримати замикання */
    *of = p->fn; *os = p->sc;
    f->name = p->j->k_empty; f->args_slot = -1; f->text = p->s; f->file = p->j->name; f->simple = 1;
    p->fn = f;
    f->sc = scope_new(p, 1);
    return f;
}
static void add_param(struct ps *p, struct fn *f, struct an ***tail, struct an *n) {
    if (n->op != E_IDENT) f->simple = 0;
    if (n->op != E_ASSIGN && n->op != E_SPREAD && f->nparams >= 0) f->nparams++;
    uint32_t before = f->sc->n;
    declare_pat(p, n, D_PARAM);
    if (f->simple && f->sc->n == before) f->simple = 0;       /* два параметри з одним іменем */
    n->next = 0; **tail = n; *tail = &n->next;
}
static void params(struct ps *p, struct fn *f) {            /* після '(' і до ')' включно */
    struct an **tail = &f->params;
    while (p->t.tok != ')' && p->t.tok != TK_EOF) {
        struct an *n;
        if (eat(p, TK_DOTS)) n = mk(p, E_SPREAD, binding(p), 0);
        else { n = binding(p); if (eat(p, '=')) n = mk(p, E_ASSIGN, n, assign(p)); }
        add_param(p, f, &tail, n);
        if (!eat(p, ',')) break;
    }
    expect(p, ')');
}
static void fn_body(struct ps *p, struct fn *f, int arrow) {
    int in = p->no_in;
    p->no_in = 0;
    if (arrow && p->t.tok != '{') {
        p->no_in = in;
        f->expr = 1; f->body = assign(p); f->end = p->prev_end;
    } else {
        expect(p, '{');
        f->body = stmts(p, '}');
        f->end = p->t.end;
    }
    p->no_in = in;
    if (f->uses_args && !f->arrow) { for (uint32_t i = 0; i < f->sc->n; i++) if (f->sc->names[i] == p->j->k_arguments) return; f->args_slot = (int)declare(p, f->sc, p->j->k_arguments, D_VAR); }
}
static void fn_end(struct ps *p, struct fn *f, struct fn *of, struct scope *os) {
    p->fn = of; p->sc = os;
    if (f->arrow && f->uses_args && of) of->uses_args = 1;    /* arguments стрілки - це arguments зовнішньої функції */
    if (!f->expr) expect(p, '}');                            /* '}' читаємо вже у зовнішньому контексті */
}
static struct an *fn_node(struct ps *p, struct fn *f) { struct an *n = mk(p, E_FUNC, 0, 0); n->u.fn = f; return n; }
/* Поточна лексема - '(' параметрів */
static struct an *fn_rest(struct ps *p, struct jstr *name, int async, int gen, int method, uint32_t start) {
    struct fn *of; struct scope *os;
    struct fn *f = fn_begin(p, &of, &os);
    if (name) f->name = name;
    f->async = async; f->gen = gen; f->method = method; f->src = start;
    expect(p, '(');
    params(p, f);
    fn_body(p, f, 0);
    fn_end(p, f, of, os);
    return fn_node(p, f);
}
static struct an *function(struct ps *p, int async, int decl, uint32_t start) {      /* після слова function */
    int gen = eat(p, '*');
    struct jstr *name = 0;
    if (p->t.tok == TK_IDENT) name = ident(p); else if (decl) return fail(p, "Function name expected");
    if (decl || !name) return fn_rest(p, name, async, gen, 0, start);
    struct scope *os = p->sc, *s = scope_new(p, 0);           /* ім'я функції-виразу видно лише в ній самій */
    declare(p, s, name, D_VAR);
    struct an *n = fn_rest(p, name, async, gen, 0, start);
    if (n->op == E_FUNC) n->u.fn->self = s;
    p->sc = os;
    return n;
}
static int is_arrow(struct ps *p) {                         /* '(' - це початок параметрів стрілки? Дивимось за парну дужку */
    struct lx save = p->t; uint32_t pe = p->prev_end;
    int d = 0, r = 0, prev = 0;
    while (p->t.tok != TK_EOF && !p->err) {
        int t = p->t.tok;
        if (t == '(' || t == '[' || t == '{') d++;
        else if (t == ')' || t == ']' || t == '}') { if (!--d) { next(p); r = p->t.tok == TK_ARROW && !p->t.nl; break; } }
        else if (t == TK_TMPL && p->t.op) {                  /* `...${ - пропустити вираз і продовжити шаблон */
            int q = 1;
            next(p);
            while (p->t.tok != TK_EOF && !p->err) { if (p->t.tok == '{') q++; if (p->t.tok == '}' && !--q) { tmpl_part(p); if (!p->t.op) break; q = 1; } next(p); }
        } else if (t == '/' || (t == TK_ASSIGN_OP && p->t.op == '/')) {
            if (!(prev == TK_IDENT || prev == TK_NUM || prev == TK_STR || prev == ')' || prev == ']' || prev == '}' || prev == TK_TMPL)) { uint32_t e = regex_end(p, p->t.start + 1); if (e) p->t.i = e + 1; prev = ')'; next(p); continue; }
        }
        prev = t == TK_IDENT && reserved(p->t.str->s) && !ks_eq(p->t.str->s, "this") && !ks_eq(p->t.str->s, "super") ? 0 : t;
        next(p);
    }
    if (p->err) { p->err = 0; p->j->thrown = 0; }             /* помилку (якщо справжня) знайде звичайний розбір */
    p->t = save; p->prev_end = pe;
    return r;
}
static struct an *arrow(struct ps *p, int async, uint32_t start) {      /* "(a, b) =>" або "a =>" */
    struct fn *of; struct scope *os;
    struct fn *f = fn_begin(p, &of, &os);
    f->arrow = 1; f->async = async; f->src = start;
    if (eat(p, '(')) params(p, f);
    else { struct an *n = mk(p, E_IDENT, 0, 0), **tail = &f->params; n->u.str = ident(p); add_param(p, f, &tail, n); }
    expect(p, TK_ARROW);
    fn_body(p, f, 1);
    fn_end(p, f, of, os);
    return fn_node(p, f);
}

/* ================= об'єкти і класи ================= */
/* Ім'я властивості. comp = 1: [вираз], тоді повертає його, інакше E_STR */
static struct an *prop_name(struct ps *p, int *comp) {
    struct an *n = mk(p, E_STR, 0, 0);
    *comp = 0;
    if (p->t.tok == TK_IDENT || p->t.tok == TK_STR || p->t.tok == TK_PRIV) { n->u.str = p->t.str; next(p); }
    else if (p->t.tok == TK_NUM) { struct jstr *s = intern(p->j, num_str(p->j, p->t.num)); s->pinned = 1; n->u.str = s; next(p); }
    else if (eat(p, '[')) { int in = p->no_in; p->no_in = 0; n = assign(p); p->no_in = in; *comp = 1; expect(p, ']'); }
    else fail(p, "Unexpected token, expected a property name");
    return n;
}
static int name_next(const struct ps *p) { return p->t.tok != ',' && p->t.tok != '(' && p->t.tok != '}' && p->t.tok != ':' && p->t.tok != '=' && p->t.tok != ';' && p->t.tok != TK_EOF; }
static struct an *member(struct ps *p, int cls) {           /* один елемент літерала об'єкта або тіла класу */
    struct an *n = mk(p, E_PROP, 0, 0);
    int async = 0, gen = 0, kind = PR_INIT, comp, st = 0;
    uint32_t start = p->t.start;
    if (cls && word(p, "static")) {
        struct lx s = p->t; uint32_t pe = p->prev_end;
        next(p);
        if (p->t.tok == '{') {                               /* static { ... } */
            struct fn *of; struct scope *os; struct fn *f = fn_begin(p, &of, &os);
            f->method = 1; fn_body(p, f, 0); fn_end(p, f, of, os);
            n->fl = PR_STATIC | PR_SPREAD; n->b = fn_node(p, f);
            return n;
        }
        if (name_next(p)) st = PR_STATIC; else { p->t = s; p->prev_end = pe; }
    }
    if (!cls && eat(p, TK_DOTS)) { n->fl = PR_SPREAD; n->b = assign(p); return n; }
    struct lx s = p->t; uint32_t pe = p->prev_end;
    if (word(p, "async")) { next(p); if (name_next(p) && !p->t.nl) async = 1; else { p->t = s; p->prev_end = pe; } }
    if (eat(p, '*')) gen = 1;
    s = p->t; pe = p->prev_end;
    if (!async && !gen && (word(p, "get") || word(p, "set"))) { int g = word(p, "get"); next(p); if (name_next(p)) kind = g ? PR_GET : PR_SET; else { p->t = s; p->prev_end = pe; } }
    int id = p->t.tok == TK_IDENT; struct jstr *nm = p->t.str;
    n->a = prop_name(p, &comp);
    if (comp) n->fl |= PR_COMP;
    n->fl |= (uint8_t)st;
    struct jstr *fname = comp ? 0 : n->a->u.str;
    if (p->t.tok == '(') {
        n->b = fn_rest(p, fname, async, gen, 1, start);
        n->fl |= kind ? (uint8_t)kind : PR_METHOD;
        return n;
    }
    if (cls) {                                               /* поле класу: значення обчислює функція-метод */
        struct fn *of; struct scope *os; struct fn *f = fn_begin(p, &of, &os);
        f->method = 1; f->expr = 1; f->arrow = 0;
        if (eat(p, '=')) f->body = assign(p); else { f->body = mk(p, E_UN, mk(p, E_NULL, 0, 0), 0); f->body->fl = 'v'; }
        p->fn = of; p->sc = os;
        semi(p);
        n->fl |= PR_FIELD; n->b = fn_node(p, f);
        return n;
    }
    if (eat(p, ':')) { n->b = assign(p); if (n->b->op == E_FUNC && !n->b->u.fn->name->len && fname) n->b->u.fn->name = fname; return n; }
    if (!id || reserved(nm->s)) return fail(p, "Unexpected token in object literal");
    n->b = mk(p, E_IDENT, 0, 0); n->b->u.str = nm; n->b->fl = p->with > 0;           /* скорочення {a} або {a = 1} у шаблоні */
    if (nm == p->j->k_arguments) p->fn->uses_args = 1;
    if (eat(p, '=')) n->b = mk(p, E_ASSIGN, n->b, assign(p));
    return n;
}
static struct an *class_(struct ps *p, struct jstr *name) {  /* після слова class та імені */
    struct an *n = mk(p, E_CLASS, 0, 0), **tail = &n->b;
    struct scope *os = p->sc, *s = scope_new(p, 0);
    n->c = mk(p, E_STR, 0, 0); n->c->u.str = name ? name : p->j->k_empty;
    if (name) declare(p, s, name, D_CONST);
    n->u.sc = s;
    uint32_t start = p->t.start;
    if (eatw(p, "extends")) { p->no_in = 0; struct an *e = primary(p); n->a = e; }
    expect(p, '{');
    while (p->t.tok != '}' && p->t.tok != TK_EOF) {
        if (eat(p, ';')) continue;
        struct an *m = member(p, 1);
        if (!p->err && (m->fl & 15) == PR_METHOD && !(m->fl & (PR_STATIC | PR_COMP)) && ks_eq(m->a->u.str->s, "constructor")) { m->b->u.fn->ctor = 1; m->b->u.fn->derived = n->a != 0; m->b->u.fn->name = n->c->u.str; m->b->u.fn->src = start; }
        *tail = m; tail = &m->next;
    }
    p->sc = os;
    expect(p, '}');
    return n;
}

/* ================= вирази ================= */
static struct an *template(struct ps *p) {                  /* частини: E_STR, вираз, E_STR ... */
    struct an *n = mk(p, E_TMPL, 0, 0), **tail = &n->a;
    for (;;) {
        struct an *q = mk(p, E_STR, 0, 0);
        int more = p->t.op;
        q->u.str = p->t.str; *tail = q; tail = &q->next;
        next(p);
        if (!more || p->err) return n;
        int in = p->no_in; p->no_in = 0;
        q = mk(p, E_SEQ, expr(p), 0);
        p->no_in = in;
        *tail = q; tail = &q->next;
        if (p->t.tok != '}') return fail(p, "Unterminated template expression");
        p->t.i = p->t.end;
        tmpl_part(p);
        if (p->err) return n;
    }
}
static struct an *primary_atom(struct ps *p);
static struct an *args(struct ps *p) {                      /* після '(' */
    struct an *first = 0, **tail = &first;
    int in = p->no_in; p->no_in = 0;
    while (p->t.tok != ')' && p->t.tok != TK_EOF) {
        struct an *n = p->t.tok == TK_DOTS ? (next(p), mk(p, E_SPREAD, assign(p), 0)) : assign(p);
        *tail = n; tail = &n->next;
        if (!eat(p, ',')) break;
    }
    p->no_in = in;
    expect(p, ')');
    return first;
}
static struct an *postfix(struct ps *p, struct an *n, int calls) {
    int chain = 0;
    for (;;) {
        if (p->err) return n;
        struct an *q;
        int opt = 0;
        if (p->t.tok == TK_OPT) {
            if (!calls) return fail(p, "Invalid optional chain");
            next(p); opt = chain = 1;
            if (p->t.tok != '(' && p->t.tok != '[') goto dot;
        }
        if (!opt && eat(p, '.')) {
dot:
            q = mk(p, E_DOT, n, 0);
            if (p->t.tok != TK_IDENT && p->t.tok != TK_PRIV) return fail(p, "Unexpected token after '.'");
            q->u.str = p->t.str; next(p);
        } else if (eat(p, '[')) { int in = p->no_in; p->no_in = 0; q = mk(p, E_INDEX, n, expr(p)); p->no_in = in; expect(p, ']'); }
        else if (calls && eat(p, '(')) q = mk(p, E_CALL, n, args(p));
        else if (p->t.tok == TK_TMPL) { q = mk(p, E_TAGGED, n, 0); q->b = template(p); }
        else break;
        q->fl = (uint8_t)opt;
        n = q;
    }
    return chain ? mk(p, E_CHAIN, n, 0) : n;
}
static struct an *new_(struct ps *p) {                      /* після слова new */
    if (eat(p, '.')) { next(p); return mk(p, E_NEWT, 0, 0); }
    struct an *c = eatw(p, "new") ? new_(p) : postfix(p, primary_atom(p), 0);
    struct an *n = mk(p, E_NEW, c, 0);
    if (eat(p, '(')) n->b = args(p);
    return n;
}
static struct an *primary_atom(struct ps *p) {
    struct an *n;
    uint32_t start = p->t.start;
    if (++p->depth > 250) { p->depth--; return fail(p, "Too deeply nested code"); }
    switch (p->t.tok) {
    case TK_NUM: n = mk(p, E_NUM, 0, 0); n->u.num = p->t.num; next(p); break;
    case TK_STR: n = mk(p, E_STR, 0, 0); n->u.str = p->t.str; next(p); break;
    case TK_TMPL: n = template(p); break;
    case '(': {
        if (is_arrow(p)) { n = arrow(p, 0, start); break; }
        int in = p->no_in; p->no_in = 0;
        next(p); n = expr(p); p->no_in = in;
        expect(p, ')');
        if (n->op == E_CHAIN || n->op == E_ARRAY || n->op == E_OBJECT || n->op == E_NULLISH) n->paren = 1;
        break;
    }
    case '[': {
        int in = p->no_in; p->no_in = 0;
        next(p); n = mk(p, E_ARRAY, 0, 0);
        struct an **tail = &n->a;
        while (p->t.tok != ']' && p->t.tok != TK_EOF) {
            struct an *q = p->t.tok == ',' ? mk(p, E_HOLE, 0, 0) : p->t.tok == TK_DOTS ? (next(p), mk(p, E_SPREAD, assign(p), 0)) : assign(p);
            *tail = q; tail = &q->next;
            if (!eat(p, ',')) break;
        }
        p->no_in = in;
        expect(p, ']');
        break;
    }
    case '{': {
        int in = p->no_in; p->no_in = 0;
        next(p); n = mk(p, E_OBJECT, 0, 0);
        struct an **tail = &n->a;
        while (p->t.tok != '}' && p->t.tok != TK_EOF) { struct an *q = member(p, 0); *tail = q; tail = &q->next; if (!eat(p, ',')) break; }
        p->no_in = in;
        expect(p, '}');
        break;
    }
    case '/': case TK_ASSIGN_OP: {
        uint32_t a = p->t.start + 1, e = p->s[p->t.start] == '/' ? regex_end(p, a) : 0, f = e + 1;
        if (!e) { n = fail(p, "Unexpected token"); break; }
        while (id_ch(at(p, f))) f++;
        n = mk(p, E_REGEX, 0, 0);
        n->u.str = pin(p, p->s + a, e - a);
        n->a = mk(p, E_STR, 0, 0); n->a->u.str = pin(p, p->s + e + 1, f - e - 1);
        p->t.i = f; p->t.end = f;
        next(p);
        break;
    }
    case TK_PRIV: n = mk(p, E_STR, 0, 0); n->u.str = p->t.str; next(p); break;      /* #x in obj */
    case TK_IDENT: {
        const char *w = p->t.str->s;
        if (word(p, "function")) { next(p); n = function(p, 0, 0, start); break; }
        if (word(p, "class")) { next(p); n = class_(p, p->t.tok == TK_IDENT && !word(p, "extends") ? ident(p) : 0); break; }
        if (word(p, "new")) { next(p); n = new_(p); break; }
        if (word(p, "this")) { n = mk(p, E_THIS, 0, 0); next(p); break; }
        if (word(p, "null")) { n = mk(p, E_NULL, 0, 0); next(p); break; }
        if (word(p, "true")) { n = mk(p, E_TRUE, 0, 0); next(p); break; }
        if (word(p, "false")) { n = mk(p, E_FALSE, 0, 0); next(p); break; }
        if (word(p, "super")) { n = mk(p, E_SUPER, 0, 0); next(p); break; }
        if (word(p, "import")) {                             /* import(...) - завжди відмова, import.meta - порожній об'єкт */
            next(p);
            if (eat(p, '.')) { next(p); n = mk(p, E_OBJECT, 0, 0); break; }
            n = mk(p, E_IDENT, 0, 0); n->u.str = pin(p, " import", 7);
            break;
        }
        if (word(p, "async")) {
            struct lx s = p->t; uint32_t pe = p->prev_end;
            next(p);
            if (!p->t.nl && eatw(p, "function")) { n = function(p, 1, 0, start); break; }
            if (!p->t.nl && ((p->t.tok == '(' && is_arrow(p)) || (p->t.tok == TK_IDENT && !reserved(p->t.str->s)))) { n = arrow(p, 1, start); break; }
            p->t = s; p->prev_end = pe;
        }
        if (reserved(w)) { n = fail(p, "Unexpected reserved word"); break; }
        struct lx s = p->t; uint32_t pe = p->prev_end;
        next(p);
        if (p->t.tok == TK_ARROW && !p->t.nl) { p->t = s; p->prev_end = pe; n = arrow(p, 0, start); break; }
        n = mk(p, E_IDENT, 0, 0); n->u.str = s.str; n->fl = p->with > 0;
        if (s.str == p->j->k_arguments) p->fn->uses_args = 1;
        break;
    }
    default: n = fail(p, p->t.tok == TK_EOF ? "Unexpected end of input" : "Unexpected token");
    }
    p->depth--;
    return n;
}
static struct an *primary(struct ps *p) { return postfix(p, primary_atom(p), 1); }

static struct an *unary(struct ps *p) {
    int t = p->t.tok, op = 0;
    if (t == '!' || t == '~' || t == '+' || t == '-') op = t;
    else if (word(p, "typeof")) op = 't'; else if (word(p, "void")) op = 'v'; else if (word(p, "delete")) op = 'd';
    if (op) {
        if (++p->depth > 250) return fail(p, "Too deeply nested code");
        next(p);
        struct an *n = mk(p, E_UN, unary(p), 0);
        p->depth--;
        n->fl = (uint8_t)op;
        if (op == '-' && n->a->op == E_NUM) { n->a->u.num = -n->a->u.num; return n->a; }
        if (p->t.tok == TK_POW) return fail(p, "Unary operator before ** needs parentheses");
        return n;
    }
    if (t == TK_INC || t == TK_DEC) {
        next(p);
        struct an *n = mk(p, E_INC, unary(p), 0);
        n->fl = t == TK_INC ? 1 : 0;                         /* біт 0: +1, біт 1: постфікс */
        if (!p->err && n->a->op != E_IDENT && n->a->op != E_DOT && n->a->op != E_INDEX) return fail(p, "Invalid increment operand");
        return n;
    }
    if (word(p, "await") && p->fn->async) { next(p); return mk(p, E_AWAIT, unary(p), 0); }
    struct an *n = primary(p);
    if ((p->t.tok == TK_INC || p->t.tok == TK_DEC) && !p->t.nl) {
        if (n->op != E_IDENT && n->op != E_DOT && n->op != E_INDEX) return fail(p, "Invalid increment operand");
        n = mk(p, E_INC, n, 0); n->fl = (uint8_t)(2 | (p->t.tok == TK_INC));
        next(p);
    }
    if (p->t.tok == TK_POW) { next(p); struct an *q = mk(p, E_BIN, n, unary(p)); q->fl = 'p'; return q; }      /* правоасоціативне: праворуч знову unary */
    return n;
}
static int prec(const struct ps *p, int *op) {              /* пріоритет бінарної операції; *op - код для E_BIN */
    int t = p->t.tok;
    *op = t;
    switch (t) {
    case TK_NULLISH: return 1;
    case TK_OR: return 2;
    case TK_AND: return 3;
    case '|': return 4;
    case '^': return 5;
    case '&': return 6;
    case TK_EQ: *op = 'e'; return 7;
    case TK_NE: *op = 'n'; return 7;
    case TK_SEQ: *op = 'E'; return 7;
    case TK_SNE: *op = 'N'; return 7;
    case '<': case '>': return 8;
    case TK_LE: *op = 'l'; return 8;
    case TK_GE: *op = 'g'; return 8;
    case TK_SHL: *op = 'L'; return 9;
    case TK_SHR: *op = 'R'; return 9;
    case TK_USHR: *op = 'U'; return 9;
    case '+': case '-': return 10;
    case '*': case '/': case '%': return 11;
    case TK_IDENT: if (word(p, "instanceof")) { *op = 'i'; return 8; } if (word(p, "in") && !p->no_in) { *op = 'o'; return 8; } return 0;
    default: return 0;
    }
}
static struct an *binary(struct ps *p, int min) {
    struct an *l = unary(p);
    for (int op, pr; !p->err && (pr = prec(p, &op)) > min;) {
        next(p);
        struct an *r = binary(p, pr);
        l = mk(p, op == TK_AND ? E_AND : op == TK_OR ? E_OR : op == TK_NULLISH ? E_NULLISH : E_BIN, l, r);
        l->fl = (uint8_t)(op < 256 ? op : 0);
    }
    return l;
}
static struct an *assign(struct ps *p) {
    if (p->err) return fail(p, "");
    if (++p->depth > 250) { p->depth--; return fail(p, "Too deeply nested code"); }
    struct an *n;
    if (word(p, "yield") && p->fn->gen) {
        next(p);
        n = mk(p, E_YIELD, 0, 0);
        if (eat(p, '*')) n->fl = 1;
        if (!p->t.nl && p->t.tok != ')' && p->t.tok != ']' && p->t.tok != '}' && p->t.tok != ',' && p->t.tok != ';' && p->t.tok != ':' && p->t.tok != TK_EOF) n->a = assign(p);
        p->depth--;
        return n;
    }
    n = binary(p, 0);
    if (eat(p, '?')) {
        int in = p->no_in; p->no_in = 0;
        struct an *q = mk(p, E_COND, n, assign(p));
        p->no_in = in;
        expect(p, ':');
        q->c = assign(p); n = q;
    } else if (p->t.tok == '=' || p->t.tok == TK_ASSIGN_OP) {
        int op = p->t.op, simple = n->op == E_IDENT || n->op == E_DOT || n->op == E_INDEX;
        if (op ? !simple : !valid_target(n) || n->op == E_ASSIGN) { p->depth--; return fail(p, "Invalid assignment target"); }
        next(p);
        struct an *q = mk(p, E_ASSIGN, n, assign(p));
        static const struct { int t; char c; } m[] = { { TK_USHR, 'U' }, { TK_SHL, 'L' }, { TK_SHR, 'R' }, { TK_POW, 'p' }, { TK_AND, 'A' }, { TK_OR, 'O' }, { TK_NULLISH, 'Q' } };
        for (uint32_t i = 0; i < sizeof m / sizeof m[0]; i++) if (op == m[i].t) op = m[i].c;
        q->fl = (uint8_t)op;
        if (n->op == E_IDENT && q->b->op == E_FUNC && !q->b->u.fn->name->len) q->b->u.fn->name = n->u.str;
        n = q;
    }
    p->depth--;
    return n;
}
static struct an *expr(struct ps *p) {
    struct an *n = assign(p);
    if (p->t.tok != ',') return n;
    struct an *q = mk(p, E_SEQ, n, 0), **tail = &n->next;     /* списком, а не деревом: у мініфікованому коді їх сотні */
    while (p->t.tok == ',' && !p->err) { next(p); struct an *e = assign(p); if (p->err) break; *tail = e; tail = &e->next; }
    return q;
}

/* ================= інструкції ================= */
static struct an *var_list(struct ps *p, int kind, int in_for) {      /* після var/let/const */
    struct an *n = mk(p, S_VAR, 0, 0), **tail = &n->a;
    n->fl = (uint8_t)kind;
    do {
        struct an *d = mk(p, E_ASSIGN, binding(p), 0);
        if (p->err) return n;
        declare_pat(p, d->a, kind);
        if (eat(p, '=')) { d->b = assign(p); if (d->a->op == E_IDENT && d->b->op == E_FUNC && !d->b->u.fn->name->len) d->b->u.fn->name = d->a->u.str; }
        else if (!in_for && (kind == D_CONST || d->a->op != E_IDENT)) return fail(p, "Missing initializer in declaration");
        *tail = d; tail = &d->next;
    } while (eat(p, ','));
    return n;
}
static struct an *block(struct ps *p) {                     /* після '{' і до '}' включно */
    struct scope *os = p->sc;
    struct an *n = mk(p, S_BLOCK, 0, 0);
    n->u.sc = scope_new(p, 0);
    n->a = stmts(p, '}');
    p->sc = os;
    expect(p, '}');
    return n;
}
static int is_let(struct ps *p) {                           /* let - не зарезервоване слово: чи справді це оголошення? */
    if (!word(p, "let")) return 0;
    struct lx s = p->t; uint32_t pe = p->prev_end;
    next(p);
    int r = p->t.tok == '[' || p->t.tok == '{' || (p->t.tok == TK_IDENT && !word(p, "in") && !word(p, "of") && !word(p, "instanceof"));
    p->t = s; p->prev_end = pe;
    return r;
}
static struct an *for_(struct ps *p) {
    struct scope *os = p->sc, *s = scope_new(p, 0);
    struct an *init = 0, *n;
    eatw(p, "await");
    expect(p, '(');
    p->no_in = 1;
    if (p->t.tok != ';') {
        if (eatw(p, "var")) init = var_list(p, D_VAR, 1);
        else if (word(p, "const")) { next(p); init = var_list(p, D_CONST, 1); }
        else if (is_let(p)) { next(p); init = var_list(p, D_LET, 1); }
        else init = expr(p);
    }
    p->no_in = 0;
    int of = word(p, "of"), in = word(p, "in");
    if (init && (of || in)) {
        if (init->op != S_VAR && !valid_target(init)) return fail(p, "Invalid left-hand side in for loop");
        next(p);
        n = mk(p, of ? S_FOROF : S_FORIN, init, of ? assign(p) : expr(p));
        expect(p, ')');
        n->c = stmt(p);
    } else {
        n = mk(p, S_FOR, init, 0);
        expect(p, ';');
        struct an *h = mk(p, S_EMPTY, 0, 0);                 /* h: a - умова, b - крок */
        if (p->t.tok != ';') h->a = expr(p);
        expect(p, ';');
        if (p->t.tok != ')') h->b = expr(p);
        expect(p, ')');
        n->b = h; n->c = stmt(p);
    }
    n->u.sc = s;
    p->sc = os;
    return n;
}
static struct an *try_(struct ps *p) {
    struct an *n = mk(p, S_TRY, 0, 0);
    expect(p, '{');
    n->a = block(p);
    if (eatw(p, "catch")) {
        struct scope *os = p->sc;
        struct an *c = mk(p, S_BLOCK, 0, 0);
        c->u.sc = scope_new(p, 0);
        if (eat(p, '(')) { c->a = binding(p); declare_pat(p, c->a, D_LET); expect(p, ')'); }
        expect(p, '{');
        c->b = block(p);
        n->b = c; p->sc = os;
    }
    if (eatw(p, "finally")) { expect(p, '{'); n->c = block(p); }
    if (!n->b && !n->c) return fail(p, "Missing catch or finally after try");
    return n;
}
static struct an *switch_(struct ps *p) {
    struct an *n = mk(p, S_SWITCH, 0, 0), **tail = &n->b;
    expect(p, '('); n->a = expr(p); expect(p, ')'); expect(p, '{');
    struct scope *os = p->sc;
    n->u.sc = scope_new(p, 0);
    while (p->t.tok != '}' && p->t.tok != TK_EOF) {
        struct an *c = mk(p, S_CASE, 0, 0), **st = &c->b;
        if (eatw(p, "default")) c->fl = 1; else if (eatw(p, "case")) c->a = expr(p); else return fail(p, "Unexpected token in switch");
        expect(p, ':');
        while (p->t.tok != '}' && p->t.tok != TK_EOF && !word(p, "case") && !word(p, "default")) { struct an *q = stmt(p); *st = q; st = &q->next; }
        *tail = c; tail = &c->next;
    }
    p->sc = os;
    expect(p, '}');
    return n;
}
static struct an *fdecl(struct ps *p, int async, uint32_t start) {      /* оголошення функції: створюється при вході в область */
    struct an *f = function(p, async, 1, start), *n = mk(p, S_EMPTY, 0, 0);
    if (p->err) return n;
    declare_in(p, f->u.fn->name, D_FUNC);
    struct an *id = mk(p, E_IDENT, 0, 0), *d = mk(p, E_ASSIGN, id, f);
    id->u.str = f->u.fn->name;
    *p->sc->ftail = d; p->sc->ftail = &d->next;
    return n;
}
static struct an *stmt(struct ps *p) {
    struct an *n;
    uint32_t start = p->t.start;
    if (p->err) return fail(p, "");
    if (++p->depth > 250) { p->depth--; return fail(p, "Too deeply nested code"); }
    if (eat(p, '{')) n = block(p);
    else if (eat(p, ';')) n = mk(p, S_EMPTY, 0, 0);
    else if (p->t.tok != TK_IDENT || p->t.esc) goto expression;
    else if (eatw(p, "var")) { n = var_list(p, D_VAR, 0); semi(p); }
    else if (eatw(p, "const")) { n = var_list(p, D_CONST, 0); semi(p); }
    else if (is_let(p)) { next(p); n = var_list(p, D_LET, 0); semi(p); }
    else if (eatw(p, "function")) n = fdecl(p, 0, start);
    else if (eatw(p, "class")) { struct jstr *nm = ident(p); declare_in(p, nm, D_LET); n = mk(p, S_CLASS, 0, class_(p, nm)); n->a = mk(p, E_IDENT, 0, 0); n->a->u.str = nm; }
    else if (eatw(p, "if")) {
        expect(p, '('); struct an *c = expr(p); expect(p, ')');
        n = mk(p, S_IF, c, stmt(p));
        if (eatw(p, "else")) n->c = stmt(p);
    } else if (eatw(p, "for")) n = for_(p);
    else if (eatw(p, "while")) { expect(p, '('); struct an *c = expr(p); expect(p, ')'); n = mk(p, S_WHILE, c, stmt(p)); }
    else if (eatw(p, "do")) { struct an *b = stmt(p); if (!eatw(p, "while")) fail(p, "Unexpected token, expected 'while'"); expect(p, '('); n = mk(p, S_DO, expr(p), b); expect(p, ')'); eat(p, ';'); }
    else if (word(p, "break") || word(p, "continue")) {
        int b = word(p, "break");
        next(p);
        n = mk(p, b ? S_BREAK : S_CONT, 0, 0);
        if (p->t.tok == TK_IDENT && !p->t.nl) n->u.str = ident(p);
        semi(p);
    } else if (eatw(p, "return")) {
        n = mk(p, S_RETURN, 0, 0);
        if (p->fn->sc->func == 2) return fail(p, "Illegal return statement");
        if (p->t.tok != ';' && p->t.tok != '}' && p->t.tok != TK_EOF && !p->t.nl) n->a = expr(p);
        semi(p);
    } else if (eatw(p, "throw")) { n = mk(p, S_THROW, expr(p), 0); semi(p); }
    else if (eatw(p, "try")) n = try_(p);
    else if (eatw(p, "switch")) n = switch_(p);
    else if (eatw(p, "debugger")) { semi(p); n = mk(p, S_EMPTY, 0, 0); }
    else if (word(p, "import") && at(p, p->t.i) != '(' && at(p, p->t.i) != '.') n = fail(p, "Modules are not supported");
    else if (word(p, "export")) n = fail(p, "Modules are not supported");
    else if (eatw(p, "with")) {
        expect(p, '('); struct an *o = expr(p); expect(p, ')');
        struct scope *os = p->sc, *s = scope_new(p, 3);
        declare(p, s, p->j->k_empty, D_VAR);
        p->with++;
        n = mk(p, S_WITH, o, stmt(p)); n->u.sc = s;
        p->with--; p->sc = os;
    }
    else {
        struct lx s = p->t; uint32_t pe = p->prev_end;
        if (word(p, "async")) { next(p); if (!p->t.nl && eatw(p, "function")) { n = fdecl(p, 1, start); goto done; } p->t = s; p->prev_end = pe; }
        if (!reserved(p->t.str->s)) {
            next(p);
            if (eat(p, ':')) { n = mk(p, S_LABEL, stmt(p), 0); n->u.str = s.str; goto done; }
            p->t = s; p->prev_end = pe;
        }
expression:
        n = mk(p, S_EXPR, 0, 0);
        n->a = expr(p);
        semi(p);
    }
done:
    p->depth--;
    return n;
}
static struct an *stmts(struct ps *p, int end) {
    struct an *first = 0, **tail = &first;
    while (p->t.tok != end && p->t.tok != TK_EOF && !p->err) { struct an *n = stmt(p); if (p->err) break; *tail = n; tail = &n->next; }
    return first;
}

struct fn *js_parse(struct js *j, const char *s, uint32_t n, int body_of) {
    struct ps p;
    struct fn *f = pool_alloc(&j->pool, sizeof *f);
    memset(&p, 0, sizeof p);
    p.j = j; p.s = s; p.n = n; p.t.line = 1; p.fn = f;
    j->gc_off++;                                            /* лексеми живуть лише в структурах розбору */
    f->name = j->k_empty; f->args_slot = -1; f->text = s; f->end = n; f->arrow = !body_of; f->simple = 1;
    f->sc = scope_new(&p, body_of ? 1 : 2);
    f->sc->fn = f;
    next(&p);
    f->body = stmts(&p, TK_EOF);
    pool_free(&j->pool, p.buf, p.cap);
    j->gc_off--;
    return p.err ? 0 : f;
}
