/* JavaScript <-> сторінка: обгортки вузлів і елементарні операції з деревом. Класи Node, Element, document, події
 * та все інше збудовано з них у jslib.js. Тут же - вхід у рушій: створення, запуск скриптів, події, таймери. */
#include "jsint.h"
#include "dom.h"
#include "css.h"
#include "html.h"

#define ARG(i) ((i) < argc ? argv[i] : UNDEF)

/* Порядок важливий там, де виділення пам'яті може запустити збирача: від'єднаний вузол без обгортки він звільнить,
 * тому спершу створюємо обгортку, а вже потім вузол. */
static struct jobj *shell(struct js *j) { return obj_new(j, C_NODE, j->node_p); }
static jv bind(struct js *j, struct jobj *o, struct node *n) {
    struct jobj *p = n->type == N_TEXT ? j->np[1] : n->type == N_DOC ? j->np[2] : n->type == N_FRAG ? j->np[3] : j->np[0];
    o->proto = p ? p : j->node_p;
    o->u.node = n; n->js = o;
    return jobjv(o);
}
jv node_wrap(struct js *j, struct node *n) {
    if (!n) return JNULL;
    if (n->js) return jobjv(n->js);
    return bind(j, shell(j), n);                             /* n приєднаний до дерева або досяжний через обгортку сусіда */
}
static struct node *node_of(jv v) { return v.t == V_OBJ && v.v.o->g.cls == C_NODE ? v.v.o->u.node : 0; }

static struct node *clone(struct doc *d, const struct node *n, int deep, int depth) {
    struct node *c = n->type == N_TEXT ? dom_text(d, n->name, n->len) : n->type == N_ELEM ? dom_elem(d, n->name) : dom_frag(d);
    struct dattr **t = &c->attrs;
    for (const struct dattr *a = n->attrs; a; a = a->next) {
        struct dattr *b = pool_alloc(&d->pool, sizeof *b);
        b->name = pool_strn(&d->pool, a->name, strlen(a->name)); b->val = pool_strn(&d->pool, a->val, strlen(a->val));
        *t = b; t = &b->next;
    }
    c->id = dom_attr(c, "id"); c->cls = dom_attr(c, "class");
    if (deep && depth < 250) for (const struct node *q = n->first; q; q = q->next) dom_insert(d, c, clone(d, q, 1, depth + 1), 0);
    return c;
}
struct selc { struct selc *next; char *s; struct sel *sel; };
static struct sel *selector(struct js *j, const char *s) {   /* розібрані селектори запам'ятовуємо */
    uint32_t h = 5381;
    for (const char *c = s; *c; c++) h = h * 33 + (uint8_t)*c;
    struct selc **b = &j->sels[h % 64];
    for (struct selc *q = *b; q; q = q->next) if (ks_eq(q->s, s)) return q->sel;
    struct selc *q = pool_alloc(&j->pool, sizeof *q);
    q->s = pool_strn(&j->pool, s, strlen(s)); q->sel = css_sel(&j->pool, s);
    q->next = *b; *b = q;
    return q->sel;
}
static const char *str_arg(struct js *j, jv v) { struct jstr *s = to_str(j, v); return str_c(j, s); }
static jv sbuf_str(struct js *j, struct sbuf *b) { jv v = jstrv(str_new(j, b->p ? b->p : "", b->n)); kfree(b->p); return v; }

enum { D_ROOT, D_TYPE, D_NAME, D_PARENT, D_FIRST, D_LAST, D_NEXT, D_PREV, D_KIDS, D_ELEMS, D_TEXT, D_SETTEXT, D_HTML, D_OUTER, D_SETHTML, D_FRAG, D_ATTR, D_SETATTR, D_DELATTR, D_ATTRS,
    D_CREATE, D_CTEXT, D_CFRAG, D_INSERT, D_REMOVE, D_CLONE, D_QUERY, D_QUERYALL, D_MATCHES, D_BYID, D_BYTAG, D_VALUE, D_SETVALUE, D_CHECKED, D_SETCHECKED, D_CONTAINS, D_COMPUTED, D_CMD, D_INFO, D_PROTOS, D_COLOR };

static jv dom_op(struct js *j, jv self, int argc, jv *argv, int op) {
    struct doc *d = j->d;
    struct node *n = node_of(ARG(0)), *m = node_of(ARG(1)), *r;
    (void)self;
    if (!n && op > D_ROOT && op != D_FRAG && op != D_CREATE && op != D_CTEXT && op != D_CFRAG && op != D_BYID && op < D_CMD) return op == D_CONTAINS ? jbool(0) : throw_err(j, ERR_TYPE, "Illegal invocation: not a node", 0);
    switch (op) {
    case D_ROOT: return node_wrap(j, d->root);
    case D_TYPE: return jnum(n->type);
    case D_NAME: return jstrv(n->type == N_ELEM ? intern(j, str_z(j, n->name)) : str_z(j, n->type == N_TEXT ? "#text" : n->type == N_DOC ? "#document" : "#document-fragment"));
    case D_PARENT: return node_wrap(j, n->parent);
    case D_FIRST: return node_wrap(j, n->first);
    case D_LAST: return node_wrap(j, n->last);
    case D_NEXT: return node_wrap(j, n->next);
    case D_PREV: return node_wrap(j, n->prev);
    case D_KIDS: case D_ELEMS: { struct jobj *a = arr_new(j, 8); for (r = n->first; r; r = r->next) if (op == D_KIDS || r->type == N_ELEM) arr_push(j, a, node_wrap(j, r)); return jobjv(a); }
    case D_TEXT: { struct sbuf b = { 0, 0, 0, 0 }; dom_text_of(n, &b); return sbuf_str(j, &b); }
    case D_SETTEXT: {
        struct jstr *s = to_str(j, ARG(1)); if (j->thrown) return UNDEF;
        const char *t = str_c(j, s);
        if (n->type == N_TEXT) { dom_set_text(d, n, t, s->len); return UNDEF; }
        dom_clear(d, n);
        if (s->len) dom_insert(d, n, dom_text(d, t, s->len), 0);
        return UNDEF;
    }
    case D_HTML: case D_OUTER: { struct sbuf b = { 0, 0, 0, 0 }; dom_html_of(n, &b, op == D_OUTER); return sbuf_str(j, &b); }
    case D_SETHTML: { struct jstr *s = to_str(j, ARG(1)); if (j->thrown) return UNDEF; const char *t = str_c(j, s); dom_clear(d, n); dom_parse_into(d, n, t, s->len); return UNDEF; }
    case D_FRAG: {                                           /* HTML -> фрагмент; другий аргумент - ім'я тега-контексту */
        struct jstr *s = to_str(j, ARG(0)); const char *t = str_c(j, s), *cx = ARG(1).t == V_STR ? str_arg(j, argv[1]) : "div";
        struct jobj *o = shell(j);
        struct node *f = dom_frag(d), *c = dom_elem(d, cx);
        jv v = bind(j, o, f);
        dom_parse_into(d, c, t, s->len);
        while (c->first) dom_insert(d, f, c->first, 0);
        dom_free_tree(d, c);
        return v;
    }
    case D_ATTR: { const char *v = dom_attr(n, str_arg(j, ARG(1))); return v ? jstrv(str_z(j, v)) : JNULL; }
    case D_SETATTR: { struct jstr *k = to_str(j, ARG(1)), *v = to_str(j, ARG(2)); if (!j->thrown && k->len && n->type == N_ELEM) { const char *o = dom_attr(n, str_c(j, k)); if (!o || !ks_eq(o, str_c(j, v))) dom_set_attr(d, n, str_c(j, k), str_c(j, v)); } return UNDEF; }
    case D_DELATTR: dom_del_attr(d, n, str_arg(j, ARG(1))); return UNDEF;
    case D_ATTRS: { struct jobj *a = arr_new(j, 4); for (const struct dattr *q = n->attrs; q; q = q->next) arr_push(j, a, jstrv(str_z(j, q->name))); return jobjv(a); }
    case D_CREATE: {
        struct jstr *s = to_str(j, ARG(0)); if (j->thrown) return UNDEF;
        const char *t = str_c(j, s);
        if (!(((t[0] | 32) >= 'a' && (t[0] | 32) <= 'z') || t[0] == '_' || t[0] == ':') || s->len > 60) return throw_err(j, ERR_ERROR, "The tag name provided ('%s') is not a valid name", t);
        char b[64]; for (uint32_t i = 0; i <= s->len; i++) { b[i] = ks_lower(t[i]); if (b[i] == ' ' || b[i] == '>' || b[i] == '<') return throw_err(j, ERR_ERROR, "The tag name provided ('%s') is not a valid name", t); }
        struct jobj *o = shell(j);
        return bind(j, o, dom_elem(d, b));
    }
    case D_CTEXT: { struct jstr *s = to_str(j, ARG(0)); if (j->thrown) return UNDEF; const char *t = str_c(j, s); struct jobj *o = shell(j); return bind(j, o, dom_text(d, t, s->len)); }
    case D_CFRAG: { struct jobj *o = shell(j); return bind(j, o, dom_frag(d)); }
    case D_INSERT: {
        struct node *b = node_of(ARG(2));
        if (!m) return throw_err(j, ERR_TYPE, "Parameter 1 is not of type 'Node'", 0);
        if (dom_contains(m, n) || n->type == N_TEXT || m->type == N_DOC) return throw_err(j, ERR_ERROR, "The new child element contains the parent", 0);
        if (b && b->parent != n) return throw_err(j, ERR_ERROR, "The reference node is not a child of this node", 0);
        if (b == m) b = m->next;
        dom_insert(d, n, m, b);
        return argv[1];
    }
    case D_REMOVE: if (n->type != N_DOC) dom_remove(d, n); return UNDEF;
    case D_CLONE: { struct jobj *o = shell(j); return bind(j, o, clone(d, n, truthy(ARG(1)), 0)); }
    case D_QUERY: case D_QUERYALL: case D_MATCHES: {
        const char *s = str_arg(j, ARG(1));
        struct sel *l = j->thrown ? 0 : selector(j, s);
        if (!l) return j->thrown ? UNDEF : throw_err(j, ERR_SYNTAX, "'%s' is not a valid selector", s);
        if (op == D_MATCHES) return jbool(css_match(l, n));
        struct jobj *a = op == D_QUERYALL ? arr_new(j, 8) : 0;
        for (r = dom_next(n, n); r; r = dom_next(r, n)) if (r->type == N_ELEM && css_match(l, r)) { if (!a) return node_wrap(j, r); arr_push(j, a, node_wrap(j, r)); }
        return a ? jobjv(a) : JNULL;
    }
    case D_BYID: { return node_wrap(j, dom_by_id(d, str_arg(j, ARG(0)))); }
    case D_BYTAG: {
        const char *s = str_arg(j, ARG(1)); char b[48]; uint32_t i = 0;
        for (; s[i] && i < 47; i++) b[i] = ks_lower(s[i]);
        b[i] = 0;
        struct jobj *a = arr_new(j, 8); int all = b[0] == '*';
        for (r = dom_next(n, n); r; r = dom_next(r, n)) if (r->type == N_ELEM && (all || ks_eq(r->name, b))) arr_push(j, a, node_wrap(j, r));
        return jobjv(a);
    }
    case D_VALUE:
        if (n->tag == T_select) {
            struct node *f = 0;
            for (r = n->first; r; r = dom_next(r, n)) if (r->tag == T_option) { if (!f) f = r; if (dom_attr(r, "selected")) { f = r; break; } }
            if (!f) return jstrv(j->k_empty);
            n = f;
        }
        if (n->tag == T_option && !dom_attr(n, "value")) { struct sbuf b = { 0, 0, 0, 0 }; dom_text_of(n, &b); return sbuf_str(j, &b); }
        return jstrv(str_z(j, dom_value(n)));
    case D_SETVALUE: { struct jstr *s = to_str(j, ARG(1)); if (!j->thrown) dom_set_value(d, n, str_c(j, s)); return UNDEF; }
    case D_CHECKED: return jbool(n->touched ? n->checked : dom_attr(n, "checked") != 0);
    case D_SETCHECKED: n->touched = 1; n->checked = (uint8_t)truthy(ARG(1)); d->version++; return UNDEF;
    case D_CONTAINS: return jbool(m && dom_contains(n, m));
    case D_COMPUTED: {
        const char *s = str_arg(j, ARG(1)); const struct style *st; char b[64]; b[0] = 0;
        int none[4];
        j->h.cmd(j->h.u, "style", "", n, none);
        st = n->st;
        static const char *const disp[] = { "none", "inline", "block", "inline-block", "list-item", "flex", "inline-flex", "grid", "inline-grid", "table", "inline-table", "table-row-group", "table-row", "table-cell", "table-caption", "table-column", "contents" };
        static const char *const pos[] = { "static", "relative", "absolute", "fixed" };
        if (!st || !dom_contains(d->root, n)) return jstrv(j->k_empty);
        if (ks_eq(s, "display")) ks_cpy(b, disp[st->display], sizeof b);
        else if (ks_eq(s, "visibility")) ks_cpy(b, st->hidden ? "hidden" : "visible", sizeof b);
        else if (ks_eq(s, "position")) ks_cpy(b, pos[st->position & 3], sizeof b);
        else if (ks_eq(s, "font-weight")) ks_cpy(b, st->bold ? "700" : "400", sizeof b);
        else if (ks_eq(s, "float")) ks_cpy(b, st->flt == 1 ? "left" : st->flt == 2 ? "right" : "none", sizeof b);
        else if (ks_eq(s, "font-size")) { ks_catu(b, (uint32_t)st->fs, sizeof b); ks_cat(b, "px", sizeof b); }
        else if (ks_eq(s, "color") || ks_eq(s, "background-color")) {
            uint32_t c = s[0] == 'c' ? st->color : st->bg;
            ks_cpy(b, c >> 24 == 255 ? "rgb(" : "rgba(", sizeof b); ks_catu(b, (c >> 16) & 255, sizeof b); ks_cat(b, ", ", sizeof b); ks_catu(b, (c >> 8) & 255, sizeof b); ks_cat(b, ", ", sizeof b); ks_catu(b, c & 255, sizeof b);
            if (c >> 24 != 255) { ks_cat(b, ", ", sizeof b); ks_cat(b, c >> 24 ? "0.5" : "0", sizeof b); }
            ks_cat(b, ")", sizeof b);
        } else if (ks_ieqn(s, "margin-", 7) || ks_ieqn(s, "padding-", 8)) {
            const struct len *l = s[0] == 'm' ? st->m : st->p; const char *q = s + (s[0] == 'm' ? 7 : 8);
            int i = q[0] == 't' ? 0 : q[0] == 'r' ? 1 : q[0] == 'b' ? 2 : 3;
            if (l[i].px < 0) ks_cat(b, "-", sizeof b);
            ks_catu(b, (uint32_t)(l[i].px < 0 ? -l[i].px : l[i].px), sizeof b); ks_cat(b, "px", sizeof b);
        } else if (ks_ieqn(s, "--", 2)) { for (const struct cvar *v = st->vars; v; v = v->next) if (ks_eq(v->name, s)) return jstrv(str_z(j, v->val)); }
        return jstrv(str_z(j, b));
    }
    case D_CMD: {                                            /* cmd(ім'я, рядок, вузол) -> число або масив із чотирьох */
        int out[4] = { 0, 0, 0, 0 };
        struct jstr *a = to_str(j, ARG(0)), *b = is_nullish(ARG(1)) ? j->k_empty : to_str(j, argv[1]);
        if (j->thrown) return UNDEF;
        int k = j->h.cmd(j->h.u, str_c(j, a), str_c(j, b), node_of(ARG(2)), out);
        if (k < 2) return k ? jnum(out[0]) : UNDEF;
        struct jobj *l = arr_new(j, 4);
        for (int i = 0; i < k && i < 4; i++) arr_push(j, l, jnum(out[i]));
        return jobjv(l);
    }
    case D_INFO: { const char *s = j->h.info(j->h.u, str_arg(j, ARG(0))); return s ? jstrv(str_z(j, s)) : UNDEF; }
    case D_PROTOS: for (int i = 0; i < 4; i++) j->np[i] = ARG(i).t == V_OBJ ? argv[i].v.o : 0; return UNDEF;
    case D_COLOR: { uint32_t c; return css_color(str_arg(j, ARG(0)), &c) ? jnum(c) : JNULL; }
    default: return UNDEF;
    }
}
void dom_init_js(struct js *j) {
    static const char *const nm[] = { "root", "type", "tag", "parent", "first", "last", "next", "prev", "kids", "elems", "text", "setText", "html", "outer", "setHtml", "frag", "attr", "setAttr", "delAttr", "attrs",
        "create", "ctext", "cfrag", "insert", "remove", "clone", "query", "queryAll", "matches", "byId", "byTag", "value", "setValue", "checked", "setChecked", "contains", "computed", "cmd", "info", "protos", "color" };
    for (uint32_t i = 0; i < sizeof nm / sizeof nm[0]; i++) def_fn(j, j->priv, nm[i], dom_op, (int)i, 2);
}

/* ================= вхід у рушій ================= */
static void report(struct js *j) {                           /* неспіймана помилка -> журнал сторінки */
    if (!j->thrown) return;
    jv e = j->exc; char b[900];
    int fatal = j->fatal; uint32_t line = j->line;
    j->thrown = 0; j->exc = UNDEF; j->fatal = 0; j->fuel = 20000;
    b[0] = 0;
    if (!fatal || e.t == V_OBJ) {
        ks_cat(b, "Uncaught ", sizeof b);
        struct jstr *s = to_str(j, e);
        if (!j->thrown) ks_cat(b, str_c(j, s), 400);
        if (is_cls(e, C_ERROR) && !j->thrown) { jv st = get_k(j, e, j->k_stack); if (st.t == V_STR) { ks_cat(b, " (", sizeof b); ks_cat(b, str_c(j, st.v.s), sizeof b - 2); ks_cat(b, ")", sizeof b); } }
        else { ks_cat(b, " (line ", sizeof b); ks_catu(b, line, sizeof b); ks_cat(b, ")", sizeof b); }
    }
    j->thrown = 0; j->exc = UNDEF; j->fatal = fatal;
    j->h.log(j->h.u, 2, b);
}
static jv priv_call(struct js *j, const char *name, int argc, jv *argv) { return call(j, get_k(j, jobjv(j->priv), atom(j, name)), UNDEF, argc, argv); }

struct job { int kind; const char *a, *b; uint32_t n; struct node *node; int x, y, *out; const char *res; };
static void work(struct js *j, struct job *w) {
    jv v[6];
    switch (w->kind) {
    case 0: lib_init(j); break;
    case 1: run_program(j, w->a, w->n, w->b); break;
    case 2:
        v[0] = w->node ? node_wrap(j, w->node) : JNULL; v[1] = jstrv(str_z(j, w->a)); v[2] = jstrv(str_z(j, w->b ? w->b : "")); v[3] = jnum(w->x); v[4] = jnum(w->y);
        v[0] = priv_call(j, "dispatch", 5, v);
        if (!j->thrown && w->out) *w->out = truthy(v[0]);
        break;
    case 3: v[0] = priv_call(j, "timers", 0, 0); *w->out = j->thrown || v[0].t != V_NUM ? -1 : v[0].v.n > 1e9 ? 1000000000 : (int)v[0].v.n; break;
    case 4: v[0] = jnum(w->x); v[1] = jnum(w->y); v[2] = jstrv(str_new(j, w->a, w->n)); v[3] = jstrv(str_z(j, w->b)); priv_call(j, "reply", 4, v); break;
    case 5: v[0] = run_program(j, w->a, w->n, "test"); if (!j->thrown) { struct jstr *s = to_str(j, v[0]); if (!j->thrown) w->res = pool_strn(&j->pool, str_c(j, s), s->len); } break;      /* копія: рядок може прибрати збирач */
    default: break;
    }
}
__attribute__((noinline)) static void enter(struct js *j, struct job *w) {
    trap_t *dt = j->d->pool.trap;
    if (j->dead) return;
    j->stack_hi = (uintptr_t)__builtin_frame_address(0) + 16;
    if (trap_set(j->trap)) {                                 /* пам'ять скінчилась: скрипти сторінки більше не працюють */
        j->dead = 1; j->co = 0; j->d->pool.trap = dt;
        j->h.log(j->h.u, 2, "Out of memory: scripts on this page are stopped");
        return;
    }
    j->d->pool.trap = &j->trap;
    j->fr = 0; j->thrown = j->fatal = 0; j->fuel = 2000; j->exc = UNDEF; j->label = 0;
    work(j, w);
    if (w->kind == 5 && j->thrown) { jv e = j->exc; j->thrown = 0; struct jstr *s = str_cat(j, str_z(j, "!"), to_str(j, e)); w->res = pool_strn(&j->pool, str_c(j, s), s->len); }
    int fatal = j->fatal;
    report(j);
    if (!fatal && w->kind) { priv_call(j, "drain", 0, 0); fatal |= j->fatal; report(j); }
    if (fatal) j->dead = 1;                                  /* скрипт завис: далі не ризикуємо */
    j->d->pool.trap = dt;
}

struct js *js_new(struct doc *d, const struct js_host *h, size_t limit, uintptr_t stack) {
    struct js *j = kmalloc(sizeof *j);
    if (!j) return 0;
    memset(j, 0, sizeof *j);
    j->d = d; j->h = *h; j->stack_lim = stack; j->next_gc = 4u * 1024 * 1024;
    j->seed = h->unix_now(h->u) * 2654435761u ^ h->ms(h->u); if (!j->seed) j->seed = 1;
    pool_init(&j->pool, limit, &j->trap);
    struct job w = { .kind = 0 };
    enter(j, &w);
    return j;
}
void js_free(struct js *j) {
    if (!j) return;
    for (struct coro *c = j->coros; c; c = c->next) kfree(c->stack);
    for (struct node *n = j->d->all; n; n = n->allnext) n->js = 0;
    pool_destroy(&j->pool);
    kfree(j);
}
int js_dead(const struct js *j) { return j->dead; }
int js_in_coro(const struct js *j) { return j->co != 0; }
void js_run(struct js *j, const char *src, uint32_t n, const char *name) { struct job w = { .kind = 1, .a = src, .n = n, .b = name }; enter(j, &w); }
void js_event(struct js *j, struct node *n, const char *type, const char *arg, int x, int y, int *prevented) { struct job w = { .kind = 2, .a = type, .b = arg, .node = n, .x = x, .y = y, .out = prevented }; if (prevented) *prevented = 0; enter(j, &w); }
int js_timers(struct js *j) { int r = -1; struct job w = { .kind = 3, .out = &r }; enter(j, &w); return r; }
void js_reply(struct js *j, int id, int status, const char *body, uint32_t len, const char *url) { struct job w = { .kind = 4, .a = body, .n = len, .b = url, .x = id, .y = status }; enter(j, &w); }
const char *js_eval_str(struct js *j, const char *src) { struct job w = { .kind = 5, .a = src, .n = (uint32_t)strlen(src), .res = "(dead)" }; enter(j, &w); return w.res; }
