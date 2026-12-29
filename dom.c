/* DOM: вузли, атрибути і терплячий розбір HTML у дерево. Спрощення порівняно зі стандартом: неправильно
 * вкладені <b><i></b></i> просто закриваються, а текст прямо в <table> потрапляє у власну комірку. */
#include "dom.h"
#include "html.h"
#include "klib.h"
#include "mem.h"

#define DEPTH_MAX 200                    /* глибше вкладення сплющуємо: обхід дерева рекурсивний */

/* ================= імена тегів ================= */
#define X(t) #t,
static const char *const names[T_COUNT] = { "", TAGS(X) };
#undef X
static int cmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (uint8_t)*a - (uint8_t)*b; }
int dom_tag(const char *s) {
    int lo = 1, hi = T_COUNT - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2, c = cmp(s, names[m]);
        if (!c) return m;
        if (c < 0) hi = m - 1; else lo = m + 1;
    }
    return T_NONE;
}

/* ================= вузли ================= */
static struct node *node_new(struct doc *d, int type) {
    struct node *n = pool_alloc(&d->pool, sizeof *n);
    n->type = (uint8_t)type;
    n->allnext = d->all;
    if (d->all) d->all->allprev = n;
    d->all = n; d->nnodes++;
    return n;
}
struct node *dom_elem(struct doc *d, const char *name) {
    struct node *n = node_new(d, N_ELEM);
    n->tag = (uint8_t)dom_tag(name);
    n->name = n->tag ? (char *)(uintptr_t)names[n->tag] : pool_strn(&d->pool, name, strlen(name));
    return n;
}
struct node *dom_text(struct doc *d, const char *s, uint32_t len) {
    struct node *n = node_new(d, N_TEXT);
    n->name = pool_strn(&d->pool, s, len); n->len = len;
    return n;
}
struct node *dom_frag(struct doc *d) { return node_new(d, N_FRAG); }

void dom_remove(struct doc *d, struct node *n) {
    struct node *p = n->parent;
    if (!p) return;
    if (n->prev) n->prev->next = n->next; else p->first = n->next;
    if (n->next) n->next->prev = n->prev; else p->last = n->prev;
    n->parent = n->next = n->prev = 0;
    d->version++;
}
void dom_insert(struct doc *d, struct node *p, struct node *n, struct node *before) {
    if (dom_contains(n, p) || (before && before->parent != p) || before == n) return;
    if (n->type == N_FRAG) {                           /* фрагмент віддає своїх дітей */
        while (n->first) dom_insert(d, p, n->first, before);
        return;
    }
    int depth = 0;
    for (const struct node *q = p; q; q = q->parent) depth++;
    if (depth > DEPTH_MAX + 50) return;
    dom_remove(d, n);
    n->parent = p; n->next = before; n->prev = before ? before->prev : p->last;
    if (n->prev) n->prev->next = n; else p->first = n;
    if (before) before->prev = n; else p->last = n;
    d->version++;
}
void dom_clear(struct doc *d, struct node *n) { while (n->first) dom_remove(d, n->first); }
int dom_contains(const struct node *a, const struct node *n) { for (; n; n = n->parent) if (n == a) return 1; return 0; }

static void str_free(struct doc *d, char *s) { if (s) pool_free(&d->pool, s, strlen(s) + 1); }
void dom_free_tree(struct doc *d, struct node *n) {
    while (n->first) { struct node *c = n->first; dom_remove(d, c); dom_free_tree(d, c); }
    for (struct dattr *a = n->attrs, *q; a; a = q) { q = a->next; str_free(d, a->name); str_free(d, a->val); pool_free(&d->pool, a, sizeof *a); }
    if (n->type == N_TEXT || n->type == N_COMMENT) pool_free(&d->pool, n->name, n->len + 1u);
    else if (!n->tag) str_free(d, n->name);
    if (n->value) pool_free(&d->pool, n->value, n->vcap);
    if (n->st) pool_free(&d->pool, n->st, style_size);
    if (d->focus == n) d->focus = 0;
    if (n->allprev) n->allprev->allnext = n->allnext; else d->all = n->allnext;
    if (n->allnext) n->allnext->allprev = n->allprev;
    d->nnodes--;
    pool_free(&d->pool, n, sizeof *n);
}
void dom_set_text(struct doc *d, struct node *n, const char *s, uint32_t len) {
    char *t = pool_strn(&d->pool, s, len);             /* спершу копія: s може вказувати на старий текст */
    pool_free(&d->pool, n->name, n->len + 1u);
    n->name = t; n->len = len;
    d->version++;
}

/* ================= атрибути ================= */
const char *dom_attr(const struct node *n, const char *name) {
    for (const struct dattr *a = n->attrs; a; a = a->next) if (ks_eq(a->name, name)) return a->val;
    return 0;
}
static void attr_changed(struct node *n) {
    n->id = dom_attr(n, "id"); n->cls = dom_attr(n, "class");
    if (n->id && !*n->id) n->id = 0;
}
void dom_set_attr(struct doc *d, struct node *n, const char *name, const char *val) {
    struct dattr **q = &n->attrs;
    while (*q && !ks_eq((*q)->name, name)) q = &(*q)->next;
    char *v = pool_strn(&d->pool, val, strlen(val));
    if (*q) { str_free(d, (*q)->val); (*q)->val = v; }
    else {
        struct dattr *a = pool_alloc(&d->pool, sizeof *a);
        a->name = pool_strn(&d->pool, name, strlen(name)); a->val = v;
        *q = a;
    }
    attr_changed(n);
    d->version++;
}
void dom_del_attr(struct doc *d, struct node *n, const char *name) {
    for (struct dattr **q = &n->attrs; *q; q = &(*q)->next) if (ks_eq((*q)->name, name)) {
        struct dattr *a = *q;
        *q = a->next;
        str_free(d, a->name); str_free(d, a->val); pool_free(&d->pool, a, sizeof *a);
        attr_changed(n);
        d->version++;
        return;
    }
}
struct node *dom_next(const struct node *n, const struct node *root) {
    if (n->first) return n->first;
    while (n && n != root) { if (n->next) return n->next; n = n->parent; }
    return 0;
}
struct node *dom_by_id(const struct doc *d, const char *id) {
    for (struct node *n = d->root; n; n = dom_next(n, d->root)) if (n->id && ks_eq(n->id, id)) return n;
    return 0;
}
const char *dom_value(const struct node *n) {
    if (n->value) return n->value;
    const char *v = dom_attr(n, "value");
    if (n->tag == T_textarea) return n->first && n->first->type == N_TEXT ? n->first->name : "";
    return v ? v : n->tag == T_input && dom_attr(n, "type") && (ks_eq(dom_attr(n, "type"), "checkbox") || ks_eq(dom_attr(n, "type"), "radio")) ? "on" : "";
}

void dom_set_value(struct doc *d, struct node *n, const char *v) {
    uint32_t c = (uint32_t)strlen(v) + 1;
    char *t = pool_alloc(&d->pool, c);
    memcpy(t, v, c);
    if (n->value) pool_free(&d->pool, n->value, n->vcap);
    n->value = t; n->vcap = c;
    d->version++;
}

/* ================= розбір ================= */
#define AMAX 32768                                        /* найдовше значення атрибута (data:-картинки довші не беремо) */
struct hp {
    struct doc *d;
    const char *s; uint32_t n, i;
    struct node *cur, *root;             /* поточний відкритий елемент; root - межа, яку не закриваємо */
    int depth, body;                     /* body = 1: уже всередині <body> */
    char *tmp; uint32_t tcap;
};

static int is_ws(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f'; }
static int is_alpha(char c) { c = ks_lower(c); return c >= 'a' && c <= 'z'; }
static int is_void(int t) {
    switch (t) { case T_area: case T_base: case T_br: case T_col: case T_embed: case T_frame: case T_hr: case T_img: case T_input: case T_link:
    case T_meta: case T_param: case T_source: case T_track: case T_wbr: return 1; default: return 0; }
}
static int closes_p(int t) {
    switch (t) { case T_address: case T_article: case T_aside: case T_blockquote: case T_center: case T_details: case T_dialog: case T_dir: case T_div: case T_dl:
    case T_fieldset: case T_figcaption: case T_figure: case T_footer: case T_form: case T_h1: case T_h2: case T_h3: case T_h4: case T_h5: case T_h6:
    case T_header: case T_hr: case T_main: case T_menu: case T_nav: case T_ol: case T_p: case T_pre: case T_section: case T_table: case T_ul: case T_xmp:
    case T_li: case T_dd: case T_dt: case T_summary: case T_search: return 1; default: return 0; }
}
static int in_head(int t) { return t == T_title || t == T_meta || t == T_link || t == T_style || t == T_script || t == T_base; }

/* Декодувати &сутності; ділянки у tmp. Повертає довжину */
static uint32_t unescape(struct hp *h, uint32_t a, uint32_t e) {
    if (h->tcap < e - a + 8) {
        pool_free(&h->d->pool, h->tmp, h->tcap);
        h->tmp = 0; h->tcap = (e - a + 8) * 2; h->tmp = pool_alloc(&h->d->pool, h->tcap);
    }
    uint32_t w = 0;
    while (a < e) {
        uint32_t used, cp;
        if (h->s[a] == '&' && (cp = html_entity((const uint8_t *)h->s + a + 1, e - a - 1, &used))) {
            char u[4];
            uint32_t k = u8_put(u, cp);
            if (k <= used + 1) { memcpy(h->tmp + w, u, k); w += k; }
            a += used + 1;
        } else if (!h->s[a]) a++;                      /* нульовий байт обірвав би рядок */
        else h->tmp[w++] = h->s[a++];
    }
    h->tmp[w] = 0;
    return w;
}
static struct node *up(struct hp *h, int tag, const char *barrier) {      /* відкритий предок із таким тегом; barrier - теги-межі */
    for (struct node *q = h->cur; q && q != h->root; q = q->parent) {
        if (q->tag == tag) return q;
        for (const char *b = barrier; *b; b++) if ((uint8_t)*b == q->tag) return 0;
    }
    return 0;
}
static void close_to(struct hp *h, struct node *q) {      /* закрити q разом з усім, що в ньому відкрите */
    while (h->cur != q) { h->cur = h->cur->parent; h->depth--; }
    h->cur = q->parent; h->depth--;
}
static const char cell_bar[] = { T_td, T_th, T_caption, T_table, T_button, 0 };
static const char table_bar[] = { T_table, 0 };
static const char list_bar[] = { T_ul, T_ol, T_menu, T_td, T_th, T_table, 0 };
static void close_if(struct hp *h, int tag, const char *bar) { struct node *q = up(h, tag, bar); if (q) close_to(h, q); }

static struct node *open_el(struct hp *h, struct node *n, int push) {
    dom_insert(h->d, h->cur, n, 0);
    if (push && h->depth < DEPTH_MAX && n->parent) { h->cur = n; h->depth++; }
    return n;
}
static int in_table_ctx(int t) { return t == T_table || t == T_tbody || t == T_thead || t == T_tfoot; }
static void need_cell(struct hp *h) {                     /* вміст поза комірками таблиці: створити рядок і комірку */
    if (in_table_ctx(h->cur->tag)) {
        if (h->cur->tag == T_table) open_el(h, dom_elem(h->d, "tbody"), 1);
        open_el(h, dom_elem(h->d, "tr"), 1);
    }
    if (h->cur->tag == T_tr) open_el(h, dom_elem(h->d, "td"), 1);
}
static void to_body(struct hp *h) { if (!h->body) { h->body = 1; h->cur = h->d->body; h->depth = 2; } }

static void add_text(struct hp *h, uint32_t a, uint32_t e, int raw) {
    if (a >= e) return;
    if (!raw) {
        int ws = 1;
        for (uint32_t k = a; k < e && ws; k++) if (!is_ws(h->s[k])) ws = 0;
        if (!h->body && ws) return;
        to_body(h);
        int t = h->cur->tag;
        if (in_table_ctx(t) || t == T_tr) { if (ws) return; need_cell(h); }
    }
    uint32_t n = unescape(h, a, e);
    if (n) dom_insert(h->d, h->cur, dom_text(h->d, h->tmp, n), 0);
}
/* Вміст, що не розбирається: до </name. Повертає початок закривного тега */
static uint32_t raw_end(const struct hp *h, uint32_t i, const char *name) {
    uint32_t k = (uint32_t)strlen(name);
    for (; i + 2 + k <= h->n; i++) if (h->s[i] == '<' && h->s[i + 1] == '/' && ks_ieqn(h->s + i + 2, name, k) && (i + 2 + k == h->n || !is_alpha(h->s[i + 2 + k]))) return i;
    return h->n;
}
static void copy_attrs(struct doc *d, struct node *to, struct node *from) {      /* повторний <html>/<body>: лише нові атрибути */
    for (struct dattr *a = from->attrs; a; a = a->next) if (!dom_attr(to, a->name)) dom_set_attr(d, to, a->name, a->val);
}

static void parse_attrs(struct hp *h, struct node *n, int *self) {      /* від поточної позиції до '>' включно */
    const char *s = h->s;
    char name[64];
    struct dattr **tail = &n->attrs;
    *self = 0;
    while (h->i < h->n && s[h->i] != '>') {
        if (is_ws(s[h->i])) { h->i++; continue; }
        if (s[h->i] == '/') { *self = h->i + 1 < h->n && s[h->i + 1] == '>'; h->i++; continue; }
        uint32_t k = 0, a, e;
        do { if (k < sizeof name - 1) name[k++] = ks_lower(s[h->i]); h->i++; } while (h->i < h->n && !is_ws(s[h->i]) && s[h->i] != '=' && s[h->i] != '>' && s[h->i] != '/');
        name[k] = 0;
        while (h->i < h->n && is_ws(s[h->i])) h->i++;
        a = e = h->i;
        if (h->i < h->n && s[h->i] == '=') {
            h->i++;
            while (h->i < h->n && is_ws(s[h->i])) h->i++;
            char q = h->i < h->n && (s[h->i] == '"' || s[h->i] == '\'') ? s[h->i++] : 0;
            a = h->i;
            while (h->i < h->n && (q ? s[h->i] != q : !is_ws(s[h->i]) && s[h->i] != '>')) h->i++;
            e = h->i;
            if (q && h->i < h->n) h->i++;
        }
        int dup = !name[0];
        for (const struct dattr *x = n->attrs; x && !dup; x = x->next) dup = ks_eq(x->name, name);
        if (dup) continue;
        uint32_t len = e - a <= AMAX ? unescape(h, a, e) : 0;
        struct dattr *x = pool_alloc(&h->d->pool, sizeof *x);
        x->name = pool_strn(&h->d->pool, name, k);
        x->val = len ? pool_strn(&h->d->pool, h->tmp, len) : pool_strn(&h->d->pool, "", 0);
        *tail = x; tail = &x->next;
    }
    if (h->i < h->n) h->i++;
    attr_changed(n);
}

static void start_tag(struct hp *h, const char *name) {
    struct doc *d = h->d;
    struct node *n = dom_elem(d, name);
    int t = n->tag, self;
    parse_attrs(h, n, &self);
    if (t == T_html || t == T_body || t == T_head) {
        if (t == T_html) copy_attrs(d, d->html, n);
        if (t == T_body) { copy_attrs(d, d->body, n); to_body(h); }
        dom_free_tree(d, n);
        return;
    }
    if (!h->body) {
        if (in_head(t) || (t == T_noscript && d->scripting)) h->cur = d->head;
        else to_body(h);
    }
    int ct = h->cur->tag;
    if (closes_p(t)) close_if(h, T_p, cell_bar);
    switch (t) {
    case T_li: close_if(h, T_li, list_bar); break;
    case T_dd: case T_dt: { static const char bar[] = { T_dl, T_td, T_th, T_table, 0 }; close_if(h, T_dd, bar); close_if(h, T_dt, bar); break; }
    case T_option: case T_optgroup: if (ct == T_option) close_to(h, h->cur); if (t == T_optgroup && h->cur->tag == T_optgroup) close_to(h, h->cur); break;
    case T_a: close_if(h, T_a, cell_bar); break;
    case T_button: close_if(h, T_button, table_bar); break;
    case T_h1: case T_h2: case T_h3: case T_h4: case T_h5: case T_h6: if (h->cur->tag >= T_h1 && h->cur->tag <= T_h6) close_to(h, h->cur); break;
    case T_tr: close_if(h, T_tr, table_bar); if (h->cur->tag == T_table) open_el(h, dom_elem(d, "tbody"), 1); break;
    case T_td: case T_th:
        close_if(h, T_td, table_bar); close_if(h, T_th, table_bar);
        if (in_table_ctx(h->cur->tag)) { if (h->cur->tag == T_table) open_el(h, dom_elem(d, "tbody"), 1); open_el(h, dom_elem(d, "tr"), 1); }
        break;
    case T_tbody: case T_thead: case T_tfoot: case T_caption: case T_colgroup: {
        struct node *tb = up(h, T_table, "");
        if (tb) while (h->cur != tb) close_to(h, h->cur);
        break;
    }
    case T_col: case T_script: case T_style: case T_template: break;
    case T_form: if (in_table_ctx(ct) || ct == T_tr) { open_el(h, n, 0); return; } break;        /* <table><form>: форма не розриває таблицю */
    case T_input: { const char *ty = dom_attr(n, "type"); if ((in_table_ctx(ct) || ct == T_tr) && ty && ks_ieqn(ty, "hidden", 6)) { open_el(h, n, 0); return; } need_cell(h); break; }
    default: need_cell(h);
    }
    int raw = t == T_script || t == T_style || t == T_xmp || t == T_iframe || t == T_noframes || (t == T_noscript && d->scripting), rc = t == T_textarea || t == T_title;
    if (self && !raw && !rc && !t) for (const struct node *q = h->cur; q; q = q->parent) if (q->tag == T_svg || q->tag == T_math) { open_el(h, n, 0); return; }
    if (raw || rc) {
        open_el(h, n, 0);
        uint32_t a = h->i, e = raw_end(h, a, name);
        if (t == T_textarea && a < e && h->s[a] == '\n') a++;
        if (a < e && n->parent) {
            struct node *c = h->cur;
            h->cur = n;
            if (raw) dom_insert(d, n, dom_text(d, h->s + a, e - a), 0); else add_text(h, a, e, 1);
            h->cur = c;
        }
        h->i = e;
        while (h->i < h->n && h->s[h->i] != '>') h->i++;
        if (h->i < h->n) h->i++;
        return;
    }
    open_el(h, n, !is_void(t) && !(self && t == T_svg));
    if (t == T_pre && h->i < h->n && h->s[h->i] == '\r') h->i++;
    if (t == T_pre && h->i < h->n && h->s[h->i] == '\n') h->i++;
}
static void end_tag(struct hp *h, const char *name) {
    int t = dom_tag(name);
    if (t == T_html || t == T_body || t == T_head || !h->body) return;
    if (t == T_br) { need_cell(h); open_el(h, dom_elem(h->d, "br"), 0); return; }
    int tab = t == T_table || t == T_tbody || t == T_thead || t == T_tfoot || t == T_tr || t == T_td || t == T_th || t == T_caption;
    for (struct node *q = h->cur; q && q != h->root; q = q->parent) {
        if (t ? q->tag == t : ks_eq(q->name, name)) { close_to(h, q); return; }
        if (!tab && (q->tag == T_td || q->tag == T_th || q->tag == T_caption)) return;
        if (tab && t != T_table && q->tag == T_table) return;
        if (t >= T_h1 && t <= T_h6 && q->tag >= T_h1 && q->tag <= T_h6) { close_to(h, q); return; }     /* <h2>...</h3> */
    }
}
static void run(struct hp *h) {
    const char *s = h->s;
    while (h->i < h->n) {
        uint32_t a = h->i;
        while (h->i < h->n) {                          /* текст до початку справжнього тега */
            if (s[h->i] == '<' && h->i + 1 < h->n) { char c = s[h->i + 1]; if (is_alpha(c) || c == '/' || c == '!' || c == '?') break; }
            h->i++;
        }
        add_text(h, a, h->i, 0);
        if (h->i >= h->n) break;
        h->i++;
        if (s[h->i] == '!' && h->i + 2 < h->n && s[h->i + 1] == '-' && s[h->i + 2] == '-') {
            h->i += 3;
            if (h->i < h->n && s[h->i] == '>') { h->i++; continue; }
            while (h->i < h->n && !(s[h->i] == '-' && h->i + 2 < h->n && s[h->i + 1] == '-' && s[h->i + 2] == '>')) h->i++;
            h->i = h->i + 3 < h->n ? h->i + 3 : h->n;
            continue;
        }
        int close = s[h->i] == '/';
        if (close) h->i++;
        if (h->i >= h->n || !is_alpha(s[h->i])) {       /* <!DOCTYPE>, <?xml?>, </3> */
            while (h->i < h->n && s[h->i] != '>') h->i++;
            if (h->i < h->n) h->i++;
            continue;
        }
        char name[40]; uint32_t k = 0;
        while (h->i < h->n && !is_ws(s[h->i]) && s[h->i] != '>' && s[h->i] != '/') { if (k < sizeof name - 1) name[k++] = ks_lower(s[h->i]); h->i++; }
        name[k] = 0;
        if (!close) { start_tag(h, name); continue; }
        while (h->i < h->n && s[h->i] != '>') h->i++;
        if (h->i < h->n) h->i++;
        end_tag(h, name);
    }
    pool_free(&h->d->pool, h->tmp, h->tcap);
}

int dom_init(struct doc *d, size_t limit, trap_t *trap) {      /* викликати, коли trap уже встановлено */
    memset(d, 0, sizeof *d);
    pool_init(&d->pool, limit, trap);
    return 0;
}
static void skeleton(struct doc *d) {
    d->root = node_new(d, N_DOC); d->root->name = (char *)(uintptr_t)"#document";
    d->html = dom_elem(d, "html"); d->head = dom_elem(d, "head"); d->body = dom_elem(d, "body");
    dom_insert(d, d->root, d->html, 0); dom_insert(d, d->html, d->head, 0); dom_insert(d, d->html, d->body, 0);
}
void dom_parse(struct doc *d, const char *s, uint32_t n) {
    struct hp h;
    skeleton(d);
    memset(&h, 0, sizeof h);
    h.d = d; h.s = s; h.n = n; h.cur = d->head; h.root = d->body;
    run(&h);
}
void dom_parse_into(struct doc *d, struct node *parent, const char *s, uint32_t n) {
    struct hp h;
    memset(&h, 0, sizeof h);
    h.d = d; h.s = s; h.n = n; h.cur = h.root = parent; h.body = 1;
    for (const struct node *q = parent; q; q = q->parent) h.depth++;
    run(&h);
}
void dom_destroy(struct doc *d) { pool_destroy(&d->pool); d->root = d->html = d->head = d->body = d->all = 0; }

/* ================= назад у текст ================= */
void sb_add(struct sbuf *b, const char *s, uint32_t n) {
    if (b->n + n + 1 > b->cap) {
        uint32_t c = b->cap ? b->cap : 256;
        while (c < b->n + n + 1) c *= 2;
        char *p = b->oom || c > 32u * 1024 * 1024 ? 0 : kmalloc(c);
        if (!p) { b->oom = 1; return; }
        if (b->p) { memcpy(p, b->p, b->n); kfree(b->p); }
        b->p = p; b->cap = c;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n; b->p[b->n] = 0;
}
void sb_str(struct sbuf *b, const char *s) { sb_add(b, s, (uint32_t)strlen(s)); }
void dom_text_of(const struct node *n, struct sbuf *b) {
    if (n->type == N_TEXT) { sb_add(b, n->name, n->len); return; }
    for (const struct node *c = n->first; c; c = c->next) dom_text_of(c, b);
}
static void esc(struct sbuf *b, const char *s, uint32_t n, int attr) {
    for (uint32_t i = 0; i < n; i++) {
        if (s[i] == '&') sb_str(b, "&amp;");
        else if (s[i] == '<' && !attr) sb_str(b, "&lt;");
        else if (s[i] == '>' && !attr) sb_str(b, "&gt;");
        else if (s[i] == '"' && attr) sb_str(b, "&quot;");
        else sb_add(b, s + i, 1);
    }
}
void dom_html_of(const struct node *n, struct sbuf *b, int outer) {
    if (n->type == N_TEXT) {
        int raw = n->parent && (n->parent->tag == T_script || n->parent->tag == T_style);
        if (raw) sb_add(b, n->name, n->len); else esc(b, n->name, n->len, 0);
        return;
    }
    int el = outer && n->type == N_ELEM;
    if (el) {
        sb_str(b, "<"); sb_str(b, n->name);
        for (const struct dattr *a = n->attrs; a; a = a->next) { sb_str(b, " "); sb_str(b, a->name); sb_str(b, "=\""); esc(b, a->val, (uint32_t)strlen(a->val), 1); sb_str(b, "\""); }
        sb_str(b, ">");
        if (is_void(n->tag)) return;
    }
    for (const struct node *c = n->first; c; c = c->next) dom_html_of(c, b, 1);
    if (el) { sb_str(b, "</"); sb_str(b, n->name); sb_str(b, ">"); }
}
