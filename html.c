/* Терплячий розбір HTML: невідомі теги ігноруємо, незакриті - пробачаємо. */
#include "html.h"
#include "klib.h"
#include "mem.h"

/* ================= динамічні масиви ================= */
static int grow(void **p, uint32_t *cap, uint32_t need, uint32_t elem) {
    if (need <= *cap) return 1;
    uint32_t nc = *cap ? *cap : 256;
    while (nc < need) nc *= 2;
    void *n = kmalloc(nc * elem);
    if (!n) return 0;
    if (*p) { memcpy(n, *p, *cap * elem); kfree(*p); }
    *p = n; *cap = nc;
    return 1;
}

/* ================= символи ================= */
static const uint16_t cp1251_hi[64] = {
    0x402, 0x403, 0x201A, 0x453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x409, 0x2039, 0x40A, 0x40C, 0x40B, 0x40F,
    0x452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x20, 0x2122, 0x459, 0x203A, 0x45A, 0x45C, 0x45B, 0x45F,
    0xA0, 0x40E, 0x45E, 0x408, 0xA4, 0x490, 0xA6, 0xA7, 0x401, 0xA9, 0x404, 0xAB, 0xAC, 0xAD, 0xAE, 0x407,
    0xB0, 0xB1, 0x406, 0x456, 0x491, 0xB5, 0xB6, 0xB7, 0x451, 0x2116, 0x454, 0xBB, 0x458, 0x405, 0x455, 0x457,
};
static const char latin1[65] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
static const char latin_a[129] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";

/* Шрифт має ASCII, кирилицю і кілька знаків. Решту замінюємо найближчим: рядок ASCII у out або сам символ */
uint32_t to_font(uint32_t cp, const char **s) {
    *s = 0;
    if (cp < 0x7F) return cp;
    if (cp >= 0x410 && cp <= 0x44F) return cp;
    if (cp >= 0x300 && cp <= 0x36F) { *s = ""; return 0; }           /* надрядкові знаки */
    if (cp >= 0xC0 && cp <= 0xFF && cp != 0xD7) return (uint8_t)latin1[cp - 0xC0];
    if (cp >= 0x100 && cp <= 0x17F) return (uint8_t)latin_a[cp - 0x100];
    if (cp >= 0x2000 && cp <= 0x200A) { *s = " "; return 0; }
    if (cp >= 0x1F000) { *s = ""; return 0; }                       /* емодзі */
    switch (cp) {
    case 0xAB: case 0xB7: case 0xBB: case 0xD7: case 0x401: case 0x404: case 0x406: case 0x407: case 0x451: case 0x454:
    case 0x456: case 0x457: case 0x490: case 0x491: case 0x2014: case 0x2022: case 0x2026: case 0x20B4: case 0x2116:
    case 0x2191: case 0x25B2: case 0x25BC: return cp;
    case 0xA0: case 0x202F: case 0x3000: *s = " "; break;
    case 0xAD: case 0x200B: case 0x200C: case 0x200D: case 0x200E: case 0x200F: case 0x2060: case 0xFEFF: case 0xFE0F: *s = ""; break;
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2212: *s = "-"; break;
    case 0x2015: return 0x2014;
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: case 0x2BC: case 0xB4: *s = "'"; break;
    case 0x201C: case 0x201D: case 0x201E: case 0x2033: *s = "\""; break;
    case 0x2039: *s = "<"; break;
    case 0x203A: *s = ">"; break;
    case 0x25CF: case 0x25E6: case 0x25AA: case 0x2219: case 0x25A0: return 0x2022;
    case 0x2190: *s = "<-"; break;
    case 0x2192: *s = "->"; break;
    case 0x2193: return 0x25BC;
    case 0xA9: *s = "(c)"; break;
    case 0xAE: *s = "(R)"; break;
    case 0x2122: *s = "(TM)"; break;
    case 0x20AC: *s = "EUR"; break;
    case 0xA3: *s = "GBP"; break;
    case 0xB0: *s = "o"; break;
    case 0xB1: *s = "+/-"; break;
    case 0xBD: *s = "1/2"; break;
    case 0xBC: *s = "1/4"; break;
    case 0xBE: *s = "3/4"; break;
    case 0xB2: *s = "2"; break;
    case 0xB3: *s = "3"; break;
    case 0x7F: *s = ""; break;
    default: *s = cp < 0xA0 ? "" : "?";
    }
    return 0;
}
uint32_t u8_put(char *o, uint32_t cp) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 63)); return 2; }
    if (cp > 0xFFFF) { o[0] = (char)(0xF0 | ((cp >> 18) & 7)); o[1] = (char)(0x80 | ((cp >> 12) & 63)); o[2] = (char)(0x80 | ((cp >> 6) & 63)); o[3] = (char)(0x80 | (cp & 63)); return 4; }
    o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 63)); o[2] = (char)(0x80 | (cp & 63));
    return 3;
}

/* ================= стан розбору ================= */
#define ATTR_MAX 1024
enum { CS_UTF8, CS_1251, CS_1252 };
struct ps {
    const uint8_t *s; uint32_t n, i;
    int cs;
    struct page *p;
    int bold, pre, dim, size, link, depth, in_title;
    int olnum[8];                        /* лічильник <ol>; -1 для <ul> */
    int brk, space, open;                /* відкладений перенос / пробіл; open: останній run можна продовжувати */
};

static uint32_t next_cp(struct ps *z) {                /* один символ вхідного кодування */
    const uint8_t *s = z->s + z->i;
    uint32_t left = z->n - z->i, c = s[0], k, cp;
    if (c < 0x80) { z->i++; return c; }
    if (z->cs == CS_1251) { z->i++; return c >= 0xC0 ? 0x410 + c - 0xC0 : cp1251_hi[c - 0x80]; }
    if (z->cs == CS_1252) { z->i++; return c < 0xA0 && c >= 0x82 && c <= 0x9B ? cp1251_hi[c - 0x80] : c; }     /* лапки й тире там самі */
    if (c >= 0xC2 && c < 0xE0) { k = 1; cp = c & 31; }
    else if (c >= 0xE0 && c < 0xF0) { k = 2; cp = c & 15; }
    else if (c >= 0xF0 && c < 0xF5) { k = 3; cp = c & 7; }
    else { z->i++; return '?'; }
    if (left <= k) { z->i = z->n; return '?'; }
    for (uint32_t j = 1; j <= k; j++) {
        if ((s[j] & 0xC0) != 0x80) { z->i += j; return '?'; }
        cp = (cp << 6) | (s[j] & 63);
    }
    z->i += k + 1;
    return cp;
}

static struct hrun *run_for(struct ps *z) {            /* поточний фрагмент з потрібним стилем (або новий) */
    struct page *p = z->p;
    uint8_t fl = (uint8_t)((z->bold ? HF_BOLD : 0) | (z->pre ? HF_PRE : 0) | (z->dim ? HF_DIM : 0));
    uint8_t ind = (uint8_t)(z->depth < 8 ? z->depth : 8), size = (uint8_t)z->size;
    if (z->open && !z->brk && p->nruns) {
        struct hrun *r = &p->runs[p->nruns - 1];
        if (r->flags == fl && r->link == z->link && r->size == size && r->indent == ind) return r;
    }
    if (!grow((void **)&p->runs, &p->cruns, p->nruns + 1, sizeof *p->runs)) { p->oom = 1; return 0; }
    struct hrun *r = &p->runs[p->nruns++];
    r->off = p->tlen; r->len = 0; r->link = z->link; r->flags = fl; r->size = size; r->indent = ind;
    r->brk = (uint8_t)(p->nruns == 1 ? 0 : z->brk);
    z->brk = 0; z->open = 1;
    return r;
}
static void raw(struct ps *z, const char *s, uint32_t n) {
    struct page *p = z->p;
    struct hrun *r = run_for(z);
    if (!r) return;
    if (!grow((void **)&p->text, &p->tcap, p->tlen + n, 1)) { p->oom = 1; return; }
    memcpy(p->text + p->tlen, s, n);
    p->tlen += n; r->len += n;
}
static void emit(struct ps *z, uint32_t cp) {
    const char *s; char b[4]; uint32_t n;
    if (z->in_title) {
        cp = to_font(cp < 32 ? ' ' : cp, &s);
        if (s) { ks_cat(z->p->title, s, sizeof z->p->title); return; }
        n = u8_put(b, cp); b[n] = 0;
        uint32_t l = (uint32_t)strlen(z->p->title);
        if (l + n < sizeof z->p->title && !(cp == ' ' && (!l || z->p->title[l - 1] == ' '))) ks_cat(z->p->title, b, sizeof z->p->title);
        return;
    }
    if (z->pre) {
        if (cp == '\r') return;
        if (cp == '\n') { raw(z, "\n", 1); return; }
        if (cp == '\t') { raw(z, "    ", 4); return; }
    } else if (cp == ' ' || cp == '\n' || cp == '\t' || cp == '\r' || cp == '\f') { z->space = 1; return; }
    if (cp < 32) return;
    cp = to_font(cp, &s);
    if (s) { n = (uint32_t)strlen(s); if (!n) return; } else { n = u8_put(b, cp); s = b; }
    if (z->space) {
        struct page *p = z->p;
        struct hrun *last = p->nruns ? &p->runs[p->nruns - 1] : 0;
        z->space = 0;
        if (last && !z->brk && z->open && last->link < 0 && z->link >= 0) {      /* пробіл перед посиланням не підкреслюємо */
            if (!grow((void **)&p->text, &p->tcap, p->tlen + 1, 1)) { p->oom = 1; return; }
            p->text[p->tlen++] = ' '; last->len++;
        } else if (last && !z->brk) raw(z, " ", 1);
    }
    raw(z, s, n);
}
static void emits(struct ps *z, const char *s) { while (*s) emit(z, (uint8_t)*s++); }
static void brk(struct ps *z, int k) { if (z->brk < k) z->brk = k; z->space = 0; }

/* ================= &сутності; ================= */
static const struct { const char *name; uint16_t cp; } ents[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", 0xA0 }, { "copy", 0xA9 }, { "reg", 0xAE },
    { "trade", 0x2122 }, { "mdash", 0x2014 }, { "ndash", 0x2013 }, { "minus", 0x2212 }, { "hellip", 0x2026 }, { "laquo", 0xAB }, { "raquo", 0xBB },
    { "lsaquo", 0x2039 }, { "rsaquo", 0x203A }, { "ldquo", 0x201C }, { "rdquo", 0x201D }, { "bdquo", 0x201E }, { "lsquo", 0x2018 }, { "rsquo", 0x2019 },
    { "bull", 0x2022 }, { "middot", 0xB7 }, { "times", 0xD7 }, { "euro", 0x20AC }, { "pound", 0xA3 }, { "deg", 0xB0 }, { "plusmn", 0xB1 },
    { "frac12", 0xBD }, { "larr", 0x2190 }, { "rarr", 0x2192 }, { "uarr", 0x2191 }, { "darr", 0x2193 }, { "ensp", 0x2002 }, { "emsp", 0x2003 },
    { "thinsp", 0x2009 }, { "shy", 0xAD }, { "zwnj", 0x200C }, { "zwj", 0x200D }, { "szlig", 0xDF }, { "aelig", 0xE6 }, { "oslash", 0xF8 },
};
uint32_t html_entity(const uint8_t *s, uint32_t n, uint32_t *used) {      /* s після '&'; 0 = не сутність */
    uint32_t k = 0, cp = 0;
    if (n > 1 && s[0] == '#') {
        int hex = (s[1] | 32) == 'x';
        for (k = hex ? 2 : 1; k < n && k < 12; k++) {
            uint32_t c = s[k] | 32, d = s[k] >= '0' && s[k] <= '9' ? s[k] - 48u : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : 99;
            if (d == 99) break;
            cp = cp > 0x110000 ? cp : cp * (hex ? 16 : 10) + d;
        }
        if (k == (hex ? 2u : 1u)) return 0;
        if (cp >= 0x80 && cp < 0xA0) cp = cp1251_hi[cp - 0x80];             /* поширена помилка: коди Windows */
        if (!cp || cp > 0x10FFFF) cp = 0xFFFD;
    } else {
        char name[10];
        while (k < n && k < 9 && ((s[k] | 32) >= 'a' && (s[k] | 32) <= 'z')) { name[k] = (char)s[k]; k++; }
        while (k < n && k < 9 && s[k] >= '0' && s[k] <= '9') { name[k] = (char)s[k]; k++; }
        name[k] = 0;
        for (uint32_t i = 0; i < sizeof ents / sizeof ents[0]; i++) if (ks_eq(name, ents[i].name)) cp = ents[i].cp;
        if (!cp && k > 3) {                            /* &eacute; -> e */
            static const char *const acc[] = { "acute", "grave", "circ", "uml", "tilde", "cedil", "ring", "caron", "slash" };
            for (uint32_t i = 0; i < 9; i++) if (ks_eq(name + 1, acc[i])) cp = (uint8_t)name[0];
        }
        if (!cp) return 0;
    }
    if (k < n && s[k] == ';') k++;
    *used = k;
    return cp;
}

/* ================= теги ================= */
/* Значення атрибута в out (з розкритими сутностями). 1 = атрибут є */
static int attr(const struct ps *z, uint32_t a, uint32_t end, const char *name, char *out, uint32_t max) {
    uint32_t nl = (uint32_t)strlen(name), w = 0;
    const uint8_t *s = z->s;
    out[0] = 0;
    while (a < end) {
        while (a < end && (s[a] <= ' ' || s[a] == '/')) a++;
        uint32_t b = a;
        while (a < end && s[a] > ' ' && s[a] != '=' && s[a] != '/') a++;
        int hit = a - b == nl && ks_ieqn((const char *)s + b, name, nl);
        if (a == b && a < end) a++;
        while (a < end && s[a] <= ' ') a++;
        if (a >= end || s[a] != '=') { if (hit) return 1; continue; }
        a++;
        while (a < end && s[a] <= ' ') a++;
        uint8_t q = a < end && (s[a] == '"' || s[a] == '\'') ? s[a++] : 0;
        while (a < end && (q ? s[a] != q : s[a] > ' ')) {
            uint32_t used, cp = 0;
            if (hit && s[a] == '&' && (cp = html_entity(s + a + 1, end - a - 1, &used))) {
                char u[4]; uint32_t k = u8_put(u, cp > 0xFFFF ? '?' : cp);
                if (w + k < max) { memcpy(out + w, u, k); w += k; }
                a += used + 1;
                continue;
            }
            if (hit && w + 1 < max) out[w++] = (char)s[a];
            a++;
        }
        if (q && a < end) a++;
        if (hit) { out[w] = 0; return 1; }
    }
    return 0;
}
static void emit_attr(struct ps *z, const char *s) {   /* текст атрибута - у кодуванні сторінки */
    struct ps t = *z;
    t.s = (const uint8_t *)s; t.n = (uint32_t)strlen(s); t.i = 0;
    while (t.i < t.n) emit(z, next_cp(&t));
}
static void add_link(struct ps *z, const char *href) {
    struct page *p = z->p;
    uint32_t n = (uint32_t)strlen(href) + 1;
    z->link = -1;
    if (!grow((void **)&p->links, &p->clinks, p->nlinks + 1, 4) || !grow((void **)&p->lpool, &p->lpcap, p->lplen + n, 1)) { p->oom = 1; return; }
    memcpy(p->lpool + p->lplen, href, n);
    p->links[p->nlinks] = p->lplen; p->lplen += n;
    z->link = (int)p->nlinks++;
}
static int in_list(const char *t, const char *list) {  /* t - одне зі слів " a b c " */
    uint32_t n = (uint32_t)strlen(t);
    for (; *list; list++) if (list[0] == ' ' && !memcmp(list + 1, t, n < strlen(list + 1) ? n : strlen(list + 1)) && strlen(list + 1) > n && list[n + 1] == ' ') return 1;
    return 0;
}
static void skip_raw(struct ps *z, const char *name) { /* пропустити все до </name */
    uint32_t n = (uint32_t)strlen(name);
    for (; z->i < z->n; z->i++)
        if (z->s[z->i] == '<' && z->i + 2 + n <= z->n && z->s[z->i + 1] == '/' && ks_ieqn((const char *)z->s + z->i + 2, name, n)) return;
}

static void tag(struct ps *z) {                        /* z->i вказує на символ після '<' */
    const uint8_t *s = z->s;
    if (z->i + 2 < z->n && s[z->i] == '!' && s[z->i + 1] == '-' && s[z->i + 2] == '-') {
        for (z->i += 3; z->i + 2 < z->n; z->i++) if (s[z->i] == '-' && s[z->i + 1] == '-' && s[z->i + 2] == '>') { z->i += 3; return; }
        z->i = z->n;
        return;
    }
    int close = s[z->i] == '/';
    if (close) z->i++;
    char t[12]; uint32_t k = 0;
    while (z->i < z->n && s[z->i] > ' ' && s[z->i] != '>' && s[z->i] != '/') { if (k < 11) t[k++] = ks_lower((char)s[z->i]); z->i++; }
    t[k] = 0;
    uint32_t a = z->i;
    for (uint8_t q = 0; z->i < z->n && (q || s[z->i] != '>'); z->i++) {     /* '>' у лапках не закриває тег */
        uint8_t c = s[z->i];
        if (q) { if (c == q) q = 0; } else if ((c == '"' || c == '\'') && s[z->i - 1] == '=') q = c;
    }
    uint32_t end = z->i;
    if (z->i < z->n) z->i++;
    char v[ATTR_MAX];

    if (ks_eq(t, "title")) { z->in_title = !close && !z->p->title[0]; return; }
    if (ks_eq(t, "head") || ks_eq(t, "body")) z->in_title = 0;                 /* незакритий <title> */
    if (z->in_title) return;
    if (!close && in_list(t, " script style svg template select iframe object ")) { skip_raw(z, t); return; }
    if (t[0] == 'h' && t[1] >= '1' && t[1] <= '6' && !t[2]) {
        brk(z, 2);
        z->size = !close && t[1] <= '2' ? 2 : 1;
        z->bold = !close;
    } else if (ks_eq(t, "a")) {
        z->link = -1;
        if (!close && attr(z, a, end, "href", v, sizeof v) && v[0]) add_link(z, v);
    } else if (in_list(t, " b strong th dt ")) {
        if (ks_eq(t, "dt") && !close) brk(z, 1);
        if (ks_eq(t, "th") && !close && !z->brk) raw(z, "  ", 2);
        z->bold = !close;
    } else if (ks_eq(t, "td")) { if (!close && !z->brk) { z->space = 0; raw(z, "  ", 2); } }
    else if (in_list(t, " p blockquote dl table fieldset ")) brk(z, 2);
    else if (ks_eq(t, "br")) { z->brk = z->brk < 2 ? z->brk + 1 : 2; z->space = 0; }
    else if (in_list(t, " div section article header footer nav main aside form tr dd figure figcaption address center option summary details body ")) brk(z, 1);
    else if (ks_eq(t, "pre") || ks_eq(t, "textarea") || ks_eq(t, "xmp")) {
        brk(z, 2); z->pre = !close;
        if (!close) { if (z->i < z->n && s[z->i] == '\r') z->i++; if (z->i < z->n && s[z->i] == '\n') z->i++; }
    } else if (ks_eq(t, "ul") || ks_eq(t, "ol")) {
        if (!close) { if (z->depth < 8) z->olnum[z->depth] = t[0] == 'o' ? 0 : -1; z->depth++; brk(z, z->depth == 1 ? 2 : 1); }
        else { if (z->depth) z->depth--; brk(z, z->depth ? 1 : 2); }
    } else if (ks_eq(t, "li")) {
        brk(z, 1);
        if (!close) {
            int d = z->depth > 0 && z->depth <= 8 ? z->depth - 1 : -1;
            if (d >= 0 && z->olnum[d] >= 0) { char num[16]; num[0] = 0; ks_catu(num, (uint32_t)++z->olnum[d], 16); ks_cat(num, ". ", 16); raw(z, num, (uint32_t)strlen(num)); }
            else raw(z, "\xE2\x80\xA2 ", 4);
        }
    } else if (ks_eq(t, "hr")) {
        brk(z, 1);
        struct hrun *r = run_for(z);
        if (r) r->flags |= HF_RULE;
        z->open = 0; brk(z, 1);
    } else if (ks_eq(t, "img")) {
        int has = attr(z, a, end, "alt", v, sizeof v) && v[0];
        if (has || z->link >= 0) { z->dim++; emits(z, "["); if (has) emit_attr(z, v); else emits(z, "img"); emits(z, "]"); z->dim--; }
    } else if (ks_eq(t, "input")) {
        attr(z, a, end, "type", v, sizeof v);
        if (ks_ieqn(v, "hidden", 6)) return;
        int button = ks_ieqn(v, "submit", 6) || ks_ieqn(v, "button", 6);
        attr(z, a, end, "value", v, sizeof v);
        z->dim++; emits(z, "["); if (v[0]) emit_attr(z, v); else emits(z, button ? "OK" : "________"); emits(z, "] "); z->dim--;
    }
}

/* ================= вхід ================= */
static int find_meta_charset(const uint8_t *s, uint32_t n, char *out, uint32_t max) {
    if (n > 2048) n = 2048;
    for (uint32_t i = 0; i + 9 < n; i++) {
        if (!ks_ieqn((const char *)s + i, "charset=", 8)) continue;
        uint32_t w = 0;
        i += 8;
        if (s[i] == '"' || s[i] == '\'') i++;
        while (i < n && w + 1 < max && ((ks_lower((char)s[i]) >= 'a' && ks_lower((char)s[i]) <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-')) out[w++] = ks_lower((char)s[i++]);
        out[w] = 0;
        return w > 0;
    }
    return 0;
}
static int pick_charset(const uint8_t *s, uint32_t n, const char *hint) {
    char m[24];
    if (!hint || !hint[0]) hint = find_meta_charset(s, n, m, sizeof m) ? m : "";
    if (ks_eq(hint, "windows-1251") || ks_eq(hint, "cp1251")) return CS_1251;
    if (ks_eq(hint, "iso-8859-1") || ks_eq(hint, "windows-1252") || ks_eq(hint, "latin1")) return CS_1252;
    if (hint[0]) return CS_UTF8;
    for (uint32_t i = 0; i < n;) {                     /* не вказано: UTF-8, якщо текст коректний */
        uint32_t k = s[i] < 0x80 ? 0 : s[i] >= 0xC2 && s[i] < 0xE0 ? 1 : (s[i] & 0xF0) == 0xE0 ? 2 : (s[i] & 0xF8) == 0xF0 ? 3 : 9;
        if (k == 9) return CS_1252;
        for (uint32_t j = 1; j <= k && i + j < n; j++) if ((s[i + j] & 0xC0) != 0x80) return CS_1252;
        i += k + 1;
    }
    return CS_UTF8;
}

/* Сторінка у будь-якому кодуванні -> UTF-8 (kmalloc, з нулем у кінці); 0 = немає пам'яті */
char *html_to_utf8(const uint8_t *src, uint32_t n, const char *charset, uint32_t *len) {
    struct ps z;
    uint32_t w = 0, i = n >= 3 && src[0] == 0xEF && src[1] == 0xBB && src[2] == 0xBF ? 3 : 0;
    memset(&z, 0, sizeof z);
    z.s = src; z.n = n; z.i = i; z.cs = pick_charset(src, n, charset);
    char *o = kmalloc((z.cs == CS_UTF8 ? n : n * 3) + 4);      /* у UTF-8 помилковий байт стає '?', тож довшим не стане */
    if (!o) return 0;
    while (z.i < n) w += u8_put(o + w, next_cp(&z));
    o[w] = 0; *len = w;
    return o;
}

struct page *html_parse(const uint8_t *src, uint32_t n, const char *charset, int plain) {
    struct page *p = kmalloc(sizeof *p);
    if (!p) return 0;
    memset(p, 0, sizeof *p);
    struct ps z;
    memset(&z, 0, sizeof z);
    z.s = src; z.n = n; z.p = p; z.size = 1; z.link = -1; z.pre = plain;
    z.cs = pick_charset(src, n, charset);
    while (z.i < z.n && !p->oom) {
        uint8_t c = src[z.i];
        if (!plain && c == '<' && z.i + 1 < z.n) {
            uint8_t d = src[z.i + 1];
            if (d == '/' || d == '!' || d == '?' || ((d | 32) >= 'a' && (d | 32) <= 'z')) { z.i++; tag(&z); continue; }
        }
        if (!plain && c == '&') {
            uint32_t used, cp = html_entity(src + z.i + 1, z.n - z.i - 1, &used);
            if (cp) {
                z.i += used + 1;
                if (cp == 0xA0 && !z.in_title) { if (!z.brk && z.p->nruns) raw(&z, " ", 1); z.space = 0; } else emit(&z, cp);
                continue;
            }
        }
        emit(&z, next_cp(&z));
    }
    return p;
}
void page_free(struct page *p) {
    if (!p) return;
    kfree(p->text); kfree(p->runs); kfree(p->links); kfree(p->lpool); kfree(p);
}

/* ================= розкладка по рядках ================= */
static uint32_t cells(const char *s, uint32_t n) {     /* кількість символів UTF-8 */
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) if ((s[i] & 0xC0) != 0x80) k++;
    return k;
}
static void put_frag(struct layout *l, int x, int y, int w, uint32_t off, uint32_t len, uint32_t run) {
    if (l->n) {                                        /* продовжити попередній фрагмент */
        struct frag *q = &l->f[l->n - 1];
        if (q->run == run && q->y == y && q->x + q->w == x && q->off + q->len == off) { q->len += len; q->w += w; return; }
    }
    if (!grow((void **)&l->f, &l->cap, l->n + 1, sizeof *l->f)) return;
    struct frag *f = &l->f[l->n++];
    f->x = x; f->y = y; f->w = w; f->off = off; f->len = len; f->run = run;
}
void page_layout(const struct page *p, int width, struct layout *l) {
    int x = 0, y = 0, lh = LINE_H;
    l->n = 0;
    for (uint32_t ri = 0; ri < p->nruns; ri++) {
        const struct hrun *r = &p->runs[ri];
        int cw = 8 * r->size, left = r->indent * 24;
        if (left > width / 2) left = width / 2;
        if (r->brk) { y += lh; if (r->brk == 2) y += 8; lh = LINE_H; }
        if (r->brk || !ri) x = left;
        if (LINE_H * r->size > lh) lh = LINE_H * r->size;
        if (r->flags & HF_RULE) { put_frag(l, 0, y, width, r->off, 0, ri); continue; }
        const char *t = p->text + r->off;
        for (uint32_t i = 0; i < r->len;) {
            if (t[i] == '\n') { y += lh; lh = LINE_H * r->size; x = left; i++; continue; }
            uint32_t sp = i, e;
            while (sp < r->len && t[sp] == ' ') sp++;
            e = sp;
            while (e < r->len && t[e] != ' ' && t[e] != '\n') e++;
            int w = (int)cells(t + i, e - i) * cw;
            if (x + w > width && x > left) {           /* слово не вміщається: новий рядок, пробіли перед ним зникають */
                y += lh; lh = LINE_H * r->size; x = left; i = sp;
                w = (int)cells(t + i, e - i) * cw;
            }
            while (x + w > width && e > i) {           /* довше за рядок: ріжемо по символах */
                uint32_t fit = (uint32_t)((width - x) / cw), k = i, c = 0;
                if (!fit) fit = 1;
                while (k < e && c < fit) { k++; while (k < e && (t[k] & 0xC0) == 0x80) k++; c++; }
                put_frag(l, x, y, (int)c * cw, r->off + i, k - i, ri);
                i = k; x = left;
                w = (int)cells(t + i, e - i) * cw;
                if (i < e) { y += lh; lh = LINE_H * r->size; } else x = left + width;
            }
            if (e > i) { put_frag(l, x, y, w, r->off + i, e - i, ri); x += w; }
            i = e;
        }
    }
    l->height = y + lh;
}
void layout_free(struct layout *l) { kfree(l->f); l->f = 0; l->n = l->cap = 0; }
