/* Десяткова арифметика для калькулятора: ядро збирається без FPU, та й бухгалтеру потрібні саме десяткові дроби. */
#include "calc.h"
#include "klib.h"

#define P14 100000000000000ull
#define P15 1000000000000000ull
#define EMAX 200

static uint64_t div128(unsigned __int128 a, uint64_t b, uint64_t *rem) {      /* частка має вміщатись у 64 біти */
    uint64_t q, r;
    __asm__("divq %4" : "=a"(q), "=d"(r) : "a"((uint64_t)a), "d"((uint64_t)(a >> 64)), "r"(b) : "cc");
    *rem = r;
    return q;
}
static struct dec norm(uint64_t m, int e, int neg) {        /* рівно 15 цифр, із заокругленням */
    struct dec d = { 0, 0, 0 };
    if (!m) return d;
    while (m >= P15 * 10) { m = m / 10 + (m % 10 >= 5); e++; }
    if (m >= P15) { m = m / 10 + (m % 10 >= 5); e++; }
    while (m < P14) { m *= 10; e--; }
    d.m = m; d.e = e; d.neg = neg;
    return d;
}
static struct dec add(struct dec a, struct dec b) {
    if (!a.m) return b;
    if (!b.m) return a;
    if (a.e < b.e) { struct dec t = a; a = b; b = t; }
    int d = a.e - b.e;
    if (d > 18) return a;
    int k = d < 3 ? d : 3; uint64_t x = a.m, y = b.m;
    for (int i = 0; i < k; i++) x *= 10;
    if (d > k) { uint64_t p = 1; for (int i = k; i < d; i++) p *= 10; y = (y + p / 2) / p; }
    if (a.neg == b.neg) return norm(x + y, a.e - k, a.neg);
    return x >= y ? norm(x - y, a.e - k, a.neg) : norm(y - x, a.e - k, b.neg);
}
static struct dec mul(struct dec a, struct dec b) {
    uint64_t r;
    if (!a.m || !b.m) return norm(0, 0, 0);
    uint64_t q = div128((unsigned __int128)a.m * b.m, P14, &r);
    return norm(q + (r >= P14 / 2), a.e + b.e + 14, a.neg ^ b.neg);
}
static struct dec quot(struct dec a, struct dec b) {        /* b != 0 */
    uint64_t r;
    if (!a.m) return a;
    uint64_t q = div128((unsigned __int128)a.m * P15, b.m, &r);
    return norm(q + (r >= b.m - r), a.e - b.e - 15, a.neg ^ b.neg);
}
static struct dec parse(const char *s) {
    uint64_t m = 0; int e = 0, dot = 0, neg = 0;
    if (*s == '-') { neg = 1; s++; }
    for (; *s; s++) {
        if (*s == ',' || *s == '.') { dot = 1; continue; }
        if (*s < '0' || *s > '9') continue;
        if (m < P15) { m = m * 10 + (uint64_t)(*s - '0'); e -= dot; } else e += !dot;
    }
    return norm(m, e, neg);
}
static void fmt(struct dec d, char *o, uint32_t max, int group) {
    char t[24], z[64]; int n = 0, k = 0;
    uint64_t m = d.m; int e = d.e;
    if (!m) { ks_cpy(o, "0", max); return; }
    for (uint64_t q = m; q % 10 == 0; q /= 10) e++;
    if (e < 0) { e = d.e + 2; m = (m + 50) / 100; } else e = d.e;      /* дроби - 13 цифр, щоб 1 / 3 * 3 було 1; цілі - усі 15 */
    while (m % 10 == 0) { m /= 10; e++; }
    while (m) { t[n++] = (char)('0' + m % 10); m /= 10; }     /* t - цифри від молодшої */
    int point = n + e;                                       /* скільки цифр до коми */
    if (d.neg) z[k++] = '-';
    if (point > 15 || point < -5) {                          /* 1,23e+20 */
        z[k++] = t[--n];
        if (n) { z[k++] = ','; while (n) z[k++] = t[--n]; }
        z[k++] = 'e'; z[k++] = point - 1 < 0 ? '-' : '+'; z[k] = 0;
        ks_catu(z, (uint32_t)(point - 1 < 0 ? 1 - point : point - 1), sizeof z);
        ks_cpy(o, z, max);
        return;
    }
    if (point <= 0) z[k++] = '0';
    for (int i = 0; i < point; i++) { if (group && i && (point - i) % 3 == 0) z[k++] = ' '; z[k++] = n ? t[--n] : '0'; }
    if (n) { z[k++] = ','; for (int i = point; i < 0; i++) z[k++] = '0'; while (n) z[k++] = t[--n]; }
    z[k] = 0;
    ks_cpy(o, z, max);
}

void calc_reset(struct calc *c) { memset(c, 0, sizeof *c); }
static void commit(struct calc *c) { if (c->n) { c->val = parse(c->in); c->typed = 1; } }
static int bad(struct calc *c, struct dec d) { if (d.m && (d.e > EMAX || d.e < -EMAX)) { calc_reset(c); c->err = 1; return 1; } return 0; }
static void say(struct calc *c, const char *op) {            /* дописати число й знак до виразу */
    char t[64]; uint32_t l = (uint32_t)strlen(c->line);
    fmt(c->val, t, sizeof t, 1);
    if (l + strlen(t) + strlen(op) + 4 > sizeof c->line) { ks_cpy(c->line, "...", sizeof c->line); }
    if (c->line[0]) ks_cat(c->line, " ", sizeof c->line);
    ks_cat(c->line, t, sizeof c->line); ks_cat(c->line, " ", sizeof c->line); ks_cat(c->line, op, sizeof c->line);
}
static int fold_prod(struct calc *c) {                       /* val = prod op2 val; 0 = помилка */
    if (c->op2 == '*') c->val = mul(c->prod, c->val);
    if (c->op2 == '/') { if (!c->val.m) { calc_reset(c); c->err = 1; return 0; } c->val = quot(c->prod, c->val); }
    c->op2 = 0;
    return !bad(c, c->val);
}
static int fold_sum(struct calc *c) {
    if (!fold_prod(c)) return 0;
    if (c->op1) { struct dec v = c->val; if (c->op1 == '-') v.neg = !v.neg; c->val = add(c->sum, v); }
    c->op1 = 0;
    return !bad(c, c->val);
}
static const char *sign(char k) { return k == '*' ? "\xC3\x97" : k == '/' ? "\xC3\xB7" : k == '-' ? "\xE2\x88\x92" : k == '+' ? "+" : "="; }

void calc_key(struct calc *c, char k) {
    if (k == '.') k = ',';
    if (k == 'c') { calc_reset(c); return; }
    if (c->err) calc_reset(c);
    if ((k >= '0' && k <= '9') || k == ',') {
        if (c->done) calc_reset(c);
        int digits = 0, dot = 0;
        for (int i = 0; i < c->n; i++) { if (c->in[i] == ',') dot = 1; else if (c->in[i] != '-') digits++; }
        if (k == ',') { if (dot) return; if (!digits) { c->in[c->n++] = '0'; } }
        else if (digits >= 15) return;
        else if (digits == 1 && !dot && c->in[c->n - 1] == '0') c->n--;      /* "05" -> "5" */
        c->in[c->n++] = k; c->in[c->n] = 0;
        commit(c);
        return;
    }
    switch (k) {
    case 'b':
        if (!c->n) return;
        c->in[--c->n] = 0;
        if (c->n == 1 && c->in[0] == '-') c->in[c->n = 0] = 0;
        c->val = parse(c->in); c->typed = c->n > 0;
        return;
    case 'n':
        if (c->n) {
            if (c->in[0] == '-') memmove(c->in, c->in + 1, (size_t)c->n--); else { memmove(c->in + 1, c->in, (size_t)++c->n); c->in[0] = '-'; }
            commit(c);
        } else { c->val.neg = c->val.m ? !c->val.neg : 0; c->typed = 1; if (c->done) c->line[0] = 0; c->done = 0; }
        return;
    case '%': {                                              /* 200 + 10 % = 200 + 20; інакше - сота частина */
        struct dec h = norm(1, -2, 0);
        c->val = mul(c->val, h);
        if (c->op1 && !c->op2) c->val = mul(c->sum, c->val);
        c->n = 0; c->in[0] = 0; c->typed = 1; c->done = 0;
        return;
    }
    case '+': case '-': case '*': case '/': case '=': break;
    default: return;
    }
    if (c->done) { c->line[0] = 0; c->done = 0; c->typed = 1; }
    if (k == '=') {
        if (!c->op1 && !c->op2) { if (!c->typed) return; c->line[0] = 0; say(c, "="); }
        else { say(c, "="); if (!fold_sum(c)) return; }
        c->n = 0; c->in[0] = 0; c->done = 1; c->typed = 1;
        return;
    }
    if (!c->typed && (c->op1 || c->op2)) {                   /* знак після знака - передумали: замінити останній */
        uint32_t l = (uint32_t)strlen(c->line);
        while (l && c->line[l - 1] != ' ') l--;
        c->line[l] = 0; ks_cat(c->line, sign(k), sizeof c->line);
        if (c->op2) { c->val = c->prod; c->op2 = 0; } else { c->val = c->sum; c->op1 = 0; }
    } else say(c, sign(k));
    if (k == '*' || k == '/') { if (!fold_prod(c)) return; c->prod = c->val; c->op2 = k; }
    else { if (!fold_sum(c)) return; c->sum = c->val; c->op1 = k; }
    c->n = 0; c->in[0] = 0; c->typed = 0;
}
void calc_show(const struct calc *c, char *o, uint32_t max) {
    if (c->err) { ks_cpy(o, "Помилка", max); return; }
    if (!c->n) { fmt(c->val, o, max, 1); return; }
    int digits = 0; uint32_t k = 0;                          /* поки вводять - рівно те, що введено, лише з розрядами */
    for (int i = 0; i < c->n && c->in[i] != ','; i++) digits += c->in[i] != '-';
    int left = digits, frac = 0;
    for (int i = 0; i < c->n && k + 3 < max; i++) {
        char ch = c->in[i];
        if (ch == ',') frac = 1;
        if (!frac && ch != '-') { if (left != digits && left % 3 == 0) o[k++] = ' '; left--; }
        o[k++] = ch;
    }
    o[k] = 0;
}
void calc_plain(const struct calc *c, char *o, uint32_t max) {
    calc_show(c, o, max);
    uint32_t w = 0;
    for (uint32_t i = 0; o[i]; i++) if (o[i] != ' ') o[w++] = o[i];
    o[w] = 0;
}
void calc_paste(struct calc *c, const char *s) {
    while (*s == ' ' || *s == '\n') s++;
    int neg = *s == '-', any = 0;
    if (neg) s++;
    if ((*s < '0' || *s > '9') && *s != ',' && *s != '.') return;
    if (c->done) calc_reset(c);
    c->n = 0; c->in[0] = 0;
    for (; *s && *s != '\n'; s++) if ((*s >= '0' && *s <= '9') || *s == ',' || *s == '.') { calc_key(c, *s); any = 1; }
    if (neg && any) calc_key(c, 'n');
}
