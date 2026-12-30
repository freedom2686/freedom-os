/* CSS: таблиці стилів -> правила у кошиках за правим селектором -> каскад -> struct style.
 * Дробові числа - цілими з фіксованою комою (x1000): ядро збирається без SSE. */
#include "css.h"
#include "html.h"
#include "text.h"
#include "klib.h"
#include "mem.h"

const size_t style_size = sizeof(struct style);

/* ================= властивості ================= */
#define PROPS(X) \
    X(ANIM, "animation") X(ANIM_NAME, "animation-name") X(ANIM_FILL, "animation-fill-mode") X(ASPECT, "aspect-ratio") X(ALIGN_CONTENT, "align-content") X(ALIGN_ITEMS, "align-items") X(ALIGN_SELF, "align-self") X(BG, "background") X(BG_COLOR, "background-color") \
    X(BG_IMAGE, "background-image") X(BG_POS, "background-position") X(BG_REPEAT, "background-repeat") X(BG_SIZE, "background-size") \
    X(RADIUS, "border-radius") X(RADIUS_TL, "border-top-left-radius") X(RADIUS_TR, "border-top-right-radius") X(RADIUS_BR, "border-bottom-right-radius") X(RADIUS_BL, "border-bottom-left-radius") X(SHADOW, "box-shadow") X(WSHADOW, "-webkit-box-shadow") X(BORDER, "border") X(BORDER_T, "border-top") X(BORDER_R, "border-right") X(BORDER_B, "border-bottom") X(BORDER_L, "border-left") \
    X(BORDER_COLOR, "border-color") X(BORDER_STYLE, "border-style") X(BORDER_WIDTH, "border-width") X(BORDER_COLLAPSE, "border-collapse") \
    X(BORDER_TC, "border-top-color") X(BORDER_RC, "border-right-color") X(BORDER_BC, "border-bottom-color") X(BORDER_LC, "border-left-color") \
    X(BORDER_TS, "border-top-style") X(BORDER_RS, "border-right-style") X(BORDER_BS, "border-bottom-style") X(BORDER_LS, "border-left-style") \
    X(BORDER_TW, "border-top-width") X(BORDER_RW, "border-right-width") X(BORDER_BW, "border-bottom-width") X(BORDER_LW, "border-left-width") \
    X(BORDER_SPACING, "border-spacing") X(BOTTOM, "bottom") X(BOX_SIZING, "box-sizing") X(CLEAR, "clear") X(COLOR, "color") X(COLUMN_GAP, "column-gap") X(CONTENT, "content") \
    X(DISPLAY, "display") X(FLEX, "flex") X(FLEX_BASIS, "flex-basis") X(FLEX_DIR, "flex-direction") X(FLEX_FLOW, "flex-flow") X(FLEX_GROW, "flex-grow") \
    X(FLEX_SHRINK, "flex-shrink") X(FLEX_WRAP, "flex-wrap") X(FILL, "fill") X(FILL_RULE, "fill-rule") X(FILL_OP, "fill-opacity") X(STROKE, "stroke") X(STROKE_W, "stroke-width") X(STROKE_OP, "stroke-opacity") X(STROKE_CAP, "stroke-linecap") X(STROKE_JOIN, "stroke-linejoin") X(STOP_COLOR, "stop-color") X(STOP_OP, "stop-opacity") \
    X(FLOAT, "float") X(FONT_FAMILY, "font-family") X(LETTER_SPACING, "letter-spacing") X(LINE_CLAMP, "-webkit-line-clamp") X(LINE_CLAMP2, "line-clamp") X(OBJECT_FIT, "object-fit") X(OBJECT_POS, "object-position") X(TEXT_OVERFLOW, "text-overflow") X(FONT, "font") X(FONT_SIZE, "font-size") X(FONT_STYLE, "font-style") \
    X(FONT_WEIGHT, "font-weight") X(GAP, "gap") X(GRID_COL, "grid-column") X(GRID_GAP, "grid-gap") X(GRID_COLS, "grid-template-columns") X(GRID_ROWS, "grid-template-rows") X(GRID_AUTO_ROWS, "grid-auto-rows") X(GRID_TEMPLATE, "grid-template") X(GRID_AREAS, "grid-template-areas") X(GRID_AREA, "grid-area") X(GRID_ROW, "grid-row") X(GRID_COL_START, "grid-column-start") X(GRID_ROW_START, "grid-row-start") X(HEIGHT, "height") \
    X(INSET, "inset") X(JUSTIFY, "justify-content") X(JUSTIFY_ITEMS, "justify-items") X(LEFT, "left") X(LINE_HEIGHT, "line-height") X(LIST, "list-style") \
    X(LIST_TYPE, "list-style-type") X(MARGIN, "margin") X(MARGIN_T, "margin-top") X(MARGIN_R, "margin-right") X(MARGIN_B, "margin-bottom") X(MARGIN_L, "margin-left") \
    X(MARGIN_IS, "margin-inline-start") X(MARGIN_IE, "margin-inline-end") X(MARGIN_BS, "margin-block-start") X(MARGIN_BE, "margin-block-end") \
    X(PADDING_IS, "padding-inline-start") X(PADDING_IE, "padding-inline-end") X(PADDING_BS, "padding-block-start") X(PADDING_BE, "padding-block-end") \
    X(INSET_IS, "inset-inline-start") X(INSET_IE, "inset-inline-end") X(INSET_BS, "inset-block-start") X(INSET_BE, "inset-block-end") X(INSET_INLINE, "inset-inline") X(INSET_BLOCK, "inset-block") \
    X(INLINE_SIZE, "inline-size") X(BLOCK_SIZE, "block-size") X(MAX_IS, "max-inline-size") X(MIN_IS, "min-inline-size") X(MAX_BS, "max-block-size") X(MIN_BS, "min-block-size") \
    X(BORDER_IS, "border-inline-start") X(BORDER_IE, "border-inline-end") X(BORDER_BLS, "border-block-start") X(BORDER_BLE, "border-block-end") X(MARGIN_INLINE, "margin-inline") X(MARGIN_BLOCK, "margin-block") X(PADDING_INLINE, "padding-inline") X(PADDING_BLOCK, "padding-block") \
    X(MASK, "mask") X(MASK_IMAGE, "mask-image") X(MASK_SIZE, "mask-size") X(WMASK_SIZE, "-webkit-mask-size") X(WMASK, "-webkit-mask") X(WMASK_IMAGE, "-webkit-mask-image") X(MAX_H, "max-height") X(MAX_W, "max-width") X(MIN_H, "min-height") X(MIN_W, "min-width") X(OPACITY, "opacity") X(ORDER, "order") X(OVERFLOW, "overflow") \
    X(OVERFLOW_X, "overflow-x") X(OVERFLOW_Y, "overflow-y") X(OVERFLOW_WRAP, "overflow-wrap") X(PADDING, "padding") X(PADDING_T, "padding-top") X(PADDING_R, "padding-right") \
    X(PADDING_B, "padding-bottom") X(PADDING_L, "padding-left") X(PLACE_ITEMS, "place-items") X(POSITION, "position") X(RIGHT, "right") X(ROW_GAP, "row-gap") \
    X(TEXT_ALIGN, "text-align") X(TEXT_DECO, "text-decoration") X(TEXT_DECO_LINE, "text-decoration-line") X(TEXT_TRANSFORM, "text-transform") X(TOP, "top") \
    X(TRANSFORM, "transform") X(VALIGN, "vertical-align") X(VISIBILITY, "visibility") X(POINTER, "pointer-events") X(WHITE_SPACE, "white-space") X(WIDTH, "width") X(WORD_BREAK, "word-break") \
    X(WORD_WRAP, "word-wrap") X(Z_INDEX, "z-index")
#define X(id, s) P_##id,
enum { P_CUSTOM, PROPS(X) P_COUNT };
#undef X
#define X(id, s) s,
static const char *const prop_names[P_COUNT] = { "", PROPS(X) };
#undef X
static int prop_id(const char *s) {
    for (int i = 1; i < P_COUNT; i++) if (prop_names[i][0] == s[0] && ks_eq(prop_names[i], s)) return i;
    return -1;
}

/* ================= структури ================= */
enum { S_TAG, S_ID, S_CLASS, S_ATTR, S_PSEUDO, S_NOT, S_IS, S_NEVER, S_ANY };
enum { PC_FIRST, PC_LAST, PC_ONLY, PC_NTH, PC_NTH_LAST, PC_FIRST_T, PC_LAST_T, PC_ONLY_T, PC_NTH_T, PC_ROOT, PC_EMPTY, PC_LINK, PC_CHECKED, PC_DISABLED, PC_ENABLED };
struct simple { struct simple *next; uint8_t kind, op, ci; int tag, a, b; const char *name, *val; struct sel *sub; };
struct comp { struct simple *s; struct comp *left; char rel; };       /* rel - зв'язок із left: ' ', '>', '+', '~' */
struct sel { struct sel *next; struct comp *c; uint32_t spec; int pe; };       /* pe: 1 ::before, 2 ::after */
struct decl { struct decl *next; int prop, imp; const char *name, *val; };
struct rule { struct rule *next; struct comp *c; uint32_t spec, order; int pe; struct decl *d; };
#define BUCKETS 256
#define HITS    400
struct css {
    struct pool *pool, *tmp;                                  /* tmp живе до наступного перерахунку стилів */
    int vw, vh;
    uint32_t order;
    struct rule *b[2][BUCKETS], *any[2];                      /* [1] - правила для ::before і ::after */
    struct keyfr { struct keyfr *next; const char *name; struct decl *d; } *kf;      /* останній кадр @keyframes */
    struct cssurl *urls;
    struct rule *hit[HITS];
};
static uint32_t budget;                                   /* захист від селекторів, які перебирали б вічно */

static int ws(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f'; }
static const char *skip_ws(const char *s) { while (ws(*s)) s++; return s; }
static int ident_ch(char c) { char l = ks_lower(c); return (l >= 'a' && l <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || (uint8_t)c >= 128; }
static int ieq(const char *a, const char *b) { while (*a && ks_lower(*a) == ks_lower(*b)) { a++; b++; } return !*a && !*b; }
static uint32_t hash(const char *s, uint32_t h) { while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return (h ^ (h >> 15)) % BUCKETS; }

/* ================= селектори ================= */
static char *ident(struct pool *p, const char **ps) {      /* з екрануванням "\:" та "\31 " */
    const char *s = *ps;
    char b[256]; uint32_t n = 0;
    while (ident_ch(*s) || (*s == '\\' && s[1])) {
        char u[4]; uint32_t k = 1;
        if (*s == '\\') {
            uint32_t cp = 0; int d = 0;
            for (s++; d < 6; d++, s++) { char l = ks_lower(*s); if (*s >= '0' && *s <= '9') cp = cp * 16 + (uint32_t)(*s - '0'); else if (l >= 'a' && l <= 'f') cp = cp * 16 + (uint32_t)(l - 'a') + 10; else break; }
            if (d) { k = u8_put(u, cp); if (*s == ' ') s++; } else u[0] = *s++;
        } else u[0] = *s++;
        if (n + k < sizeof b) { memcpy(b + n, u, k); n += k; }
    }
    *ps = s;
    return n ? pool_strn(p, b, n) : 0;
}
static void nth(const char *s, int *a, int *b) {           /* odd, even, 3, 2n+1, -n+3 */
    int sg = 1, v = 0, d = 0;
    *a = 0; *b = 0;
    s = skip_ws(s);
    if (ks_ieqn(s, "odd", 3)) { *a = 2; *b = 1; return; }
    if (ks_ieqn(s, "even", 4)) { *a = 2; return; }
    if (*s == '+' || *s == '-') sg = *s++ == '-' ? -1 : 1;
    for (; *s >= '0' && *s <= '9' && v < 100000; s++, d = 1) v = v * 10 + *s - '0';
    if (ks_lower(*s) != 'n') { *b = sg * v; return; }
    *a = sg * (d ? v : 1);
    s = skip_ws(s + 1);
    if (*s != '+' && *s != '-') return;
    sg = *s == '-' ? -1 : 1; s = skip_ws(s + 1);
    for (v = 0; *s >= '0' && *s <= '9' && v < 100000; s++) v = v * 10 + *s - '0';
    *b = sg * v;
}
static struct sel *sel_list(struct pool *p, const char **ps, int depth);

static struct simple *pseudo(struct pool *p, const char **ps, uint32_t *spec, int *pe, int depth) {
    static const struct { const char *n; int id; } map[] = {
        { "first-child", PC_FIRST }, { "last-child", PC_LAST }, { "only-child", PC_ONLY }, { "nth-child", PC_NTH }, { "nth-last-child", PC_NTH_LAST },
        { "first-of-type", PC_FIRST_T }, { "last-of-type", PC_LAST_T }, { "only-of-type", PC_ONLY_T }, { "nth-of-type", PC_NTH_T }, { "root", PC_ROOT }, { "host", -1 },
        { "empty", PC_EMPTY }, { "link", PC_LINK }, { "any-link", PC_LINK }, { "checked", PC_CHECKED }, { "disabled", PC_DISABLED }, { "enabled", PC_ENABLED } };
    const char *s = *ps + 1;
    struct simple *q = pool_alloc(p, sizeof *q);
    q->kind = S_NEVER;                                     /* :hover та інше, чого немає, ніколи не збігається */
    int k = *s == ':';
    if (!depth && ((ks_ieqn(s + k, "before", 6) && !ident_ch(s[k + 6])) || (ks_ieqn(s + k, "after", 5) && !ident_ch(s[k + 5])))) { *pe = ks_lower(s[k]) == 'b' ? 1 : 2; q->kind = S_ANY; }
    if (k) s++;
    else {
        const char *t = s;
        char *n = ident(p, &t);
        for (uint32_t i = 0; n && i < sizeof map / sizeof map[0]; i++) if (ieq(n, map[i].n) && map[i].id >= 0) { q->kind = S_PSEUDO; q->op = (uint8_t)map[i].id; *spec += 256; }
        if (n && *t == '(' && depth < 4) {
            if (q->kind == S_PSEUDO) nth(t + 1, &q->a, &q->b);
            else if (ieq(n, "not") || ieq(n, "is") || ieq(n, "where") || ieq(n, "matches")) {
                const char *u = t + 1;
                q->sub = sel_list(p, &u, depth + 1);
                if (q->sub && *u == ')') { q->kind = ieq(n, "not") ? S_NOT : S_IS; if (!ieq(n, "where")) *spec += q->sub->spec; }
            }
        }
    }
    ident(p, &s);
    if (*s == '(') { int d = 0; do { if (*s == '(') d++; if (*s == ')') d--; s++; } while (*s && d); }
    *ps = s;
    return q;
}
static struct simple *attr_sel(struct pool *p, const char **ps) {
    const char *s = skip_ws(*ps + 1);
    struct simple *q = pool_alloc(p, sizeof *q);
    char *n = ident(p, &s);
    if (!n) return 0;
    for (char *c = n; *c; c++) *c = ks_lower(*c);
    q->kind = S_ATTR; q->name = n;
    s = skip_ws(s);
    if (*s != ']') {
        q->op = '=';
        if (*s != '=') q->op = (uint8_t)*s++;
        if (*s++ != '=') return 0;
        s = skip_ws(s);
        if (*s == '"' || *s == '\'') { char c = *s++; const char *a = s; while (*s && *s != c) s++; q->val = pool_strn(p, a, (size_t)(s - a)); if (*s) s++; }
        else if (!(q->val = ident(p, &s))) return 0;
        s = skip_ws(s);
        if (ks_lower(*s) == 'i') { q->ci = 1; s++; }
        if (ks_lower(*s) == 's') s++;
        s = skip_ws(s);
    }
    if (*s != ']') return 0;
    *ps = s + 1;
    return q;
}
static struct sel *one_sel(struct pool *p, const char **ps, int depth) {      /* до ',' ')' або кінця */
    const char *s = skip_ws(*ps);
    struct sel *r = pool_alloc(p, sizeof *r);
    struct comp *left = 0;
    char rel = 0;
    if (depth && (*s == '>' || *s == '+' || *s == '~')) return 0;
    for (;;) {
        struct comp *c = pool_alloc(p, sizeof *c);
        struct simple **tail = &c->s;
        c->left = left; c->rel = rel;
        int any = 0;
        for (;;) {
            struct simple *q = 0;
            if (*s == '*') { s++; if (*s == '|') s++; any = 1; continue; }
            if (*s == '#' || *s == '.') {
                int id = *s++ == '#';
                q = pool_alloc(p, sizeof *q);
                q->kind = id ? S_ID : S_CLASS;
                if (!(q->name = ident(p, &s))) return 0;
                r->spec += id ? 65536 : 256;
            } else if (*s == ':') q = pseudo(p, &s, &r->spec, &r->pe, depth);
            else if (*s == '[') { if (!(q = attr_sel(p, &s))) return 0; r->spec += 256; }
            else if (ident_ch(*s) || *s == '\\') {
                q = pool_alloc(p, sizeof *q);
                char *n = ident(p, &s);
                if (!n) return 0;
                for (char *k = n; *k; k++) *k = ks_lower(*k);
                q->kind = S_TAG; q->name = n; q->tag = dom_tag(n);
                r->spec++;
            } else break;
            *tail = q; tail = &q->next; any = 1;
        }
        if (!any) return 0;
        left = c;
        const char *t = skip_ws(s);
        if (!*t || *t == ',' || *t == ')') { *ps = t; r->c = c; return r; }
        rel = ' ';
        if (*t == '>' || *t == '+' || *t == '~') { rel = *t++; t = skip_ws(t); }
        else if (t == s) return 0;
        s = t;
    }
}
static struct sel *sel_list(struct pool *p, const char **ps, int depth) {
    struct sel *first = 0, **tail = &first;
    for (;;) {
        struct sel *r = one_sel(p, ps, depth);
        if (!r) return 0;
        *tail = r; tail = &r->next;
        if (**ps != ',') return first;
        ++*ps;
    }
}
struct sel *css_sel(struct pool *p, const char *s) {
    struct sel *r = sel_list(p, &s, 0);
    return r && !*s ? r : 0;
}

static const struct node *prev_el(const struct node *n) { do n = n->prev; while (n && n->type != N_ELEM); return n; }
static const struct node *next_el(const struct node *n) { do n = n->next; while (n && n->type != N_ELEM); return n; }
static int same_tag(const struct node *a, const struct node *b) { return a->tag == b->tag && (a->tag || ks_eq(a->name, b->name)); }
static int index_of(const struct node *n, int last, int type) {      /* номер серед братів, з 1 */
    int k = 1;
    for (const struct node *q = last ? next_el(n) : prev_el(n); q; q = last ? next_el(q) : prev_el(q)) { if (!type || same_tag(q, n)) k++; if (budget) budget--; }
    return k;
}
static int nth_ok(int k, int a, int b) { k -= b; return a ? k % a == 0 && k / a >= 0 : k == 0; }
static int has_word(const char *list, const char *w) {     /* слово у списку через пробіли */
    uint32_t n = (uint32_t)strlen(w);
    if (!n) return 0;
    for (const char *s = list; *s;) {
        while (ws(*s)) s++;
        const char *a = s;
        while (*s && !ws(*s)) s++;
        if ((uint32_t)(s - a) == n && !memcmp(a, w, n)) return 1;
    }
    return 0;
}
static int attr_ok(const struct simple *q, const struct node *n) {
    const char *v = dom_attr(n, q->name);
    if (!v) return 0;
    if (!q->op) return 1;
    uint32_t vl = (uint32_t)strlen(v), l = (uint32_t)strlen(q->val);
    switch (q->op) {
    case '=': return q->ci ? ieq(v, q->val) : ks_eq(v, q->val);
    case '~': return has_word(v, q->val);
    case '|': return vl >= l && !memcmp(v, q->val, l) && (!v[l] || v[l] == '-');
    case '^': return l && vl >= l && !memcmp(v, q->val, l);
    case '$': return l && vl >= l && !memcmp(v + vl - l, q->val, l);
    case '*': for (uint32_t i = 0; l && i + l <= vl; i++) if (!memcmp(v + i, q->val, l)) return 1; return 0;
    default: return 0;
    }
}
static int pseudo_ok(const struct simple *q, const struct node *n) {
    switch (q->op) {
    case PC_FIRST: return !prev_el(n);
    case PC_LAST: return !next_el(n);
    case PC_ONLY: return !prev_el(n) && !next_el(n);
    case PC_NTH: return nth_ok(index_of(n, 0, 0), q->a, q->b);
    case PC_NTH_LAST: return nth_ok(index_of(n, 1, 0), q->a, q->b);
    case PC_FIRST_T: return index_of(n, 0, 1) == 1;
    case PC_LAST_T: return index_of(n, 1, 1) == 1;
    case PC_ONLY_T: return index_of(n, 0, 1) == 1 && index_of(n, 1, 1) == 1;
    case PC_NTH_T: return nth_ok(index_of(n, 0, 1), q->a, q->b);
    case PC_ROOT: return n->tag == T_html;
    case PC_EMPTY: return !n->first;
    case PC_LINK: return n->tag == T_a && dom_attr(n, "href");
    case PC_CHECKED: return n->tag == T_option ? dom_attr(n, "selected") != 0 : n->touched ? n->checked : dom_attr(n, "checked") != 0;
    case PC_DISABLED: return dom_attr(n, "disabled") != 0;
    case PC_ENABLED: return (n->tag == T_input || n->tag == T_button || n->tag == T_select || n->tag == T_textarea) && !dom_attr(n, "disabled");
    default: return 0;
    }
}
static int match(const struct comp *c, const struct node *n) {
    if (!budget) return 0;
    budget--;
    for (const struct simple *q = c->s; q; q = q->next) {
        int ok = 0;
        switch (q->kind) {
        case S_TAG: ok = q->tag ? n->tag == q->tag : !n->tag && ks_eq(n->name, q->name); break;
        case S_ID: ok = n->id && ks_eq(n->id, q->name); break;
        case S_CLASS: ok = n->cls && has_word(n->cls, q->name); break;
        case S_ATTR: ok = attr_ok(q, n); break;
        case S_PSEUDO: ok = pseudo_ok(q, n); break;
        case S_NOT: case S_IS: for (const struct sel *l = q->sub; l && !ok; l = l->next) ok = match(l->c, n); if (q->kind == S_NOT) ok = !ok; break;
        case S_ANY: ok = 1; break;
        default: break;
        }
        if (!ok) return 0;
    }
    if (!c->left) return 1;
    if (c->rel == '+' || c->rel == '~') {
        for (const struct node *q = prev_el(n); q; q = prev_el(q)) { if (match(c->left, q)) return 1; if (c->rel == '+') return 0; }
        return 0;
    }
    for (const struct node *q = n->parent; q && q->type == N_ELEM; q = q->parent) { if (match(c->left, q)) return 1; if (c->rel == '>') return 0; }
    return 0;
}
int css_match(const struct sel *l, const struct node *n) {
    budget = 1000000;
    if (n->type != N_ELEM) return 0;
    for (; l; l = l->next) if (!l->pe && match(l->c, n)) return 1;
    return 0;
}

/* ================= числа, довжини ================= */
static const char *num(const char *s, int64_t *v) {         /* десяткове число x1000; 0 = не число */
    int neg = 0, d = 0;
    int64_t r = 0;
    if (*s == '+' || *s == '-') neg = *s++ == '-';
    for (; *s >= '0' && *s <= '9'; s++, d = 1) if (r < 1000000000) r = r * 10 + *s - '0';
    r *= 1000;
    if (*s == '.' && s[1] >= '0' && s[1] <= '9') for (int64_t k = 100, i = 0; s++, *s >= '0' && *s <= '9'; i++) { d = 1; if (i < 3) { r += (*s - '0') * k; k /= 10; } }
    if (!d) return 0;
    if (ks_lower(*s) == 'e' && (s[1] == '-' || (s[1] >= '0' && s[1] <= '9'))) { const char *q = s + 2; while (*q >= '0' && *q <= '9') q++; if (s[1] == '-') r = 0; s = q; }
    *v = neg ? -r : r;
    return s;
}
struct env { const struct css *c; int fs, rfs; };           /* від чого рахуються em, rem, vw */
struct val { int64_t px, pct; int unit; };                  /* x1000; unit 0 - просто число */

static int64_t mul(int64_t v, int64_t k, int64_t d) { return v * k / d; }
static const char *with_unit(const struct env *e, const char *s, struct val *o) {
    int64_t v;
    if (!(s = num(s, &v))) return 0;
    char u[8]; int n = 0;
    o->px = o->pct = 0; o->unit = 1;
    if (*s == '%') { o->pct = v; return s + 1; }
    while (ks_lower(*s) >= 'a' && ks_lower(*s) <= 'z') { if (n < 7) u[n++] = ks_lower(*s); s++; }
    u[n] = 0;
    static const struct { const char *n; int mul, div; } ab[] = { { "px", 1, 1 }, { "pt", 4, 3 }, { "pc", 16, 1 }, { "in", 96, 1 }, { "cm", 3780, 100 }, { "mm", 378, 100 }, { "q", 94, 100 }, { "fr", 0, 1 } };
    if (!n) { o->unit = 0; o->px = v; return s; }
    for (uint32_t i = 0; i < sizeof ab / sizeof ab[0]; i++) if (ks_eq(u, ab[i].n)) { o->px = mul(v, ab[i].mul, ab[i].div); return s; }
    int w = e->c->vw, h = e->c->vh;
    if (ks_eq(u, "em")) o->px = v * e->fs;
    else if (ks_eq(u, "rem")) o->px = v * e->rfs;
    else if (ks_eq(u, "ch") || ks_eq(u, "ex")) o->px = v * e->fs / 2;
    else if (n >= 2 && ks_eq(u + n - 2, "vw")) o->px = mul(v, w, 100);
    else if (n >= 2 && ks_eq(u + n - 2, "vh")) o->px = mul(v, h, 100);
    else if (ks_eq(u, "vmin")) o->px = mul(v, w < h ? w : h, 100);
    else if (ks_eq(u, "vmax")) o->px = mul(v, w > h ? w : h, 100);
    else return 0;
    return s;
}
static const char *sum(const struct env *e, const char *s, struct val *o, int depth);
static int64_t approx(const struct env *e, const struct val *v) { return v->px + v->pct * e->c->vw / 100; }

static const char *factor(const struct env *e, const char *s, struct val *o, int depth) {
    s = skip_ws(s);
    if (depth > 8) return 0;
    if (*s == '(') { s = sum(e, s + 1, o, depth + 1); if (!s) return 0; s = skip_ws(s); return *s == ')' ? s + 1 : 0; }
    if (ks_ieqn(s, "calc(", 5)) return factor(e, s + 4, o, depth + 1);
    int f = ks_ieqn(s, "min(", 4) ? 1 : ks_ieqn(s, "max(", 4) ? 2 : ks_ieqn(s, "clamp(", 6) ? 3 : 0;
    if (!f) return with_unit(e, s, o);
    struct val a[3]; int n = 0;
    s += f == 3 ? 6 : 4;
    for (;;) {
        struct val v;
        if (!(s = sum(e, s, &v, depth + 1))) return 0;
        if (f == 3) { if (n < 3) a[n++] = v; }
        else if (!n++ || (f == 1) == (approx(e, &v) < approx(e, &a[0]))) a[0] = v;
        s = skip_ws(s);
        if (*s == ',') { s++; continue; }
        if (*s != ')') return 0;
        break;
    }
    if (f == 3) {
        if (n < 3) return 0;
        *o = approx(e, &a[1]) > approx(e, &a[2]) ? a[2] : a[1];
        if (approx(e, o) < approx(e, &a[0])) *o = a[0];
    } else *o = a[0];
    return s + 1;
}
static const char *prod(const struct env *e, const char *s, struct val *o, int depth) {
    if (!(s = factor(e, s, o, depth))) return 0;
    for (;;) {
        const char *t = skip_ws(s);
        if (*t != '*' && *t != '/') return s;
        struct val b;
        char op = *t;
        if (!(s = factor(e, t + 1, &b, depth))) return 0;
        if (op == '*') {
            struct val *x = o->unit ? o : &b, *k = o->unit ? &b : o;
            int64_t m = k->px;
            if (k->unit || m > 100000000 || m < -100000000) return 0;
            struct val r = { x->px / 1000 * m + x->px % 1000 * m / 1000, x->pct / 1000 * m + x->pct % 1000 * m / 1000, x->unit };
            *o = r;
        } else { if (b.unit || !b.px) return 0; o->px = o->px * 1000 / b.px; o->pct = o->pct * 1000 / b.px; }
    }
}
static const char *sum(const struct env *e, const char *s, struct val *o, int depth) {
    if (!(s = prod(e, s, o, depth))) return 0;
    for (;;) {
        const char *t = skip_ws(s);
        if (*t != '+' && *t != '-') return s;
        struct val b;
        int neg = *t == '-';
        if (!(s = prod(e, t + 1, &b, depth))) return 0;
        o->px += neg ? -b.px : b.px; o->pct += neg ? -b.pct : b.pct; o->unit |= b.unit;
    }
}
static int cap(int64_t v) { v = (v + (v < 0 ? -500 : 500)) / 1000; return v > 1000000 ? 1000000 : v < -1000000 ? -1000000 : (int)v; }
static int length(const struct env *e, const char *s, struct len *o) {      /* 1 = довжина або auto */
    struct val v;
    if (ieq(s, "auto") || ieq(s, "none") || ieq(s, "normal") || ieq(s, "initial") || ieq(s, "unset") || ieq(s, "max-content") || ieq(s, "min-content") || ieq(s, "fit-content")) { o->set = o->px = o->pct = 0; return 1; }
    s = factor(e, s, &v, 0);
    if (!s || *skip_ws(s) || (!v.unit && v.px)) return 0;
    o->set = 1; o->px = cap(v.px); o->pct = cap(v.pct * 100);
    if (v.px && !o->px) o->px = v.px > 0 ? 1 : 0;           /* тонка лінія лишається видимою */
    return 1;
}
static int px(const struct env *e, const char *s, int *o) { struct len l = { 0, 0, 0 }; if (!length(e, s, &l) || !l.set) return 0; *o = l.px; return 1; }

/* ================= кольори ================= */
static const struct { const char *n; uint32_t c; } colors[] = {
    { "aliceblue", 0xF0F8FF }, { "antiquewhite", 0xFAEBD7 }, { "aqua", 0x00FFFF }, { "aquamarine", 0x7FFFD4 }, { "azure", 0xF0FFFF }, { "beige", 0xF5F5DC }, { "bisque", 0xFFE4C4 },
    { "black", 0 }, { "blanchedalmond", 0xFFEBCD }, { "blue", 0x0000FF }, { "blueviolet", 0x8A2BE2 }, { "brown", 0xA52A2A }, { "burlywood", 0xDEB887 }, { "cadetblue", 0x5F9EA0 },
    { "chartreuse", 0x7FFF00 }, { "chocolate", 0xD2691E }, { "coral", 0xFF7F50 }, { "cornflowerblue", 0x6495ED }, { "cornsilk", 0xFFF8DC }, { "crimson", 0xDC143C }, { "cyan", 0x00FFFF },
    { "darkblue", 0x00008B }, { "darkcyan", 0x008B8B }, { "darkgoldenrod", 0xB8860B }, { "darkgray", 0xA9A9A9 }, { "darkgrey", 0xA9A9A9 }, { "darkgreen", 0x006400 }, { "darkkhaki", 0xBDB76B },
    { "darkmagenta", 0x8B008B }, { "darkolivegreen", 0x556B2F }, { "darkorange", 0xFF8C00 }, { "darkorchid", 0x9932CC }, { "darkred", 0x8B0000 }, { "darksalmon", 0xE9967A },
    { "darkseagreen", 0x8FBC8F }, { "darkslateblue", 0x483D8B }, { "darkslategray", 0x2F4F4F }, { "darkslategrey", 0x2F4F4F }, { "darkturquoise", 0x00CED1 }, { "darkviolet", 0x9400D3 },
    { "deeppink", 0xFF1493 }, { "deepskyblue", 0x00BFFF }, { "dimgray", 0x696969 }, { "dimgrey", 0x696969 }, { "dodgerblue", 0x1E90FF }, { "firebrick", 0xB22222 }, { "floralwhite", 0xFFFAF0 },
    { "forestgreen", 0x228B22 }, { "fuchsia", 0xFF00FF }, { "gainsboro", 0xDCDCDC }, { "ghostwhite", 0xF8F8FF }, { "gold", 0xFFD700 }, { "goldenrod", 0xDAA520 }, { "gray", 0x808080 },
    { "grey", 0x808080 }, { "green", 0x008000 }, { "greenyellow", 0xADFF2F }, { "honeydew", 0xF0FFF0 }, { "hotpink", 0xFF69B4 }, { "indianred", 0xCD5C5C }, { "indigo", 0x4B0082 },
    { "ivory", 0xFFFFF0 }, { "khaki", 0xF0E68C }, { "lavender", 0xE6E6FA }, { "lavenderblush", 0xFFF0F5 }, { "lawngreen", 0x7CFC00 }, { "lemonchiffon", 0xFFFACD }, { "lightblue", 0xADD8E6 },
    { "lightcoral", 0xF08080 }, { "lightcyan", 0xE0FFFF }, { "lightgoldenrodyellow", 0xFAFAD2 }, { "lightgray", 0xD3D3D3 }, { "lightgrey", 0xD3D3D3 }, { "lightgreen", 0x90EE90 },
    { "lightpink", 0xFFB6C1 }, { "lightsalmon", 0xFFA07A }, { "lightseagreen", 0x20B2AA }, { "lightskyblue", 0x87CEFA }, { "lightslategray", 0x778899 }, { "lightslategrey", 0x778899 },
    { "lightsteelblue", 0xB0C4DE }, { "lightyellow", 0xFFFFE0 }, { "lime", 0x00FF00 }, { "limegreen", 0x32CD32 }, { "linen", 0xFAF0E6 }, { "magenta", 0xFF00FF }, { "maroon", 0x800000 },
    { "mediumaquamarine", 0x66CDAA }, { "mediumblue", 0x0000CD }, { "mediumorchid", 0xBA55D3 }, { "mediumpurple", 0x9370DB }, { "mediumseagreen", 0x3CB371 }, { "mediumslateblue", 0x7B68EE },
    { "mediumspringgreen", 0x00FA9A }, { "mediumturquoise", 0x48D1CC }, { "mediumvioletred", 0xC71585 }, { "midnightblue", 0x191970 }, { "mintcream", 0xF5FFFA }, { "mistyrose", 0xFFE4E1 },
    { "moccasin", 0xFFE4B5 }, { "navajowhite", 0xFFDEAD }, { "navy", 0x000080 }, { "oldlace", 0xFDF5E6 }, { "olive", 0x808000 }, { "olivedrab", 0x6B8E23 }, { "orange", 0xFFA500 },
    { "orangered", 0xFF4500 }, { "orchid", 0xDA70D6 }, { "palegoldenrod", 0xEEE8AA }, { "palegreen", 0x98FB98 }, { "paleturquoise", 0xAFEEEE }, { "palevioletred", 0xDB7093 },
    { "papayawhip", 0xFFEFD5 }, { "peachpuff", 0xFFDAB9 }, { "peru", 0xCD853F }, { "pink", 0xFFC0CB }, { "plum", 0xDDA0DD }, { "powderblue", 0xB0E0E6 }, { "purple", 0x800080 },
    { "rebeccapurple", 0x663399 }, { "red", 0xFF0000 }, { "rosybrown", 0xBC8F8F }, { "royalblue", 0x4169E1 }, { "saddlebrown", 0x8B4513 }, { "salmon", 0xFA8072 }, { "sandybrown", 0xF4A460 },
    { "seagreen", 0x2E8B57 }, { "seashell", 0xFFF5EE }, { "sienna", 0xA0522D }, { "silver", 0xC0C0C0 }, { "skyblue", 0x87CEEB }, { "slateblue", 0x6A5ACD }, { "slategray", 0x708090 },
    { "slategrey", 0x708090 }, { "snow", 0xFFFAFA }, { "springgreen", 0x00FF7F }, { "steelblue", 0x4682B4 }, { "tan", 0xD2B48C }, { "teal", 0x008080 }, { "thistle", 0xD8BFD8 },
    { "tomato", 0xFF6347 }, { "turquoise", 0x40E0D0 }, { "violet", 0xEE82EE }, { "wheat", 0xF5DEB3 }, { "white", 0xFFFFFF }, { "whitesmoke", 0xF5F5F5 }, { "yellow", 0xFFFF00 },
    { "yellowgreen", 0x9ACD32 }, { "canvas", 0xFFFFFF }, { "canvastext", 0 }, { "linktext", 0x1A4FBF }, { "buttonface", 0xE5E7EB }, { "buttontext", 0 } };
static int hexd(char c) { return c >= '0' && c <= '9' ? c - '0' : ks_lower(c) >= 'a' && ks_lower(c) <= 'f' ? ks_lower(c) - 'a' + 10 : -1; }
static uint32_t byte_of(int64_t v) { v = (v + 500) / 1000; return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v; }
static int64_t hue(int64_t p, int64_t q, int64_t h) {        /* усе x1000 */
    h = (h % 360000 + 360000) % 360000;
    return h < 60000 ? p + (q - p) * h / 60000 : h < 180000 ? q : h < 240000 ? p + (q - p) * (240000 - h) / 60000 : p;
}
int css_color(const char *s, uint32_t *o) {
    if (*s == '#') {
        int d[8], n = 0;
        for (s++; n < 8 && hexd(*s) >= 0; s++) d[n++] = hexd(*s);
        if (*skip_ws(s) || (n != 3 && n != 4 && n != 6 && n != 8)) return 0;
        uint32_t c[4] = { 0, 0, 0, 255 };
        for (int i = 0; i < (n > 4 ? n / 2 : n); i++) c[i] = (uint32_t)(n > 4 ? d[i * 2] * 16 + d[i * 2 + 1] : d[i] * 17);
        *o = c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2];
        return 1;
    }
    int rgb = ks_ieqn(s, "rgb", 3), hsl = ks_ieqn(s, "hsl", 3);
    if (rgb || hsl) {
        int64_t v[4] = { 0, 0, 0, 1000 };
        while (*s && *s != '(') s++;
        if (!*s) return 0;
        s++;
        for (int i = 0; i < 4; i++) {
            while (ws(*s) || *s == ',' || *s == '/') s++;
            if (*s == ')') { if (i < 3) return 0; break; }
            if (ks_ieqn(s, "none", 4)) { s += 4; continue; }
            if (!(s = num(s, &v[i]))) return 0;
            if (*s == '%') { s++; v[i] = i == 3 ? v[i] / 100 : rgb ? v[i] * 255 / 100 : v[i]; }
            while (ks_lower(*s) >= 'a' && ks_lower(*s) <= 'z') s++;       /* deg */
        }
        uint32_t a = byte_of(v[3] * 255);
        if (hsl) {
            int64_t S = v[1] < 0 ? 0 : v[1] > 100000 ? 100000 : v[1], L = v[2] < 0 ? 0 : v[2] > 100000 ? 100000 : v[2];
            int64_t q = L < 50000 ? L * (100000 + S) / 100000 : L + S - L * S / 100000, p = 2 * L - q, h = v[0] % 360000;
            v[0] = hue(p, q, h + 120000) * 255 / 100; v[1] = hue(p, q, h) * 255 / 100; v[2] = hue(p, q, h - 120000) * 255 / 100;
        }
        *o = a << 24 | byte_of(v[0]) << 16 | byte_of(v[1]) << 8 | byte_of(v[2]);
        return 1;
    }
    if (ieq(s, "transparent")) { *o = 0; return 1; }
    for (uint32_t i = 0; i < sizeof colors / sizeof colors[0]; i++) if (ks_lower(*s) == colors[i].n[0] && ieq(s, colors[i].n)) { *o = 0xFF000000u | colors[i].c; return 1; }
    return 0;
}

/* ================= медіазапити ================= */
static int feature(const char *a, uint32_t n, int vw, int vh) {      /* вміст дужок */
    static struct css c0; struct env e = { &c0, 16, 16 };      /* потрібні лише vw і vh; на стеку структура завелика */
    char b[96];
    if (n >= sizeof b) return 0;
    memcpy(b, a, n); b[n] = 0;
    c0.vw = vw; c0.vh = vh;
    for (char *p = b; *p; p++) if (*p == '<' || *p == '>') {           /* 400px <= width <= 700px */
        char *s = b; int ok = 1, side = 0, prev = 0, less = 0, eq = 0;
        for (;;) {
            char *t = s;
            while (*t && *t != '<' && *t != '>') t++;
            char op = *t; int oe = op && t[1] == '=';
            *t = 0;
            while (t > s && ws(t[-1])) *--t = 0;
            s = (char *)(uintptr_t)skip_ws(s);
            int v;
            if (ieq(s, "width")) v = vw; else if (ieq(s, "height")) v = vh; else if (!px(&e, s, &v)) return 0;
            if (side++) ok = ok && ((less ? prev < v : prev > v) || (eq && prev == v));
            if (!op) return ok;
            prev = v; less = op == '<'; eq = oe;
            while (*s) s++;
            while (!*s || ws(*s) || *s == '<' || *s == '>' || *s == '=') { if (s >= b + n) return 0; s++; }
        }
    }
    char *v = b;
    while (*v && *v != ':') v++;
    char *end = v;
    if (*v) *v++ = 0;
    while (end > b && ws(end[-1])) *--end = 0;
    const char *f = skip_ws(b), *w = skip_ws(v);
    for (uint32_t k = (uint32_t)strlen(w); k && ws(w[k - 1]); k--) v[(w - v) + k - 1] = 0;
    int x = 0, len = px(&e, w, &x);
    if (ks_ieqn(f, "min-width", 9)) return len && vw >= x;
    if (ks_ieqn(f, "max-width", 9)) return len && vw <= x;
    if (ks_ieqn(f, "min-height", 10)) return len && vh >= x;
    if (ks_ieqn(f, "max-height", 10)) return len && vh <= x;
    if (ks_ieqn(f, "orientation", 11)) return ieq(w, vw >= vh ? "landscape" : "portrait");
    if (ks_ieqn(f, "prefers-color-scheme", 20)) return ieq(w, "light");
    if (ks_ieqn(f, "prefers-reduced-motion", 22)) return ieq(w, "reduce");
    if (ieq(f, "hover") || ieq(f, "any-hover")) return !*w || ieq(w, "hover");
    if (ieq(f, "pointer") || ieq(f, "any-pointer")) return !*w || ieq(w, "fine");
    return ieq(f, "color") || ieq(f, "width") || ieq(f, "height");
}
int css_media(const char *q, int vw, int vh) {
    q = skip_ws(q);
    if (!*q) return 1;
    for (;;) {                                             /* через кому - "або" */
        int ok = 1, neg = 0, any = 0;
        while (*q && *q != ',') {
            q = skip_ws(q);
            if (*q == '(') {
                int d = 0; const char *a = q + 1;
                do { if (*q == '(') d++; if (*q == ')') d--; if (*q) q++; } while (*q && d);
                ok = ok && feature(a, (uint32_t)(q - a - (q > a)), vw, vh); any = 1;
            } else if (ident_ch(*q)) {
                char w[16]; uint32_t n = 0;
                while (ident_ch(*q)) { if (n < 15) w[n++] = *q; q++; }
                w[n] = 0;
                if (ieq(w, "not")) neg = 1;
                else if (ieq(w, "or")) { if (ok) { while (*q && *q != ',') q++; break; } ok = 1; }
                else if (!ieq(w, "and") && !ieq(w, "only")) { ok = ok && (ieq(w, "all") || ieq(w, "screen")); any = 1; }
            } else if (*q && *q != ',') q++;
        }
        if (any && ok != neg) return 1;
        if (*q != ',') return 0;
        q++;
    }
}

/* ================= розбір таблиці стилів ================= */
static char *str_end(char *p, char *e) { char q = *p++; while (p < e && *p != q) p += *p == '\\' ? 2 : 1; return p < e ? p + 1 : e; }
static char *block_end(char *p, char *e) {                 /* p - одразу після '{'; повертає місце парної '}' */
    for (int d = 1; p < e;) {
        if (*p == '"' || *p == '\'') { p = str_end(p, e); continue; }
        if (*p == '{') d++;
        if (*p == '}' && !--d) return p;
        p++;
    }
    return e;
}
static char *until(char *p, char *e, const char *stop) {    /* перший із символів stop поза дужками й лапками */
    for (int d = 0; p < e;) {
        if (*p == '"' || *p == '\'') { p = str_end(p, e); continue; }
        if (*p == '(' || *p == '[') d++;
        if ((*p == ')' || *p == ']') && d) d--;
        if (!d) for (const char *q = stop; *q; q++) if (*p == *q) return p;
        p++;
    }
    return e;
}
/* Рядок властивостей (псує s: ставить нулі після значень). *e має бути доступним для запису */
static struct decl *decls(struct pool *pool, char *s, char *e) {
    struct decl *first = 0, **tail = &first;
    while (s < e) {
        while (s < e && (ws(*s) || *s == ';')) s++;
        char *q = until(s, e, ";{");
        if (q < e && *q == '{') { s = block_end(q + 1, e); if (s < e) s++; continue; }      /* вкладені правила не підтримуємо */
        char *c = s;
        while (c < q && *c != ':') c++;
        if (c < q) {
            char *ne = c, *v = c + 1, *ve = q;
            int imp = 0, custom = s[0] == '-' && s[1] == '-';
            while (ne > s && ws(ne[-1])) ne--;
            while (v < ve && ws(*v)) v++;
            for (char *b = ve; b > v; b--) if (b[-1] == '!') { if (ks_ieqn(skip_ws(b), "important", 9)) { imp = 1; ve = b - 1; } break; }
            while (ve > v && ws(ve[-1])) ve--;
            *ne = 0;
            char save = *ve;
            if (!custom) for (char *k = s; *k; k++) *k = ks_lower(*k);
            int id = custom ? P_CUSTOM : prop_id(s);
            if (id >= 0 && (ve > v || custom)) {
                struct decl *d = pool_alloc(pool, sizeof *d);
                *ve = 0;
                d->prop = id; d->imp = imp; d->name = s; d->val = v;
                *tail = d; tail = &d->next;
            } else *ve = save;
        }
        s = q < e ? q + 1 : e;
    }
    return first;
}
static struct rule **bucket(struct css *c, const struct comp *k, int pe) {
    const struct simple *best = 0;
    for (const struct simple *q = k->s; q; q = q->next) if (q->kind <= S_CLASS && (!best || best->kind == S_TAG || q->kind == S_ID)) best = q;
    return best ? &c->b[pe][hash(best->name, 2166136261u + best->kind)] : &c->any[pe];
}
/* Анімацій немає, але вигляд після них потрібен: "з'явився з прозорого" має лишитись видимим */
static void keyframes(struct css *c, char *s, char *b, char *e) {
    struct decl *d = 0;
    while (*s && !ws(*s)) s++;
    const char *n = skip_ws(s), *q = n;
    while (ident_ch(*q)) q++;
    char *name = pool_strn(c->pool, n, (size_t)(q - n));
    while (b < e) {
        char *p = until(b, e, "{");
        if (p >= e) break;
        char *x = block_end(p + 1, e);
        for (char *k = b; k < p; k++) if (ks_ieqn(k, "100%", 4) || ks_ieqn(k, "to", 2)) { d = decls(c->pool, p + 1, x); break; }
        b = x < e ? x + 1 : e;
    }
    if (!d) return;
    struct keyfr *k = pool_alloc(c->pool, sizeof *k);
    k->name = name; k->d = d; k->next = c->kf; c->kf = k;
}
/* @supports: "вміємо", якщо знаємо властивість. (a:b) and (c:d), not (...), or */
static int supports(const char *s) {
    int ok = 1, neg = 0, op = 0;
    for (;;) {
        s = skip_ws(s);
        if (!*s) return ok;
        if (*s == '(') {
            const char *a = skip_ws(s + 1), *b = s; int d = 0, r;
            do { if (*s == '(') d++; if (*s == ')') d--; if (*s) s++; } while (*s && d);
            if (*a == '(' || ks_ieqn(a, "not", 3)) { char t[256]; uint32_t n = (uint32_t)(s - b); if (n < 3 || n > sizeof t) return 0; memcpy(t, b + 1, n - 2); t[n - 2] = 0; r = supports(t); }
            else {
                char t[48]; uint32_t n = 0;
                while (n < sizeof t - 1 && ident_ch(a[n])) { t[n] = ks_lower(a[n]); n++; }
                t[n] = 0;
                const char *v = skip_ws(a + n);
                r = (t[0] == '-' && t[1] == '-') || (*v == ':' && prop_id(t) > 0 && !(ks_eq(t, "display") && !ks_ieqn(skip_ws(v + 1), "grid", 4) && !ks_ieqn(skip_ws(v + 1), "flex", 4)));
            }
            if (neg) r = !r;
            neg = 0;
            ok = op == 'o' ? ok || r : ok && r;
        } else if (ks_ieqn(s, "not", 3)) { neg = 1; s += 3; }
        else if (ks_ieqn(s, "and", 3)) { op = 'a'; s += 3; }
        else if (ks_ieqn(s, "or", 2)) { op = 'o'; s += 2; }
        else return 0;                                       /* selector(...) і все невідоме */
    }
}
static void rules(struct css *c, char *s, char *e, int depth) {
    while (s < e) {
        while (s < e && (ws(*s) || *s == '}' || *s == ';')) s++;
        if (e - s >= 4 && !memcmp(s, "<!--", 4)) { s += 4; continue; }
        if (e - s >= 3 && !memcmp(s, "-->", 3)) { s += 3; continue; }
        if (s >= e) return;
        char *p = until(s, e, *s == '@' ? ";{" : "{}");
        if (p >= e || *p != '{') { s = p < e ? p + 1 : e; continue; }
        char *b = p + 1, *be = block_end(b, e);
        *p = 0;
        if (*s == '@') {
            int in = 0;
            if (ks_ieqn(s, "@media", 6)) in = css_media(s + 6, c->vw, c->vh);
            else if (ks_ieqn(s, "@supports", 9)) in = supports(s + 9);
            else if (ks_ieqn(s, "@layer", 6)) in = 1;
            if (in && depth < 6) rules(c, b, be, depth + 1);
            else if (ks_ieqn(s, "@keyframes", 10) || ks_ieqn(s, "@-webkit-keyframes", 18)) keyframes(c, s, b, be);
        } else {
            const char *t = s;
            struct sel *first = 0, **tail = &first;
            for (;;) {                                      /* помилка в одному селекторі не скасовує сусідніх */
                struct sel *r = one_sel(c->pool, &t, 0);
                if (r) { *tail = r; tail = &r->next; }
                else t = until((char *)(uintptr_t)t, p, ",");
                if (*t != ',') break;
                t++;
            }
            struct decl *d = first ? decls(c->pool, b, be) : 0;
            for (struct sel *r = first; r && d; r = r->next) {
                struct rule *q = pool_alloc(c->pool, sizeof *q), **h = bucket(c, r->c, r->pe > 0);
                q->pe = r->pe; q->c = r->c; q->spec = r->spec; q->order = ++c->order; q->d = d;
                q->next = *h; *h = q;
            }
        }
        s = be < e ? be + 1 : e;
    }
}
struct css *css_new(struct pool *p, struct pool *tmp, int vw, int vh) {
    struct css *c = pool_alloc(p, sizeof *c);
    c->pool = p; c->tmp = tmp; c->vw = vw; c->vh = vh;
    return c;
}
void css_add(struct css *c, const char *t, uint32_t n) {
    char *b = pool_alloc(c->pool, n + 2);
    uint32_t w = 0;
    char q = 0;
    if (n >= 3 && !memcmp(t, "\xEF\xBB\xBF", 3)) { t += 3; n -= 3; }      /* позначка порядку байтів зіпсувала б перший селектор */
    for (uint32_t i = 0; i < n; i++) {                      /* копія без коментарів */
        if (!t[i]) continue;
        if (!q && t[i] == '/' && i + 1 < n && t[i + 1] == '*') {
            for (i += 2; i + 1 < n && !(t[i] == '*' && t[i + 1] == '/'); i++) { }
            i++; b[w++] = ' ';
            continue;
        }
        if (q) { if (t[i] == '\\' && i + 1 < n && t[i + 1]) b[w++] = t[i++]; else if (t[i] == q || t[i] == '\n') q = 0; }
        else if (t[i] == '"' || t[i] == '\'') q = t[i];
        b[w++] = t[i];
    }
    rules(c, b, b + w, 0);
}
struct cssurl *css_urls(struct css *c) { return c->urls; }
uint32_t css_rules(const struct css *c) { return c->order; }

/* ================= застосування властивостей ================= */
static int kw(const char *v, const char *list) {            /* номер слова v у "a b c" або -1 */
    for (int i = 0; *list; i++) {
        uint32_t n = 0;
        while (list[n] && list[n] != ' ') n++;
        if (ks_ieqn(v, list, n) && (!v[n] || ws(v[n]))) return i;
        list += n;
        while (*list == ' ') list++;
    }
    return -1;
}
/* Наступне слово значення: пробіли й коми поза дужками розділяють (коми - якщо comma) */
static const char *tok(const char *s, char *o, uint32_t max, int comma) {
    uint32_t n = 0; int d = 0;
    char q = 0;
    while (ws(*s) || (comma && *s == ',')) s++;
    for (; *s && (d || q || !(ws(*s) || (comma && *s == ','))); s++) {
        if (q) { if (*s == q) q = 0; } else if (*s == '"' || *s == '\'') q = *s;
        else if (*s == '(') d++; else if (*s == ')') d--;
        if (n + 1 < max) o[n++] = *s;
    }
    o[n] = 0;
    return n ? s : 0;
}
#define TOK 256
static int sides(const struct env *e, const char *v, struct len o[4]) {      /* 1-4 значення */
    char t[TOK]; struct len l[4]; int n = 0;
    while (n < 4 && (v = tok(v, t, TOK, 0))) if (!length(e, t, &l[n++])) return 0;
    if (!n) return 0;
    o[0] = l[0]; o[1] = n > 1 ? l[1] : l[0]; o[2] = n > 2 ? l[2] : l[0]; o[3] = n > 3 ? l[3] : o[1];
    return 1;
}
static int bstyle(const char *t) { int k = kw(t, "none hidden solid dashed dotted double groove ridge inset outset"); return k < 0 ? -1 : k < 2 ? 0 : k == 3 ? 2 : k == 4 ? 3 : 1; }      /* 1 суцільна, 2 риски, 3 крапки */
static int bwidth(const struct env *e, const char *t, int *o) { int k = kw(t, "thin medium thick"); if (k >= 0) { *o = k * 2 + 1; return 1; } return px(e, t, o); }
static int color_or_cur(const char *t, uint32_t *c, const struct style *st) { if (ieq(t, "currentcolor")) { *c = st->color; return 1; } return css_color(t, c); }
static void border(const struct env *e, struct style *st, const char *v, int a, int b) {
    char t[TOK]; int w = 3, s = 0, cs = 0; uint32_t c = 0;
    while ((v = tok(v, t, TOK, 0))) {
        int k = bstyle(t), x;
        if (k >= 0) s = k; else if (bwidth(e, t, &x)) w = x; else if (color_or_cur(t, &c, st)) cs = 1;
    }
    for (int i = a; i <= b; i++) { st->bw[i] = w; st->bs[i] = (uint8_t)s; st->bc[i] = c; st->bcset[i] = (uint8_t)cs; }
}
static struct cssurl *url_of(struct css *c, const char *v) {        /* url("...") */
    if (!ks_ieqn(v, "url(", 4)) return 0;
    v = skip_ws(v + 4);
    char q = *v == '"' || *v == '\'' ? *v++ : 0;
    uint32_t n = 0;
    while (v[n] && (q ? v[n] != q : v[n] != ')')) n++;
    for (struct cssurl *u = c->urls; u; u = u->next) if (!memcmp(u->url, v, n < strlen(u->url) ? n : strlen(u->url)) && strlen(u->url) == n) return u;
    struct cssurl *u = pool_alloc(c->pool, sizeof *u);
    u->url = pool_strn(c->pool, v, n);
    u->next = c->urls; c->urls = u;
    return u;
}
/* Частина значення до коми поза дужками */
static const char *layer(const char *s, char *o, uint32_t max) {
    uint32_t n = 0; int d = 0; char q = 0;
    s = skip_ws(s);
    if (!*s) return 0;
    for (; *s && (d || q || *s != ','); s++) {
        if (q) { if (*s == q) q = 0; } else if (*s == '"' || *s == '\'') q = *s;
        else if (*s == '(') d++; else if (*s == ')') { if (--d < 0) break; }
        if (n + 1 < max) o[n++] = *s;
    }
    while (n && ws(o[n - 1])) n--;
    o[n] = 0;
    return *s == ',' ? s + 1 : *s == ')' ? "" : s;
}
/* linear-gradient(to right, #fff 10%, red), radial-gradient(circle at 50% 0, ...) */
static const struct grad *gradient(struct css *c, const struct style *st, const char *v) {
    char a[TOK], t[TOK]; struct grad g; int auto_[GSTOPS], old = ks_ieqn(v, "-webkit-", 8), k = 0;
    memset(&g, 0, sizeof g);
    g.ang = 180; g.cx = g.cy = 50;
    for (const char *q = v; *q && *q != '('; q++) if (ks_ieqn(q, "radial", 6)) g.radial = 1; else if (ks_ieqn(q, "conic", 5)) return 0;
    while (*v && *v != '(') v++;
    if (!*v) return 0;
    for (v++; *v && (v = layer(v, a, TOK)); k++) {
        const char *q = tok(a, t, TOK, 0); uint32_t col; int64_t x; const char *u;
        if (!q) continue;
        if (color_or_cur(t, &col, st)) {
            int pos = -1, more = 0;
            do {                                             /* "red 10% 20%" - дві зупинки одного кольору */
                q = tok(q, t, TOK, 0);
                if (q && (u = num(t, &x))) pos = *u == '%' ? (int)(x / 10) : !x ? 0 : -1; else if (more) break;
                if (g.n == GSTOPS) break;
                g.c[g.n] = col; auto_[g.n] = pos < 0; g.pos[g.n++] = (int16_t)(pos < 0 ? 0 : pos > 30000 ? 30000 : pos);
                more = 1;
            } while (q);
            continue;
        }
        if (k) continue;                                     /* підказка середини без кольору */
        if (g.radial) { for (; q; q = tok(q, t, TOK, 0)) if (ieq(t, "at")) { int i = 0; while (i < 2 && (q = tok(q, t, TOK, 0))) { int p = kw(t, "left top center right bottom"); if (p < 0 && (u = num(t, &x)) && *u == '%') { *(i ? &g.cy : &g.cx) = (uint8_t)(x < 0 ? 0 : x > 100000 ? 100 : x / 1000); } else if (p >= 0) { if (p == 1 || p == 4) g.cy = p == 1 ? 0 : 100; else if (p != 2) g.cx = p == 0 ? 0 : 100; } i++; } break; } continue; }
        if ((u = num(t, &x))) { int64_t deg = ks_ieqn(u, "turn", 4) ? x * 360 / 1000 : ks_ieqn(u, "rad", 3) ? x * 573 / 10000 : x / 1000; if (old) deg = 90 - deg; g.ang = (int16_t)((deg % 360 + 360) % 360); continue; }
        int dx = 0, dy = 0;
        for (; q; q = tok(q, t, TOK, 0)) { int p = kw(t, "left right top bottom"); if (p == 0) dx = -1; if (p == 1) dx = 1; if (p == 2) dy = -1; if (p == 3) dy = 1; }
        if (old) { dx = -dx; dy = -dy; }
        if (dx || dy) g.ang = (int16_t)(!dy ? (dx > 0 ? 90 : 270) : !dx ? (dy > 0 ? 180 : 0) : dy < 0 ? (dx > 0 ? 45 : 315) : (dx > 0 ? 135 : 225));
    }
    if (!g.n) return 0;
    if (auto_[0]) { g.pos[0] = 0; auto_[0] = 0; }
    if (g.n > 1 && auto_[g.n - 1]) { g.pos[g.n - 1] = g.pos[0] > 10000 ? g.pos[0] : 10000; auto_[g.n - 1] = 0; }
    for (int i = 1; i < g.n; i++) if (auto_[i]) {            /* рівномірно між сусідами з відомим місцем */
        int j = i;
        while (auto_[j]) j++;
        for (int m = i; m < j; m++) { g.pos[m] = (int16_t)(g.pos[i - 1] + (g.pos[j] - g.pos[i - 1]) * (m - i + 1) / (j - i + 1)); auto_[m] = 0; }
    }
    for (int i = 1; i < g.n; i++) if (g.pos[i] < g.pos[i - 1]) g.pos[i] = g.pos[i - 1];
    struct grad *r = pool_alloc(c->tmp, sizeof *r);
    *r = g;
    return r;
}
static void shadows(const struct env *e, struct style *st, const char *v) {
    char a[TOK], t[TOK];
    st->nsh = 0;
    if (kw(v, "none initial unset") >= 0) return;
    while (st->nsh < 2 && *v && (v = layer(v, a, TOK))) {
        struct shadow s = { 0, 0, 0, 0, 0xFF000000u }; int n = 0, in = 0, x; uint32_t col;
        s.c = st->color;
        for (const char *q = a; (q = tok(q, t, TOK, 0));) {
            if (ieq(t, "inset")) in = 1;
            else if (color_or_cur(t, &col, st)) s.c = col;
            else if (px(e, t, &x)) { x = x > 200 ? 200 : x < -200 ? -200 : x; if (n == 0) s.x = x; if (n == 1) s.y = x; if (n == 2) s.blur = x < 0 ? 0 : x; if (n == 3) s.spread = x; n++; }
        }
        if (!in && n >= 2 && s.c >> 24 && (s.x || s.y || s.blur || s.spread)) st->sh[st->nsh++] = s;
    }
}
static int is_grad(const char *t) { for (int i = 0; i < 24 && t[i] && t[i] != '('; i++) if (ks_ieqn(t + i, "gradient", 8)) return 1; return 0; }
static void bgsize(const struct env *e, struct style *st, const char *v) {
    char t[TOK]; int k = kw(v, "auto cover contain"), i = 0;
    st->bgsize = (uint8_t)(k > 0 ? k : 0);
    if (k > 0) return;
    st->bgw = st->bgh = (struct len){ 0, 0, 0 };
    while (i < 2 && (v = tok(v, t, TOK, 0))) length(e, t, i++ ? &st->bgh : &st->bgw);
    if (st->bgw.set || st->bgh.set) st->bgsize = BGS_LEN;
}
/* data:-адреси бувають довгі: у робочий рядок замість них іде "url(", а сама адреса лишається у *u */
static const char *no_urls(const char *v, char *o, uint32_t max, const char **u) {
    uint32_t n = 0;
    *u = 0;
    while (*v && n + 6 < max) {
        if (!ks_ieqn(v, "url(", 4)) { o[n++] = *v++; continue; }
        if (!*u) *u = v;
        memcpy(o + n, "url()", 5); n += 5;
        v = skip_ws(v + 4);
        char q = *v == '"' || *v == '\'' ? *v++ : ')';
        while (*v && *v != q) v++;
        while (*v && *v != ')') v++;
        if (*v) v++;
    }
    o[n] = 0;
    return o;
}
static void bgimage(struct css *c, struct style *st, const char *v) {      /* кілька шарів: беремо по одній картинці й градієнту */
    char a[1024], b[1024]; const char *u;
    v = no_urls(v, b, sizeof b, &u);
    st->bgimg = 0; st->grad = 0;
    while (*v && (v = layer(v, a, sizeof a))) {
        if (!st->bgimg && ks_ieqn(a, "url(", 4)) { st->bgimg = url_of(c, u); st->gradtop = st->grad != 0; }
        else if (!st->grad && is_grad(a)) st->grad = gradient(c, st, a);
    }
}
static void bgpos(const struct env *e, struct style *st, const char *t, int *n) {
    struct len l = { 1, 0, 0 };
    int k = kw(t, "left top center right bottom");
    if (k >= 0) l.pct = k == 2 ? 5000 : k > 2 ? 10000 : 0; else if (!length(e, t, &l)) return;
    if (k == 1 || k == 4) st->bgy = l;
    else if (k == 0 || k == 3 || !*n) { st->bgx = l; if (k == 2 && !*n) st->bgy = l; }
    else st->bgy = l;
    ++*n;
}
static void background(struct css *c, const struct env *e, struct style *st, const char *v) {
    char a[1024], b[1024], t[1024]; const char *u;
    v = no_urls(v, b, sizeof b, &u);
    st->bg = 0; st->bgimg = 0; st->grad = 0; st->gradtop = 0; st->bgsize = 0; st->bgrepx = st->bgrepy = 1; st->bgx = st->bgy = (struct len){ 1, 0, 0 };
    while (*v && (v = layer(v, a, sizeof a))) {
        int size = 0, np = 0, mine = !st->bgimg; char sz[64] = "";      /* положення й розмір - від шару з картинкою */
        for (const char *q = a; (q = tok(q, t, sizeof t, 0));) {
            uint32_t col;
            char *sl = t;
            if (*t != '/' && !ks_ieqn(t, "url(", 4) && !is_grad(t)) { while (*sl && *sl != '/' && *sl != '(') sl++; if (*sl != '/') sl = t; }      /* "center/cover" */
            if (*t == '/') { size = 1; if (!t[1]) continue; memmove(t, t + 1, strlen(t)); }
            else if (sl != t) { *sl = 0; if (mine) bgpos(e, st, t, &np); size = 1; memmove(t, sl + 1, strlen(sl + 1) + 1); }
            if (!*t) continue;
            if (color_or_cur(t, &col, st)) st->bg = col;
            else if (ks_ieqn(t, "url(", 4)) { if (mine) { st->bgimg = url_of(c, u); st->gradtop = st->grad != 0; } }
            else if (is_grad(t)) { if (!st->grad) st->grad = gradient(c, st, t); }
            else if (!mine) continue;
            else if (kw(t, "no-repeat") == 0) st->bgrepx = st->bgrepy = 0;
            else if (kw(t, "repeat-x") == 0) st->bgrepy = 0;
            else if (kw(t, "repeat-y") == 0) st->bgrepx = 0;
            else if (kw(t, "repeat scroll fixed local border-box padding-box content-box none") >= 0) { }
            else if (size) { ks_cat(sz, t, sizeof sz); ks_cat(sz, " ", sizeof sz); }
            else bgpos(e, st, t, &np);
        }
        if (sz[0] && mine) bgsize(e, st, sz);
    }
}
static int font_size(const struct env *e, const char *v, int parent) {       /* -1 = не розмір */
    static const uint8_t abs[8] = { 9, 10, 13, 16, 18, 24, 32, 48 };
    struct env p = *e; struct len l = { 0, 0, 0 };
    int k = kw(v, "xx-small x-small small medium large x-large xx-large xxx-large");
    if (k >= 0) return abs[k];
    k = kw(v, "smaller larger");
    if (k >= 0) return k ? parent * 6 / 5 : parent * 5 / 6;
    p.fs = parent;
    if (!length(&p, v, &l) || !l.set) return -1;
    k = len_px(l, parent, parent);
    return k < 0 ? 0 : k > 400 ? 400 : k;
}
static int mono(const char *v);
static int line_height(const struct env *e, const char *v, int fs) {
    int64_t n; const char *q;
    if (ieq(v, "normal")) return 0;
    if ((q = num(v, &n)) && !*q) return (int)(n * fs / 1000 > 2000 ? 2000 : n * fs / 1000);
    struct len l = { 0, 0, 0 };
    return length(e, v, &l) && l.set ? len_px(l, fs, 0) : 0;
}
static int weight(const char *v) { return kw(v, "bold bolder 600 700 800 900 750 650") >= 0 ? 1 : kw(v, "normal lighter 100 200 300 400 500") >= 0 ? 0 : -1; }
static void font(const struct env *e, struct style *st, const char *v, int pfs, int size_only) {
    char t[TOK]; int bold = 0;
    if (kw(v, "caption icon menu message-box small-caption status-bar inherit initial unset") >= 0) return;
    while ((v = tok(v, t, TOK, 0))) {
        char *sl = t;
        while (*sl && *sl != '/') sl++;
        int lh = *sl == '/';
        *sl = 0;
        if (weight(t) > 0) { bold = 1; continue; }
        int k = weight(t) < 0 ? font_size(e, t, pfs) : -1;
        if (k < 0) continue;
        if (size_only) st->fs = k; else { st->lh = lh && sl[1] ? line_height(e, sl + 1, st->fs) : 0; }
        break;
    }
    if (!size_only) { st->bold = (uint8_t)bold; st->mono = (uint8_t)mono(v ? v : ""); }
}
static void flex(const struct env *e, struct style *st, const char *v) {
    char t[TOK]; int n = 0;
    if (ieq(v, "none")) { st->grow = st->shrink = 0; st->basis.set = 0; return; }
    st->grow = 100; st->shrink = 100; st->basis = (struct len){ 1, 0, 0 };
    if (ieq(v, "auto")) { st->basis.set = 0; return; }
    if (ieq(v, "initial")) { st->grow = 0; st->basis.set = 0; return; }
    while ((v = tok(v, t, TOK, 0))) {
        int64_t x; const char *q = num(t, &x);
        if (q && !*q && n < 2) { if (x > 1000000) x = 1000000; if (n++) st->shrink = (int)(x / 10); else st->grow = (int)(x / 10); }
        else length(e, t, &st->basis);
    }
}
static int number(const char *v, int scale) { int64_t x; const char *q = num(v, &x); return !q || x < 0 ? 0 : x > 1000000 ? 1000 * scale : (int)(x * scale / 1000); }
static int list_type(const char *v) {
    static const uint8_t m[] = { LI_NONE, LI_DISC, LI_DISC, LI_DISC, LI_DECIMAL, LI_DECIMAL, LI_ALPHA, LI_ALPHA, LI_UALPHA, LI_UALPHA, LI_ROMAN, LI_UROMAN };
    int k = kw(v, "none disc circle square decimal decimal-leading-zero lower-alpha lower-latin upper-alpha upper-latin lower-roman upper-roman");
    return k < 0 ? -1 : m[k];
}
static void transform(const struct env *e, struct style *st, const char *v) {
    st->tx = st->ty = (struct len){ 0, 0, 0 }; st->rot = 0;
    for (const char *r = v; *r; r++) if (ks_ieqn(r, "rotate(", 7)) { int64_t x; const char *u = num(skip_ws(r + 7), &x); if (u) st->rot = (int)((ks_ieqn(u, "turn", 4) ? x * 360 : x) / 1000 % 360 + 360) % 360; break; }
    for (; *v; v++) if (ks_ieqn(v, "translate", 9)) {
        char a[TOK], t[TOK]; uint32_t n = 0; int d = 0;
        char ax = ks_lower(v[9]);
        while (*v && *v != '(') v++;
        for (; *v; v++) { if (*v == '(' && !d++) continue; if (*v == ')' && !--d) break; if (n + 1 < TOK) a[n++] = *v; }
        a[n] = 0;
        const char *p = tok(a, t, TOK, 1);
        if (!p) return;
        length(e, t, ax == 'y' ? &st->ty : &st->tx);
        if (ax != 'x' && ax != 'y' && tok(p, t, TOK, 1)) length(e, t, &st->ty);
        return;
    }
}
static uint8_t alpha(const char *v) { int64_t x; const char *r = num(v, &x); if (!r) return 255; if (*r == '%') x /= 100; return (uint8_t)(x <= 0 ? 0 : x >= 1000 ? 255 : x * 255 / 1000); }
static int mono(const char *v) {                             /* перший знайомий шрифт у списку */
    for (const char *s = v; *s; s++) if (ks_ieqn(s, "fixel", 5)) return TF_FIXEL; else if (ks_ieqn(s, "arsenal", 7)) return TF_ARSENAL; else if (ks_ieqn(s, "mono", 4) || ks_ieqn(s, "courier", 7) || ks_ieqn(s, "consolas", 8) || ks_ieqn(s, "menlo", 5)) return TF_MONO; else if (ks_ieqn(s, "sans", 4) || ks_ieqn(s, "serif", 5) || ks_ieqn(s, "arial", 5)) return 0;
    return 0;
}
static void set_len(const struct env *e, struct len *o, const char *v) { struct len l; if (length(e, v, &l)) *o = l; }

/* Логічні властивості: письмо в нас завжди зліва направо, тож це просто інші назви */
static int physical(int p) {
    switch (p) {
    case P_MARGIN_IS: return P_MARGIN_L; case P_MARGIN_IE: return P_MARGIN_R; case P_MARGIN_BS: return P_MARGIN_T; case P_MARGIN_BE: return P_MARGIN_B;
    case P_PADDING_IS: return P_PADDING_L; case P_PADDING_IE: return P_PADDING_R; case P_PADDING_BS: return P_PADDING_T; case P_PADDING_BE: return P_PADDING_B;
    case P_INSET_IS: return P_LEFT; case P_INSET_IE: return P_RIGHT; case P_INSET_BS: return P_TOP; case P_INSET_BE: return P_BOTTOM;
    case P_INLINE_SIZE: return P_WIDTH; case P_BLOCK_SIZE: return P_HEIGHT; case P_MAX_IS: return P_MAX_W; case P_MIN_IS: return P_MIN_W; case P_MAX_BS: return P_MAX_H; case P_MIN_BS: return P_MIN_H;
    case P_BORDER_IS: return P_BORDER_L; case P_BORDER_IE: return P_BORDER_R; case P_BORDER_BLS: return P_BORDER_T; case P_BORDER_BLE: return P_BORDER_B;
    default: return p;
    }
}
static void apply(struct css *c, const struct env *e, struct style *st, const struct style *pa, int prop, const char *v) {
    char t[TOK]; int k; uint32_t col;
    const char *r;
    prop = physical(prop);
    if (kw(v, "inherit") == 0) {                             /* решта ключових слів або успадковані й так, або рідкісні */
        if (prop == P_COLOR) st->color = pa->color;
        if (prop == P_BG_COLOR || prop == P_BG) st->bg = pa->bg;
        if (prop == P_TEXT_ALIGN) st->align = pa->align;
        if (prop == P_FONT_WEIGHT || prop == P_FONT) st->bold = pa->bold;
        if (prop == P_WIDTH) st->w = pa->w;
        if (prop == P_HEIGHT) st->h = pa->h;
        if (prop == P_TEXT_DECO) { st->underline = pa->underline; st->strike = pa->strike; }
        return;
    }
    switch (prop) {
    case P_COLOR: if (css_color(v, &col)) st->color = col; else if (kw(v, "initial unset revert") >= 0) st->color = pa->color; break;
    case P_BG_COLOR: if (color_or_cur(v, &col, st)) st->bg = col; else if (kw(v, "initial unset none revert") >= 0) st->bg = 0; break;
    case P_BG: background(c, e, st, v); break;
    case P_BG_IMAGE:
        st->gradtop = 0; bgimage(c, st, v);
        break;
    case P_BG_SIZE: case P_MASK_SIZE: case P_WMASK_SIZE: { char a[TOK]; if (layer(v, a, TOK)) bgsize(e, st, a); break; }
    case P_BG_REPEAT: st->bgrepx = kw(v, "repeat repeat-x round space") >= 0; st->bgrepy = kw(v, "repeat repeat-y round space") >= 0; break;
    case P_BG_POS: k = 0; while (k < 2 && (v = tok(v, t, TOK, 0))) bgpos(e, st, t, &k); break;
    case P_BORDER: border(e, st, v, 0, 3); break;
    case P_BORDER_T: case P_BORDER_R: case P_BORDER_B: case P_BORDER_L: border(e, st, v, prop - P_BORDER_T, prop - P_BORDER_T); break;
    case P_BORDER_COLOR: case P_BORDER_STYLE: case P_BORDER_WIDTH: {
        int n = 0;
        while (n < 4 && (v = tok(v, t, TOK, 0))) {
            for (int i = 0; i < 4; i++) {
                if (!(n == 0 || (n == 1 && (i & 1)) || (n == 2 && i == 2) || (n == 3 && i == 3))) continue;
                if (prop == P_BORDER_COLOR) { if (color_or_cur(t, &col, st)) { st->bc[i] = col; st->bcset[i] = 1; } }
                else if (prop == P_BORDER_STYLE) { k = bstyle(t); if (k >= 0) st->bs[i] = (uint8_t)k; }
                else bwidth(e, t, &st->bw[i]);
            }
            n++;
        }
        break;
    }
    case P_BORDER_TC: case P_BORDER_RC: case P_BORDER_BC: case P_BORDER_LC: if (color_or_cur(v, &col, st)) { st->bc[prop - P_BORDER_TC] = col; st->bcset[prop - P_BORDER_TC] = 1; } break;
    case P_BORDER_TS: case P_BORDER_RS: case P_BORDER_BS: case P_BORDER_LS: k = bstyle(v); if (k >= 0) st->bs[prop - P_BORDER_TS] = (uint8_t)k; break;
    case P_BORDER_TW: case P_BORDER_RW: case P_BORDER_BW: case P_BORDER_LW: bwidth(e, v, &st->bw[prop - P_BORDER_TW]); break;
    case P_BORDER_COLLAPSE: st->collapse = kw(v, "collapse") == 0; break;
    case P_BORDER_SPACING: if (tok(v, t, TOK, 0) && px(e, t, &k) && k >= 0) st->spacing = (uint8_t)(k > 100 ? 100 : k); break;
    case P_TOP: set_len(e, &st->pos[0], v); break;
    case P_RIGHT: set_len(e, &st->pos[1], v); break;
    case P_BOTTOM: set_len(e, &st->pos[2], v); break;
    case P_LEFT: set_len(e, &st->pos[3], v); break;
    case P_INSET: sides(e, v, st->pos); break;
    case P_BOX_SIZING: st->border_box = kw(v, "border-box") == 0; break;
    case P_CLEAR: k = kw(v, "none left right both"); if (k >= 0) st->clear = (uint8_t)k; break;
    case P_FLOAT: k = kw(v, "none left right"); if (k >= 0) st->flt = (uint8_t)k; break;
    case P_DISPLAY: {
        static const uint8_t m[] = { D_NONE, D_INLINE, D_BLOCK, D_IBLOCK, D_LIST, D_FLEX, D_IFLEX, D_GRID, D_IGRID, D_TABLE, D_ITABLE, D_ROWGROUP, D_ROWGROUP, D_ROWGROUP, D_ROW, D_CELL,
                                     D_CAPTION, D_COL, D_COL, D_CONTENTS, D_BLOCK, D_FLEX, D_IFLEX };
        k = kw(v, "none inline block inline-block list-item flex inline-flex grid inline-grid table inline-table table-row-group table-header-group table-footer-group table-row table-cell "
                  "table-caption table-column table-column-group contents flow-root -webkit-box -webkit-inline-box");
        if (k >= 0) st->display = m[k];
        if (kw(v, "flow-root") == 0) st->clip = st->clip ? st->clip : 2;
        break;
    }
    case P_FLEX: flex(e, st, v); break;
    case P_FLEX_BASIS: set_len(e, &st->basis, v); break;
    case P_FLEX_GROW: st->grow = number(v, 100); break;
    case P_FLEX_SHRINK: st->shrink = number(v, 100); break;
    case P_FLEX_DIR: case P_FLEX_WRAP: case P_FLEX_FLOW:
        for (r = v; (r = tok(r, t, TOK, 0));) {
            k = kw(t, "row column row-reverse column-reverse"); if (k >= 0) { st->column = k & 1; st->reverse = k > 1; }
            k = kw(t, "nowrap wrap wrap-reverse"); if (k >= 0) st->wrap = k > 0;
        }
        break;
    case P_ORDER: { int64_t x; if (num(v, &x)) st->order = (int)(x / 1000 > 10000 ? 10000 : x / 1000 < -10000 ? -10000 : x / 1000); break; }
    case P_JUSTIFY: {
        static const uint8_t m[] = { J_START, J_START, J_START, J_START, J_START, J_CENTER, J_END, J_END, J_END, J_BETWEEN, J_AROUND, J_EVENLY };
        k = kw(v, "normal flex-start start left stretch center flex-end end right space-between space-around space-evenly"); if (k >= 0) st->justify = m[k];
        break;
    }
    case P_ALIGN_ITEMS: case P_ALIGN_SELF: case P_JUSTIFY_ITEMS: case P_PLACE_ITEMS: {
        static const uint8_t m[] = { A_AUTO, A_STRETCH, A_STRETCH, A_START, A_START, A_START, A_START, A_CENTER, A_END, A_END };
        k = kw(v, "auto normal stretch flex-start start self-start baseline center flex-end end");
        if (k < 0) break;
        if (prop == P_ALIGN_SELF) st->aself = m[k]; else if (prop == P_JUSTIFY_ITEMS) st->jitems = m[k]; else st->aitems = m[k];
        if (prop == P_PLACE_ITEMS) st->jitems = m[k];
        break;
    }
    case P_GAP: case P_GRID_GAP:
        if (!(r = tok(v, t, TOK, 0)) || !px(e, t, &k)) break;
        st->gapx = st->gapy = k;
        if (tok(r, t, TOK, 0)) px(e, t, &st->gapx);
        break;
    case P_COLUMN_GAP: px(e, v, &st->gapx); break;
    case P_ROW_GAP: px(e, v, &st->gapy); break;
    case P_GRID_ROWS: st->rows = ieq(v, "none") ? 0 : pool_strn(c->tmp, v, strlen(v)); break;
    case P_GRID_AUTO_ROWS: st->autorows = ieq(v, "auto") ? 0 : pool_strn(c->tmp, v, strlen(v)); break;
    case P_GRID_TEMPLATE: {                                   /* рядки / колонки */
        const char *q = v; int d = 0;
        while (*q && (d || *q != '/')) { if (*q == '(') d++; if (*q == ')') d--; q++; }
        if (*q && *v != '"' && *v != '\'') { st->rows = pool_strn(c->tmp, v, (size_t)(q - v)); q = skip_ws(q + 1); st->cols = pool_strn(c->tmp, q, strlen(q)); }
        break;
    }
    case P_GRID_COLS: st->cols = ieq(v, "none") ? 0 : pool_strn(c->tmp, v, strlen(v)); break;
    case P_GRID_COL: {
        const char *q = v;
        int64_t first;
        st->span = 1; st->gcol = num(v, &first) && first > 0 && first < 1000000 ? (int)(first / 1000) : 0;
        while (*q && !ks_ieqn(q, "span", 4)) q++;
        if (*q) { k = number(skip_ws(q + 4), 1); st->span = k < 1 ? 1 : k; }
        else {                                              /* "1 / -1", "2 / 4" */
            int64_t a, b;
            q = num(v, &a);
            if (q && *(q = skip_ws(q)) == '/' && num(skip_ws(q + 1), &b)) st->span = b < 0 ? 1000 : b > a ? (int)((b - a) / 1000 > 1000 ? 1000 : (b - a) / 1000) : 1;
        }
        if (st->span < 1) st->span = 1;
        break;
    }
    case P_GRID_AREAS: st->areas = ieq(v, "none") ? 0 : pool_strn(c->tmp, v, strlen(v)); break;
    case P_GRID_AREA: { int64_t x; if (!num(v, &x) && !ieq(v, "auto")) st->area = pool_strn(c->tmp, v, strlen(v)); break; }
    case P_GRID_ROW: case P_GRID_ROW_START: {
        int64_t x, y; const char *q = num(v, &x);
        st->grow1 = q && x > 0 && x < 1000000 ? (int)(x / 1000) : 0;
        if (prop == P_GRID_ROW) st->rspan = 1;
        for (r = v; *r; r++) if (ks_ieqn(r, "span", 4)) { k = number(skip_ws(r + 4), 1); st->rspan = k < 1 ? 1 : k > 50 ? 50 : k; return; }
        if (q && *(q = skip_ws(q)) == '/' && num(skip_ws(q + 1), &y) && y > x) st->rspan = (int)((y - x) / 1000 > 50 ? 50 : (y - x) / 1000);
        break;
    }
    case P_GRID_COL_START: { int64_t x; st->gcol = num(v, &x) && x > 0 && x < 1000000 ? (int)(x / 1000) : 0; break; }
    case P_FONT_STYLE: st->italic = kw(v, "italic oblique") >= 0; break;
    case P_FONT_WEIGHT: k = weight(v); if (k >= 0) st->bold = (uint8_t)k; break;
    case P_FONT: font(e, st, v, pa->fs, 0); break;
    case P_LINE_HEIGHT: st->lh = line_height(e, v, st->fs); break;
    case P_LIST: case P_LIST_TYPE: for (r = v; (r = tok(r, t, TOK, 0));) { k = list_type(t); if (k >= 0) st->list = (uint8_t)k; } break;
    case P_MARGIN: sides(e, v, st->m); break;
    case P_MARGIN_T: case P_MARGIN_R: case P_MARGIN_B: case P_MARGIN_L: set_len(e, &st->m[prop - P_MARGIN_T], v); break;
    case P_PADDING: sides(e, v, st->p); break;
    case P_PADDING_T: case P_PADDING_R: case P_PADDING_B: case P_PADDING_L: set_len(e, &st->p[prop - P_PADDING_T], v); break;
    case P_MARGIN_INLINE: case P_MARGIN_BLOCK: case P_PADDING_INLINE: case P_PADDING_BLOCK: case P_INSET_INLINE: case P_INSET_BLOCK: {
        struct len l[4], *o = prop == P_INSET_INLINE || prop == P_INSET_BLOCK ? st->pos : prop == P_MARGIN_INLINE || prop == P_MARGIN_BLOCK ? st->m : st->p;
        int in = prop == P_MARGIN_INLINE || prop == P_PADDING_INLINE || prop == P_INSET_INLINE;
        if (sides(e, v, l)) { o[in ? 3 : 0] = l[0]; o[in ? 1 : 2] = l[1]; }
        break;
    }
    case P_MASK: case P_MASK_IMAGE: case P_WMASK: case P_WMASK_IMAGE:       /* піктограма: колір фону крізь маску */
        while (*v && !ks_ieqn(v, "url(", 4) && kw(v, "none initial") < 0) v++;
        st->mask = *v ? url_of(c, v) : 0;
        break;
    case P_RADIUS: {
        struct len r4[4]; char a[TOK]; uint32_t n = 0;
        for (; *v && *v != '/' && n < TOK - 1; v++) a[n++] = *v;      /* еліптичні кути спрощуємо до круглих */
        a[n] = 0;
        if (sides(e, a, r4)) memcpy(st->rad, r4, sizeof r4);
        break;
    }
    case P_RADIUS_TL: case P_RADIUS_TR: case P_RADIUS_BR: case P_RADIUS_BL: if (tok(v, t, TOK, 0)) set_len(e, &st->rad[prop - P_RADIUS_TL], t); break;
    case P_SHADOW: case P_WSHADOW: shadows(e, st, v); break;
    case P_ANIM: case P_ANIM_NAME: case P_ANIM_FILL:
        if (prop != P_ANIM_FILL) st->anim = 0;
        for (r = v; (r = tok(r, t, TOK, 1));) {
            if (prop != P_ANIM_NAME) { if (kw(t, "forwards both") >= 0) st->afill = 1; else if (prop == P_ANIM_FILL) st->afill = 0; }
            if (prop != P_ANIM_FILL) for (const struct keyfr *q = c->kf; q; q = q->next) if (ks_eq(q->name, t)) st->anim = q->name;
        }
        break;
    case P_ASPECT: {
        int64_t a, b = 1000; const char *q = kw(v, "auto") == 0 ? skip_ws(v + 4) : v;
        if (!(q = num(q, &a)) || a <= 0) { st->ratiow = st->ratioh = 0; break; }
        q = skip_ws(q);
        if (*q == '/' && !num(skip_ws(q + 1), &b)) break;
        if (b > 0 && a < 100000000 && b < 100000000) { st->ratiow = (int)a; st->ratioh = (int)b; }
        break;
    }
    case P_OBJECT_FIT: k = kw(v, "fill contain cover none scale-down"); if (k >= 0) st->fit = (uint8_t)k; break;
    case P_OBJECT_POS: { struct len ox = st->bgx, oy = st->bgy; k = 0; for (r = v; k < 2 && (r = tok(r, t, TOK, 0));) bgpos(e, st, t, &k); st->fitx = st->bgx; st->fity = st->bgy; st->bgx = ox; st->bgy = oy; break; }
    case P_LETTER_SPACING: { struct val x; if (kw(v, "normal initial") >= 0) st->ls = 0; else if (factor(e, v, &x, 0)) st->ls = (int)(x.px * 64 / 1000 > 6400 ? 6400 : x.px * 64 / 1000 < -640 ? -640 : x.px * 64 / 1000); break; }
    case P_FONT_FAMILY: st->mono = (uint8_t)mono(v); break;
    case P_TEXT_OVERFLOW: st->ellip = kw(v, "ellipsis") == 0; break;
    case P_LINE_CLAMP: case P_LINE_CLAMP2: st->clamp = number(v, 1); break;
    case P_CONTENT: st->content = pool_strn(c->tmp, v, strlen(v)); break;
    case P_FILL: case P_STROKE: {
        struct paint *q = prop == P_FILL ? &st->fill : &st->stroke;
        if (ieq(v, "none") || ieq(v, "transparent")) q->kind = PT_NONE;
        else if (ks_ieqn(v, "url(", 4)) { while (*v && *v != '#') v++; k = 0; if (*v) v++; while (v[k] && v[k] != ')' && v[k] != '"' && v[k] != '\'') k++; q->kind = PT_URL; q->url = pool_strn(c->tmp, v, (size_t)k); }
        else if (color_or_cur(v, &col, st)) { q->kind = PT_COLOR; q->c = col; }
        break;
    }
    case P_FILL_RULE: st->evenodd = kw(v, "evenodd") == 0; break;
    case P_STROKE_CAP: k = kw(v, "butt round square"); if (k >= 0) st->cap = (uint8_t)k; break;
    case P_STROKE_JOIN: k = kw(v, "miter round bevel"); if (k >= 0) st->join = (uint8_t)k; break;
    case P_STROKE_W: { struct val x; if (factor(e, v, &x, 0) && x.px >= 0) st->strokew = (int)(x.px / 10 > 1000000 ? 1000000 : x.px / 10); break; }
    case P_FILL_OP: st->fillop = alpha(v); break;
    case P_STROKE_OP: st->strokeop = alpha(v); break;
    case P_STOP_OP: st->stopop = alpha(v); break;
    case P_STOP_COLOR: if (color_or_cur(v, &col, st)) st->stopc = col; break;
    case P_WIDTH: set_len(e, &st->w, v); break;
    case P_HEIGHT: set_len(e, &st->h, v); break;
    case P_MIN_W: set_len(e, &st->minw, v); break;
    case P_MAX_W: set_len(e, &st->maxw, v); break;
    case P_MIN_H: set_len(e, &st->minh, v); break;
    case P_MAX_H: set_len(e, &st->maxh, v); break;
    case P_OPACITY: st->opac = alpha(v); break;
    case P_POINTER: st->nohit = ieq(v, "none"); break;
    case P_VISIBILITY: k = kw(v, "visible hidden collapse"); if (k >= 0) st->hidden = k > 0; break;
    case P_OVERFLOW: case P_OVERFLOW_X: case P_OVERFLOW_Y: k = kw(v, "hidden clip") >= 0 ? 1 : kw(v, "auto scroll") >= 0 ? 2 : 0;
        if (prop != P_OVERFLOW_Y) st->clipx = k == 2;       /* прокрутки всередині сторінки немає: ширше за рамку обрізаємо, нижче - показуємо */
        st->clip = (uint8_t)k;
        break;      /* 1 - обрізати, 2 - лише окремий контекст */
    case P_POSITION: k = kw(v, "static relative absolute fixed sticky"); if (k >= 0) st->position = (uint8_t)(k == 4 ? POS_REL : k); break;
    case P_TEXT_ALIGN: k = kw(v, "left center right start end justify -webkit-center"); if (k >= 0) st->align = k == 1 || k == 6 ? AL_CENTER : k == 2 || k == 4 ? AL_RIGHT : k == 5 ? AL_JUSTIFY : AL_LEFT; break;
    case P_TEXT_DECO: case P_TEXT_DECO_LINE:
        st->underline = st->strike = 0;
        for (r = v; (r = tok(r, t, TOK, 0));) { if (kw(t, "underline") == 0) st->underline = 1; if (kw(t, "line-through") == 0) st->strike = 1; }
        break;
    case P_TEXT_TRANSFORM: k = kw(v, "none uppercase lowercase capitalize"); if (k >= 0) st->tt = (uint8_t)k; break;
    case P_TRANSFORM: transform(e, st, v); break;
    case P_VALIGN: k = kw(v, "baseline top middle bottom sub super text-top text-bottom"); if (k >= 0) st->valign = (uint8_t)(k == 6 ? VA_TOP : k == 7 ? VA_BOTTOM : k); break;
    case P_WHITE_SPACE: k = kw(v, "normal nowrap pre pre-wrap pre-line break-spaces"); if (k >= 0) st->ws = (uint8_t)(k == 5 ? WS_PREWRAP : k); break;
    case P_WORD_BREAK: case P_WORD_WRAP: case P_OVERFLOW_WRAP: st->breakw = 1; break;
    case P_Z_INDEX: { int64_t x; if (num(v, &x)) { st->z = (int)(x / 1000 > 1000000 ? 1000000 : x / 1000 < -1000000 ? -1000000 : x / 1000); st->zset = 1; } else st->z = st->zset = 0; break; }
    default: break;
    }
}

/* ================= стилі браузера за замовчуванням ================= */
static struct len plen(int v) { struct len l = { 1, v, 0 }; return l; }
static void vmargin(struct style *st, int v) { st->m[0] = st->m[2] = plen(v); }
static void ua(const struct node *n, struct style *st, const struct style *pa) {
    static const uint8_t hs[6] = { 32, 24, 19, 16, 13, 11 }, hm[6] = { 21, 20, 19, 21, 22, 25 };
    int t = n->tag, fs = pa->fs;
    st->display = D_INLINE;
    switch (t) {
    case T_html: case T_body: case T_address: case T_article: case T_aside: case T_div: case T_dl: case T_dt: case T_fieldset: case T_figcaption: case T_figure: case T_footer: case T_form:
    case T_header: case T_main: case T_nav: case T_section: case T_search: case T_details: case T_summary: case T_legend: case T_p: case T_blockquote: case T_dd: case T_hr: case T_pre: case T_xmp:
    case T_center: case T_ul: case T_ol: case T_menu: case T_dir: case T_frameset: case T_frame: case T_option: case T_optgroup: st->display = D_BLOCK; break;
    case T_head: case T_title: case T_meta: case T_link: case T_style: case T_script: case T_base: case T_template: case T_noframes: case T_iframe: case T_param: case T_source: case T_track: case T_area:
    case T_embed: case T_math: case T_audio: case T_object: st->display = D_NONE; break;
    case T_dialog: st->display = dom_attr(n, "open") ? D_BLOCK : D_NONE; break;
    case T_li: st->display = D_LIST; break;
    case T_table: st->display = D_TABLE; st->align = AL_LEFT; st->ws = WS_NORMAL; st->spacing = 2; break;
    case T_tbody: case T_thead: case T_tfoot: st->display = D_ROWGROUP; break;
    case T_tr: st->display = D_ROW; break;
    case T_td: case T_th: st->display = D_CELL; st->valign = VA_MIDDLE; for (int i = 0; i < 4; i++) st->p[i] = plen(1); break;
    case T_caption: st->display = D_CAPTION; st->align = AL_CENTER; break;
    case T_col: case T_colgroup: st->display = D_COL; break;
    case T_input: case T_button: case T_select: case T_textarea: case T_video: case T_canvas: case T_progress: st->display = D_IBLOCK; break;
    default: break;
    }
    if (t >= T_h1 && t <= T_h6) { st->display = D_BLOCK; st->fs = fs * hs[t - T_h1] / 16; st->bold = 1; vmargin(st, fs * hm[t - T_h1] / 16); }
    switch (t) {
    case T_body: for (int i = 0; i < 4; i++) st->m[i] = plen(8); break;
    case T_p: case T_dl: vmargin(st, fs); break;
    case T_ul: case T_ol: case T_menu: case T_dir: {
        int nested = 0;
        for (const struct node *q = n->parent; q; q = q->parent) if (q->tag == T_ul || q->tag == T_ol) nested = 1;
        if (!nested) vmargin(st, fs);
        st->p[3] = plen(40); st->list = t == T_ol ? LI_DECIMAL : LI_DISC;
        break;
    }
    case T_blockquote: case T_figure: vmargin(st, fs); st->m[1] = st->m[3] = plen(40); break;
    case T_dd: st->m[3] = plen(40); break;
    case T_pre: case T_xmp: vmargin(st, fs); st->ws = WS_PRE; st->mono = TF_MONO; st->fs = fs * 13 / 16; break;
    case T_code: case T_kbd: case T_samp: case T_tt: if (pa->mono != TF_MONO) { st->mono = TF_MONO; st->fs = fs * 13 / 16; } break;
    case T_center: st->align = AL_CENTER; break;
    case T_hr: vmargin(st, 8); st->bw[0] = 1; st->bs[0] = 1; st->bc[0] = 0xFFAAAAAA; st->bcset[0] = 1; break;
    case T_fieldset: for (int i = 0; i < 4; i++) { st->bw[i] = 1; st->bs[i] = 1; st->bc[i] = 0xFFAAAAAA; st->bcset[i] = 1; st->p[i] = plen(8); } vmargin(st, 4); break;
    case T_b: case T_strong: case T_th: case T_dt: case T_optgroup: st->bold = 1; if (t == T_th) st->align = AL_CENTER; break;
    case T_i: case T_em: case T_cite: case T_var: case T_dfn: st->italic = 1; break;
    case T_u: case T_ins: st->underline = 1; break;
    case T_s: case T_strike: case T_del: st->strike = 1; break;
    case T_small: st->fs = fs * 5 / 6; break;
    case T_big: st->fs = fs * 6 / 5; break;
    case T_sub: st->valign = VA_SUB; break;
    case T_sup: st->valign = VA_SUPER; break;
    case T_mark: st->bg = 0xFFFFF176; st->color = 0xFF000000; break;
    case T_a: if (dom_attr(n, "href")) { st->color = 0xFF1A4FBF; st->underline = 1; } break;
    case T_button: case T_input: case T_select: case T_textarea: {
        const char *ty = t == T_input ? dom_attr(n, "type") : 0;
        int button = t == T_button || (ty && (ieq(ty, "submit") || ieq(ty, "button") || ieq(ty, "reset")));
        st->color = 0xFF111111; st->bold = 0; st->align = button ? AL_CENTER : AL_LEFT; st->tt = 0; st->fs = 14; st->lh = 0; st->underline = 0; st->ls = 0; st->mono = 0;
        st->ws = t == T_textarea ? WS_PREWRAP : button ? WS_NORMAL : WS_PRE;
        if (ty && ieq(ty, "hidden")) { st->display = D_NONE; break; }
        if (ty && (ieq(ty, "checkbox") || ieq(ty, "radio"))) { st->m[1] = plen(4); break; }
        st->bg = button ? 0xFFE5E7EB : 0xFFFFFFFF; st->border_box = 1;
        for (int i = 0; i < 4; i++) { st->bw[i] = 1; st->bs[i] = 1; st->bc[i] = 0xFF9CA3AF; st->bcset[i] = 1; st->p[i] = plen(i & 1 ? (button ? 12 : 8) : button ? 5 : 4); st->rad[i] = plen(4); }
        break;
    }
    case T_summary: st->bold = 1; break;
    case T_dialog: st->bg = 0xFFFFFFFF; for (int i = 0; i < 4; i++) { st->bw[i] = 1; st->bs[i] = 1; st->p[i] = plen(16); } break;
    default: break;
    }
}
/* Старі атрибути оформлення: bgcolor, align, width... */
static void hints(struct css *c, const struct env *e, const struct node *n, struct style *st, const struct style *pa) {
    int t = n->tag; const char *v; uint32_t col;
    if (!t || t == T_svg || t == T_a) {                      /* атрибути оформлення SVG - найслабші правила */
        static const uint8_t pr[] = { P_COLOR, P_FILL, P_FILL_RULE, P_FILL_OP, P_STROKE, P_STROKE_W, P_STROKE_OP, P_STROKE_CAP, P_STROKE_JOIN, P_STOP_COLOR, P_STOP_OP, P_OPACITY, P_DISPLAY, P_VISIBILITY };
        for (const struct dattr *a = n->attrs; a; a = a->next) for (uint32_t i = 0; i < sizeof pr; i++) if (a->name[0] == prop_names[pr[i]][0] && ks_eq(a->name, prop_names[pr[i]]) && *a->val) apply(c, e, st, pa, pr[i], a->val);
        if (t == T_svg) for (int i = 0; i < 2; i++) if ((v = dom_attr(n, i ? "height" : "width"))) { int64_t x; const char *q = num(v, &x); if (q && !*q) *(i ? &st->h : &st->w) = (struct len){ 1, cap(x), 0 }; else set_len(e, i ? &st->h : &st->w, v); }
    }
    int img = t == T_img || t == T_video || t == T_canvas, cell = t == T_td || t == T_th, tab = t == T_table || cell || t == T_tr || t == T_tbody || t == T_thead;
    if (dom_attr(n, "hidden")) st->display = D_NONE;
    if (t == T_a || t == T_span || t == T_div || t == T_p) if (!dom_attr(n, "align")) return;
    if ((tab || t == T_body) && (v = dom_attr(n, "bgcolor"))) {
        char b[16] = "#";
        if (css_color(v, &col)) st->bg = col; else { ks_cat(b, v, sizeof b); if (css_color(b, &col)) st->bg = col; }
    }
    if ((tab || t == T_body) && (v = dom_attr(n, "background")) && *v && strlen(v) < 200) { char b[256]; ks_cpy(b, "url(\"", 256); ks_cat(b, v, 256); ks_cat(b, "\")", 256); st->bgimg = url_of(c, b); st->bgrepx = st->bgrepy = 1; }
    if ((v = dom_attr(n, t == T_body ? "text" : "color")) && (t == T_font || t == T_body) && css_color(v, &col)) st->color = col;
    if (t == T_font && (v = dom_attr(n, "size"))) {
        static const uint8_t fs[8] = { 10, 10, 13, 16, 18, 24, 32, 48 };
        int k = (*v == '+' || *v == '-' ? 3 : 0) + (*v == '-' ? -1 : 1) * number(*v == '+' || *v == '-' ? v + 1 : v, 1);
        st->fs = fs[k < 1 ? 1 : k > 7 ? 7 : k];
    }
    if ((v = dom_attr(n, "align"))) {
        int k = kw(v, "left center right middle top bottom");
        if (img) { if (k == 0) st->flt = 1; if (k == 2) st->flt = 2; if (k == 3) st->valign = VA_MIDDLE; if (k == 4) st->valign = VA_TOP; }
        else if (t == T_table) { if (k == 1) st->m[1].set = st->m[3].set = 0; if (k == 2) st->flt = 2; }
        else if (k >= 0 && k < 3) st->align = (uint8_t)k;
    }
    if ((v = dom_attr(n, "valign"))) { int k = kw(v, "baseline top middle bottom"); if (k >= 0) st->valign = (uint8_t)(k == 0 ? VA_TOP : k); }
    if (img || tab || t == T_hr || t == T_input || t == T_col) for (int i = 0; i < 2; i++) if ((v = dom_attr(n, i ? "height" : "width")) && !(t == T_input && !i && !dom_attr(n, "src"))) {
        int64_t x; const char *q = num(v, &x); struct len l = { 1, 0, 0 };
        if (!q || x < 0) continue;
        if (*q == '%') l.pct = cap(x * 100); else l.px = cap(x);
        if (i) st->h = l; else st->w = l;
    }
    if (dom_attr(n, "nowrap") && cell) st->ws = WS_NOWRAP;
    if (t == T_table) {
        if ((v = dom_attr(n, "cellspacing"))) st->spacing = (uint8_t)(number(v, 1) > 100 ? 100 : number(v, 1));
        if ((v = dom_attr(n, "border")) && (!*v || number(v, 1))) for (int i = 0; i < 4; i++) { st->bw[i] = 1; st->bs[i] = 1; st->bc[i] = 0xFF999999; st->bcset[i] = 1; }
    }
    if (cell) {
        const struct node *q = n->parent;
        while (q && q->tag != T_table) q = q->parent;
        if (q && (v = dom_attr(q, "cellpadding"))) for (int i = 0; i < 4; i++) st->p[i] = plen(number(v, 1));
        if (q && (v = dom_attr(q, "border")) && (!*v || number(v, 1))) for (int i = 0; i < 4; i++) { st->bw[i] = 1; st->bs[i] = 1; st->bc[i] = 0xFF999999; st->bcset[i] = 1; }
    }
    if (t == T_ol && (v = dom_attr(n, "type"))) st->list = *v == 'a' ? LI_ALPHA : *v == 'A' ? LI_UALPHA : *v == 'i' ? LI_ROMAN : *v == 'I' ? LI_UROMAN : LI_DECIMAL;
    (void)e;
}

/* ================= var() ================= */
static const char *var_get(const struct cvar *v, const char *name, uint32_t n) {
    for (; v; v = v->next) if (strlen(v->name) == n && !memcmp(v->name, name, n)) return v->val;
    return 0;
}
static int has_var(const char *s) { for (; *s; s++) if (*s == 'v' && ks_ieqn(s, "var(", 4)) return 1; return 0; }
static int subst(const struct cvar *vars, const char *s, const char *e, char *o, uint32_t *w, uint32_t max, int depth) {      /* 0 = змінної немає */
    if (depth > 8) return 0;
    while (s < e && *s) {
        if (*s != 'v' || !ks_ieqn(s, "var(", 4)) { if (*w + 1 >= max) return 0; o[(*w)++] = *s++; continue; }
        const char *a = skip_ws(s + 4), *q = a, *comma = 0;
        for (int d = 1; q < e && *q; q++) { if (*q == '(') d++; if (*q == ')' && !--d) break; if (*q == ',' && d == 1 && !comma) comma = q; }
        const char *ne = comma ? comma : q;
        while (ne > a && ws(ne[-1])) ne--;
        const char *v = var_get(vars, a, (uint32_t)(ne - a));
        if (v ? !subst(vars, v, v + strlen(v), o, w, max, depth + 1) : !comma || !subst(vars, comma + 1, q, o, w, max, depth + 1)) return 0;
        s = q < e && *q ? q + 1 : q;
    }
    return 1;
}

/* ================= каскад ================= */
static void apply_list(struct css *c, const struct env *e, struct style *st, const struct style *pa, const struct decl *d, int imp, int pass) {
    char b[1024];
    for (; d; d = d->next) {
        if (d->imp != imp || d->prop == P_CUSTOM) continue;
        int size = d->prop == P_FONT_SIZE || d->prop == P_FONT;
        if (pass == 0 && !size) continue;                    /* спершу розмір шрифту: від нього залежать em */
        const char *v = d->val;
        if (has_var(v)) {
            uint32_t w = 0;
            if (!subst(st->vars, v, v + strlen(v), b, &w, sizeof b, 0)) continue;
            b[w] = 0; v = skip_ws(b);
            while (w && ws(b[w - 1])) b[--w] = 0;
        }
        if (pass == 0) { if (d->prop == P_FONT) font(e, st, v, pa->fs, 1); else { int k = font_size(e, v, pa->fs); if (k >= 0) st->fs = k; } }
        else if (d->prop != P_FONT_SIZE) apply(c, e, st, pa, d->prop, v);
    }
}
static void add_vars(struct css *c, struct style *st, const struct decl *d, int imp) {
    for (; d; d = d->next) if (d->prop == P_CUSTOM && d->imp == imp) {
        struct cvar *v = pool_alloc(c->tmp, sizeof *v);
        v->name = d->name; v->val = d->val; v->next = st->vars; st->vars = v;
    }
}
static int collect(struct css *c, struct rule *r, const struct node *n, int pe, int k) {
    for (; r; r = r->next) if (k < HITS && r->pe == pe && match(r->c, n)) {
        int i = k++;
        while (i && (c->hit[i - 1]->spec > r->spec || (c->hit[i - 1]->spec == r->spec && c->hit[i - 1]->order > r->order))) { c->hit[i] = c->hit[i - 1]; i--; }
        c->hit[i] = r;
    }
    return k;
}
static void compute(struct css *c, struct node *n, const struct style *pa, struct style *st, int pe) {
    static const struct style root = { .color = 0xFF111111, .fs = 16, .list = LI_DISC, .strokew = 100, .fillop = 255, .strokeop = 255, .fill = { 0xFF000000u, PT_COLOR, 0 }, .stroke = { 0, PT_NONE, 0 } };
    struct rule **bk = c->b[pe > 0];
    static int root_fs = 16;
    if (!pa) pa = &root;
    budget = 200000;
    memset(st, 0, sizeof *st);
    st->color = pa->color; st->fs = pa->fs; st->lh = pa->lh; st->bold = pa->bold; st->italic = pa->italic; st->underline = pa->underline; st->strike = pa->strike; st->align = pa->align;
    st->ws = pa->ws; st->tt = pa->tt; st->list = pa->list; st->hidden = pa->hidden; st->nohit = pa->nohit; st->spacing = pa->spacing; st->collapse = pa->collapse; st->breakw = pa->breakw; st->vars = pa->vars; st->mono = pa->mono; st->ls = pa->ls;
    st->fill = pa->fill; st->stroke = pa->stroke; st->strokew = pa->strokew; st->evenodd = pa->evenodd; st->cap = pa->cap; st->join = pa->join; st->fillop = pa->fillop; st->strokeop = pa->strokeop;
    st->opac = st->stopop = 255; st->stopc = 0xFF000000u; st->fitx = st->fity = (struct len){ 1, 0, 5000 };
    st->shrink = 100; st->span = st->rspan = 1; st->bgrepx = st->bgrepy = 1; st->bgx = st->bgy = plen(0);
    for (int i = 0; i < 4; i++) st->m[i] = st->p[i] = plen(0);
    if (n->tag == T_html && !pe) root_fs = 16;
    struct env e = { c, pa->fs, root_fs };
    if (pe) st->display = D_INLINE; else ua(n, st, pa);
    if (!pe) hints(c, &e, n, st, pa);

    int k = collect(c, c->any[pe > 0], n, pe, 0);
    k = collect(c, bk[hash(n->name, 2166136261u + S_TAG)], n, pe, k);
    if (n->id) k = collect(c, bk[hash(n->id, 2166136261u + S_ID)], n, pe, k);
    if (n->cls) {
        uint32_t seen[32]; int ns = 0;
        for (const char *s = n->cls; *s;) {
            char w[128]; uint32_t l = 0;
            while (ws(*s)) s++;
            while (*s && !ws(*s)) { if (l < 127) w[l++] = *s; s++; }
            w[l] = 0;
            uint32_t h = hash(w, 2166136261u + S_CLASS); int dup = !l;
            for (int i = 0; i < ns; i++) if (seen[i] == h) dup = 1;       /* той самий кошик - ті самі правила */
            if (dup || ns == 32) continue;
            seen[ns++] = h;
            k = collect(c, bk[h], n, pe, k);
        }
    }
    if (pe && !k) return;
    struct decl *in = 0;
    const char *sa = pe ? 0 : dom_attr(n, "style");
    if (sa && *sa) { uint32_t l = (uint32_t)strlen(sa); char *b = pool_strn(c->tmp, sa, l + 1); in = decls(c->tmp, b, b + l); }
    for (int imp = 0; imp < 2; imp++) { for (int i = 0; i < k; i++) add_vars(c, st, c->hit[i]->d, imp); add_vars(c, st, in, imp); }
    for (int pass = 0; pass < 2; pass++) {
        for (int imp = 0; imp < 2; imp++) { for (int i = 0; i < k; i++) apply_list(c, &e, st, pa, c->hit[i]->d, imp, pass); apply_list(c, &e, st, pa, in, imp, pass); }
        e.fs = st->fs;
        if (n->tag == T_html && !pe) e.rfs = root_fs = st->fs;
    }
    if (st->anim && st->afill) for (const struct keyfr *q = c->kf; q; q = q->next) if (q->name == st->anim) { apply_list(c, &e, st, pa, q->d, 0, 1); break; }
    for (int i = 0; i < 4; i++) {
        if (!st->bs[i]) st->bw[i] = 0;
        if (!st->bcset[i]) st->bc[i] = st->color;
        if (st->p[i].set && st->p[i].px < 0) st->p[i].px = 0;
    }
    if (st->flt || st->position >= POS_ABS) {                /* випадає з рядка: стає блоком */
        if (st->display == D_INLINE || st->display == D_IBLOCK) st->display = D_BLOCK;
        if (st->display == D_IFLEX) st->display = D_FLEX;
        if (st->display == D_IGRID) st->display = D_GRID;
        if (st->display == D_ITABLE) st->display = D_TABLE;
        if (st->position >= POS_ABS) st->flt = 0;
    }
}
void css_compute(struct css *c, struct node *n, const struct style *pa, struct style *st) { compute(c, n, pa, st, 0); }
int css_pseudo(struct css *c, struct node *n, int pe, struct style *st) {
    if (!c->any[1]) { int any = 0; for (int i = 0; i < BUCKETS && !any; i++) any = c->b[1][i] != 0; if (!any) return 0; }
    compute(c, n, n->st, st, pe);
    return st->content && st->display != D_NONE && kw(st->content, "none normal initial unset") < 0;
}
