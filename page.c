/* Життя сторінки. Порядок: розбір HTML -> таблиці стилів -> перший показ -> скрипти -> DOMContentLoaded -> картинки
 * -> load. Далі - події, таймери і все, що додадуть скрипти. Усе це робить одна задача "browser". */
#include "page.h"
#include "js.h"
#include "html.h"
#include "klib.h"
#include "mem.h"

#define MAX_SHEETS  24
#define MAX_SCRIPTS 96
#define MAX_IMAGES  400
#define DOC_LIMIT   (web_memory / 6)                         /* частки спільного запасу web_memory (layout.c) */
#define JS_LIMIT    (web_memory * 5 / 12)
#define IMG_LIMIT   (web_memory / 6)                         /* стиснуті файли картинок сторінки */

struct sheet { struct sheet *next; char *url, *text; uint32_t n; };
struct script { struct script *next; struct node *n; char *url; int late; };
struct fetch { struct fetch *next; int id; char *url, *post; };
struct cmd { struct cmd *next; int kind, y; char *arg, *post; };
struct web {
    struct web_host h;
    trap_t trap;
    struct doc d;
    struct pool aux, cssp, tmp;                           /* списки сторінки; правила CSS; значення стилів і розкладка */
    struct css *css; uint32_t css_sig; int css_sheets;    /* css_sheets: скільки файлів стилів уже враховано */
    struct js *js;
    char *url, *base;
    struct sheet *sheets; int nsheets;
    struct script *sc, **sct; int nsc;
    struct rimg *imgs; int nimg; size_t bytes;
    struct fetch *fq, **fqt;
    struct cmd *cq, **cqt; const char *post;
    char *cookies;
    struct view *v;
    uint32_t seen, scanned, ready_at; int vw, vh, dirty, oom, styled, cors, state;     /* styled: усі знайдені таблиці стилів уже завантажено; state: 0 завантаження, 1 DOM готовий, 2 усе завантажено */
    uint32_t last_layout, frame; int in_layout;
    struct node *hover;
    uint32_t fval;                                        /* хеш значення поля, коли воно отримало фокус */
};

static void js_log(void *u, int lv, const char *s) { struct web *w = u; w->h.log(w->h.u, lv, s); }
static uint32_t js_ms(void *u) { struct web *w = u; return w->h.ms(w->h.u); }
static uint32_t js_unix(void *u) { struct web *w = u; return w->h.unix_now(w->h.u); }
static int js_stop(void *u) { struct web *w = u; return w->h.stop(w->h.u); }

static char *dup(struct web *w, const char *s) { return pool_strn(&w->aux, s, strlen(s)); }
static void command(struct web *w, int kind, const char *arg, int y) {
    struct cmd *c = pool_alloc(&w->aux, sizeof *c);
    c->kind = kind; c->arg = dup(w, arg); c->y = y;
    *w->cqt = c; w->cqt = &c->next;
}
int web_command(struct web *w, char *arg, uint32_t max, int *y) {
    struct cmd *c = w->cq;
    if (!c) return 0;
    if (!(w->cq = c->next)) w->cqt = &w->cq;
    ks_cpy(arg, c->arg, max); *y = c->y; w->post = c->post;
    return c->kind;
}

const char *web_post(const struct web *w) { return w->post ? w->post : ""; }

/* ================= адреси і завантаження ================= */
static int https(const char *u) { return ks_ieqn(u, "https:", 6); }
static int origin_len(const char *u) { int n = 0, sl = 0; for (; u[n]; n++) if (u[n] == '/' && ++sl == 3) break; return sl >= 2 ? n : 0; }
static int same_origin(const char *a, const char *b) { int n = origin_len(a); return n && n == origin_len(b) && ks_ieqn(a, b, (uint32_t)n); }
static char *resolve(struct web *w, const char *ref) {      /* абсолютна адреса в пулі або 0 */
    char *o = kmalloc(URL_MAX), *r = 0;
    if (o && !url_join(w->base, ref, o)) { for (char *c = o; *c; c++) if (*c == '#') { *c = 0; break; } r = dup(w, o); }
    kfree(o);
    return r;
}
static void net_fail(struct web *w, const char *url, int e) {
    char b[300];
    ks_cpy(b, "Failed to load (", sizeof b); ks_cat(b, w->h.strerror(e), sizeof b); ks_cat(b, "): ", sizeof b); ks_cat(b, url, sizeof b);
    w->h.log(w->h.u, 1, b);
}
static void complain(struct web *w, const char *what, const char *url) {
    char b[300];
    ks_cpy(b, what, sizeof b); ks_cat(b, url, sizeof b);
    w->h.log(w->h.u, 1, b);
}
/* Файл сторінки. Захищена сторінка не тягне нічого незахищеним каналом: інакше напис "TLS" був би неправдою */
static int load(struct web *w, const char *url, struct http_resp *r) {
    if (https(w->url) && !https(url)) { complain(w, "Blocked insecure resource: ", url); return -1; }
    int e = w->h.get(w->h.u, url, 0, r);
    if (e) { net_fail(w, url, e); return e; }
    if (r->status != 200 || !r->len) { complain(w, "Failed to load (HTTP error): ", url); http_free(r); return -1; }
    return 0;
}

/* ================= стилі ================= */
static int is_sheet(const struct node *n) {
    const char *rel;
    if (n->tag != T_link || !dom_attr(n, "href") || !(rel = dom_attr(n, "rel"))) return 0;
    int st = 0;
    for (const char *s = rel; *s; s++) { if (ks_ieqn(s, "stylesheet", 10)) st = 1; if (ks_ieqn(s, "alternate", 9)) return 0; }
    return st && !dom_attr(n, "disabled");
}
static uint32_t mix(uint32_t h, const char *s, uint32_t n) { for (uint32_t i = 0; i < n; i++) h = (h ^ (uint8_t)s[i]) * 16777619u; return h; }
static struct sheet *sheet_of(struct web *w, const char *url) { for (struct sheet *s = w->sheets; s; s = s->next) if (ks_eq(s->url, url)) return s; return 0; }

static int load_sheet(struct web *w) {                       /* завантажити одну ще не бачену таблицю; 0 = усі є */
    for (struct node *n = w->d.root; n; n = dom_next(n, w->d.root)) {
        if (!is_sheet(n) || w->nsheets >= MAX_SHEETS) continue;
        const char *m = dom_attr(n, "media");
        if (m && !css_media(m, w->vw, w->vh)) continue;
        char *u = resolve(w, dom_attr(n, "href"));
        if (!u || sheet_of(w, u)) continue;
        struct sheet *s = pool_alloc(&w->aux, sizeof *s);
        struct http_resp *r = kmalloc(sizeof *r);
        s->url = u; s->next = w->sheets; w->sheets = s; w->nsheets++;
        if (r && !load(w, u, r)) {
            if (!r->type[0] || ks_ieqn(r->type, "text/css", 8) || ks_ieqn(r->type, "text/plain", 10)) { s->text = pool_strn(&w->aux, (const char *)r->body, r->len); s->n = r->len; }
            http_free(r);
        }
        kfree(r);
        w->dirty = 1;
        return 1;
    }
    return 0;
}
static void build_css(struct web *w) {                       /* зібрати правила заново, якщо набір таблиць змінився */
    w->css_sheets = w->nsheets;
    uint32_t sig = mix(2166136261u, (const char *)&w->vw, sizeof w->vw);
    for (int pass = 0; pass < 2; pass++) {
        for (struct node *n = w->d.root; n; n = dom_next(n, w->d.root)) {
            const char *t = 0; uint32_t len = 0;
            if (n->tag == T_style && n->first && n->first->type == N_TEXT) { t = n->first->name; len = n->first->len; }
            else if (is_sheet(n)) { char *u = resolve(w, dom_attr(n, "href")); struct sheet *s = u ? sheet_of(w, u) : 0; if (s && s->text) { t = s->text; len = s->n; } if (u) pool_free(&w->aux, u, strlen(u) + 1); }
            if (!t) continue;
            const char *m = dom_attr(n, "media");
            if (m && !css_media(m, w->vw, w->vh)) continue;
            if (pass) css_add(w->css, t, len); else sig = mix(sig * 31 + len, t, len > 4096 && n->tag != T_style ? 4096 : len);
        }
        if (!pass) {
            if (w->css && sig == w->css_sig) return;
            pool_destroy(&w->cssp);
            w->css = 0; w->css = css_new(&w->cssp, &w->tmp, w->vw, w->vh); w->css_sig = sig;
        }
    }
}

/* ================= картинки ================= */
static int b64(const char *s, uint8_t *o) {
    int n = 0, bits = 0; uint32_t acc = 0;
    for (; *s; s++) {
        int v = *s >= 'A' && *s <= 'Z' ? *s - 'A' : *s >= 'a' && *s <= 'z' ? *s - 'a' + 26 : *s >= '0' && *s <= '9' ? *s - '0' + 52 : *s == '+' || *s == '-' ? 62 : *s == '/' || *s == '_' ? 63 : -1;
        if (*s == '%' && s[1] == '2' && (s[2] | 32) == 'b') { v = 62; s += 2; } else if (*s == '%' && s[1] == '2' && (s[2] | 32) == 'f') { v = 63; s += 2; }
        if (v < 0) continue;
        acc = acc << 6 | (uint32_t)v; bits += 6;
        if (bits >= 8) { bits -= 8; o[n++] = (uint8_t)(acc >> bits); }
    }
    return n;
}
static struct rimg *image(struct web *w, const char *src) {  /* запис про картинку (завантажимо пізніше); 0 = не картинка */
    char *u;
    while (*src == ' ' || *src == '\n') src++;
    if (!*src) return 0;
    if (ks_ieqn(src, "data:", 5)) {
        for (struct rimg *r = w->imgs; r; r = r->next) if (ks_eq(r->url, src)) return r;
        if (!ks_ieqn(src, "data:image/", 11)) return 0;
        u = dup(w, src);
    } else {
        if (!(u = resolve(w, src))) return 0;
        for (struct rimg *r = w->imgs; r; r = r->next) if (ks_eq(r->url, u)) { pool_free(&w->aux, u, strlen(u) + 1); return r; }
    }
    struct rimg *r = pool_alloc(&w->aux, sizeof *r);
    r->url = u;
    if (w->nimg++ >= MAX_IMAGES) r->state = 2;
    struct rimg **q = &w->imgs;                              /* у порядку появи: верх сторінки завантажиться першим */
    while (*q) q = &(*q)->next;
    *q = r;
    return r;
}
static void scan(struct web *w) {                            /* прив'язати вузли <img> і фони до картинок */
    if (w->scanned == w->d.version) return;
    w->scanned = w->d.version;
    for (struct node *n = w->d.body; n; n = dom_next(n, w->d.body)) {
        if (n->tag != T_img && n->tag != T_video) continue;
        const char *s = dom_attr(n, n->tag == T_video ? "poster" : "src"); char b[1024];
        if (n->tag == T_img && (!s || !*s || (ks_ieqn(s, "data:", 5) && dom_attr(n, "data-src")))) {      /* ледаче завантаження: справжня адреса поруч */
            const char *t = dom_attr(n, "data-src");
            if (!t) t = dom_attr(n, "srcset");
            if (!t) t = dom_attr(n, "data-srcset");
            if (t) { uint32_t k = 0; while (*t == ' ' || *t == '\n') t++; while (t[k] && t[k] != ' ' && t[k] != '\n' && k < sizeof b - 1) { b[k] = t[k]; k++; } b[k] = 0; if (k && b[k - 1] == ',') b[k - 1] = 0; s = b; }
        }
        n->img = s ? image(w, s) : 0;
    }
    if (w->css) for (struct cssurl *u = css_urls(w->css); u; u = u->next) if (!u->img && u->url[0] != '#') u->img = image(w, u->url);
}
static int no_format(const char *u) {                        /* AVIF і стиснутий SVG показати не зможемо - не варто й завантажувати */
    static const char *const ext[] = { ".avif", ".svgz" };
    uint32_t n = 0;
    while (u[n] && u[n] != '?') n++;
    for (int i = 0; i < 2; i++) { uint32_t l = (uint32_t)strlen(ext[i]); if (n > l && ks_ieqn(u + n - l, ext[i], l)) return 1; }
    return 0;
}
static int unpercent(const char *s, uint8_t *o) {             /* data:image/svg+xml,%3Csvg... */
    int n = 0;
    for (; *s; s++) {
        int v = 0, k = 1;
        if (*s == '%') for (; k < 3; k++) { char c = ks_lower(s[k]); int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) break; v = v * 16 + d; }
        if (*s == '%' && k == 3) { o[n++] = (uint8_t)v; s += 2; } else o[n++] = (uint8_t)*s;
    }
    return n;
}
static int load_image(struct web *w) {
    for (struct rimg *r = w->imgs; r; r = r->next) {
        if (r->state) continue;
        r->state = 2;
        if (no_format(r->url)) { complain(w, "Unsupported image format: ", r->url); w->dirty = 1; return 1; }
        if (w->bytes > IMG_LIMIT) { complain(w, "Too many images, skipped: ", r->url); return 1; }
        if (ks_ieqn(r->url, "data:", 5)) {
            const char *c = r->url; int b = 0;
            for (; *c && *c != ','; c++) if (ks_ieqn(c, ";base64", 7)) b = 1;
            uint8_t *o = *c ? kmalloc((uint32_t)strlen(c) + 1) : 0;
            if (o) { int n = b ? b64(c + 1, o) : unpercent(c + 1, o); w->bytes += (uint32_t)n; rimg_open(r, o, (uint32_t)n); }
        } else {
            struct http_resp *q = kmalloc(sizeof *q);
            if (q && !load(w, r->url, q)) {
                uint8_t *o = kmalloc(q->len + 1); uint32_t n = q->len;
                if (o) memcpy(o, q->body, n);
                http_free(q);
                if (o) { w->bytes += n; if (rimg_open(r, o, n)) complain(w, "Unsupported image format: ", r->url); }
            }
            kfree(q);
        }
        w->dirty = 1;
        if (w->js && r->state) for (struct node *n = w->d.body, *nx; n; n = nx) {      /* onload / onerror */
            nx = dom_next(n, w->d.body);
            if (n->img == r && n->tag == T_img && (n->js || dom_attr(n, r->state == 1 ? "onload" : "onerror"))) { js_event(w->js, n, r->state == 1 ? "load" : "error", 0, 0, 0, 0); if (w->d.version != w->scanned) break; }
        }
        return 1;
    }
    return 0;
}

/* ================= скрипти ================= */
static void queue_script(struct web *w, struct node *n) {
    const char *t = dom_attr(n, "type"), *s = dom_attr(n, "src");
    if (n->touched) return;
    n->touched = 1;                                          /* кожен <script> виконується один раз */
    if (t && *t && !ks_ieqn(t, "text/javascript", 15) && !ks_ieqn(t, "application/javascript", 22) && !ks_ieqn(t, "application/x-javascript", 24) && !ks_ieqn(t, "text/ecmascript", 15) && !ks_ieqn(t, "module", 6)) return;
    if (w->nsc++ >= MAX_SCRIPTS) { if (s) complain(w, "Too many scripts, skipped: ", s); return; }
    struct script *q = pool_alloc(&w->aux, sizeof *q);
    q->n = n; q->url = s && *s ? resolve(w, s) : 0;
    q->late = (s && (dom_attr(n, "defer") || dom_attr(n, "async"))) || (t && ks_ieqn(t, "module", 6));
    if (s && *s && !q->url) return;
    *w->sct = q; w->sct = &q->next;
}
static int run_script(struct web *w) {                       /* наступний скрипт із черги: спершу звичайні, потім відкладені */
    struct script **q = &w->sc, *s;
    while (*q && (*q)->late) q = &(*q)->next;
    if (!*q) q = &w->sc;
    if (!(s = *q)) return 0;
    if (!(*q = s->next)) w->sct = q;
    if (!dom_contains(w->d.root, s->n)) return 1;
    js_event(w->js, s->n, "script", 0, 0, 0, 0);             /* document.currentScript */
    if (s->url) {
        struct http_resp *r = kmalloc(sizeof *r);
        int ok = r && !load(w, s->url, r);
        if (ok) {
            uint32_t n; char *t = html_to_utf8(r->body, r->len, r->charset[0] ? r->charset : "utf-8", &n);
            http_free(r);
            const char *nm = s->url; for (const char *c = s->url; *c; c++) if (*c == '/' && c[1]) nm = c + 1;
            if (t) js_run(w->js, t, n, nm);
            kfree(t);
        }
        kfree(r);
        if (dom_contains(w->d.root, s->n)) js_event(w->js, s->n, ok ? "load" : "error", 0, 0, 0, 0);
    } else if (s->n->first && s->n->first->type == N_TEXT) js_run(w->js, s->n->first->name, s->n->first->len, "inline script");
    js_event(w->js, 0, "script", 0, 0, 0, 0);
    return 1;
}
static int run_fetch(struct web *w) {                        /* fetch() і XMLHttpRequest */
    struct fetch *f = w->fq;
    if (!f) return 0;
    if (!(w->fq = f->next)) w->fqt = &w->fq;
    struct http_resp *r = kmalloc(sizeof *r);
    int st = 0, e = -1; char *t = 0; uint32_t n = 0;
    if (https(w->url) && !https(f->url)) complain(w, "Blocked insecure resource: ", f->url);
    else if (f->post && !same_origin(w->url, f->url)) complain(w, "POST to another site is not allowed: ", f->url);
    else if (r) {
        w->cors = !same_origin(w->url, f->url);
        if ((e = w->h.get(w->h.u, f->url, f->post, r))) net_fail(w, f->url, e);
        w->cors = 0;
    }
    if (!e) {
        int allowed = same_origin(w->url, r->url) || ks_eq(r->cors, "*") || (r->cors[0] && same_origin(r->cors, w->url));
        if (!allowed) complain(w, "Blocked by CORS policy: ", f->url);
        else { st = r->status; t = html_to_utf8(r->body, r->len, r->charset[0] ? r->charset : "utf-8", &n); }
        http_free(r);
    }
    js_reply(w->js, f->id, st, t ? t : "", n, f->url);
    kfree(t); kfree(r);
    return 1;
}

/* ================= розкладка ================= */
static int stale(const struct web *w) { return w->dirty || w->seen != w->d.version || !w->v; }
static void real_node(struct node **n) { while (*n && (*n)->type == N_ELEM && (*n)->name[0] == ':') *n = (*n)->parent; }
static void relayout(struct web *w) {
    w->in_layout = 1;
    scan(w);
    build_css(w);
    if (w->v) for (uint32_t i = 0; i < w->v->n; i++) real_node(&w->v->it[i].node);      /* вузли ::before живуть у tmp */
    pool_destroy(&w->tmp);
    w->seen = w->d.version; w->dirty = 0;
    struct view *v = layout(&w->d, w->css, &w->tmp, w->vw, w->vh, w->d.focus);
    w->in_layout = 0;
    if (!v) { w->oom = 1; return; }
    uint32_t s = w->scanned;
    w->scanned--; scan(w); w->scanned = s;                   /* фонові картинки стають відомі лише після обчислення стилів */
    struct sbuf b = { 0, 0, 0, 0 };
    for (struct node *n = w->d.head->first; n; n = n->next) if (n->tag == T_title) { dom_text_of(n, &b); break; }
    if (b.p) {
        uint32_t k = 0;
        for (const char *c = b.p; *c && k + 8 < sizeof v->title;) {      /* пробіли стискаємо, символи - ті, що є у шрифті */
            const char *t; uint32_t cp = (uint8_t)*c, l = cp < 0x80 ? 1 : cp < 0xE0 ? 2 : cp < 0xF0 ? 3 : 4;
            if (l == 2) cp = (cp & 31) << 6 | ((uint8_t)c[1] & 63); else if (l == 3) cp = (cp & 15) << 12 | (uint32_t)((uint8_t)c[1] & 63) << 6 | ((uint8_t)c[2] & 63); else if (l == 4) cp = 0x1F600;
            c += l;
            if (cp <= ' ') { if (k && v->title[k - 1] != ' ') v->title[k++] = ' '; continue; }
            cp = to_font(cp, &t);      /* заголовок вікна малює растровий шрифт стільниці */
            if (t) while (*t && k + 4 < sizeof v->title) v->title[k++] = *t++; else k += u8_put(v->title + k, cp);
        }
        v->title[k] = 0;
    }
    kfree(b.p);
    v->oom |= w->oom;
    for (struct rimg *r = w->imgs; r; r = r->next) rimg_trim(r);
    for (struct rimg *r = w->d.svgs; r; r = r->next) rimg_trim(r);
    view_free(w->v);
    w->v = v; w->last_layout = w->h.ms(w->h.u);
    w->frame++;
    for (uint32_t i = 0; i < v->n; i++) { struct node *n = v->it[i].node; if (n && n->seen != w->frame && (v->it[i].kind == IT_BOX || v->it[i].kind == IT_IMG)) { n->seen = w->frame; n->at = i; } }      /* щоб розміри елемента знаходити одразу */
}
struct view *web_render(struct web *w) {
    if (!stale(w)) return 0;
    if (trap_set(w->trap)) { w->oom = 1; w->in_layout = 0; w->dirty = 0; w->seen = w->d.version; return 0; }
    relayout(w);
    return w->v ? view_ref(w->v) : 0;
}

/* ================= відповіді скриптам ================= */
static void set_focus(struct web *w, struct node *n);
static void submit(struct web *w, struct node *form, const char *extra);
static void navigate(struct web *w, const char *ref) {
    while (*ref == ' ') ref++;
    if (ks_ieqn(ref, "javascript:", 11)) { if (w->js) { const char *s = ref + 11; js_run(w->js, s, (uint32_t)strlen(s), "javascript: link"); } return; }
    char *o = kmalloc(URL_MAX);
    if (!o || url_join(w->base, ref, o)) { kfree(o); return; }
    uint32_t a = 0, b = 0;
    while (o[a] && o[a] != '#') a++;
    while (w->url[b] && w->url[b] != '#') b++;
    if (o[a] == '#' && a == b && !memcmp(o, w->url, a)) {    /* якір на цій самій сторінці */
        const char *id = o + a + 1; int y = 0;
        if (*id && !ks_eq(id, "top")) {
            y = -1;
            for (struct node *n = w->d.root; n && y < 0; n = dom_next(n, w->d.root)) {
                const char *nm = n->tag == T_a ? dom_attr(n, "name") : 0;
                if (!((n->id && ks_eq(n->id, id)) || (nm && ks_eq(nm, id)))) continue;
                for (uint32_t i = 0; w->v && i < w->v->n && y < 0; i++) if (dom_contains(n, w->v->it[i].node)) y = w->v->it[i].y;
                if (y < 0 && n->next) for (uint32_t i = 0; w->v && i < w->v->n && y < 0; i++) if (dom_contains(n->next, w->v->it[i].node)) y = w->v->it[i].y;
            }
        }
        if (y >= 0) command(w, WC_SCROLL, "", y > 4 ? y - 4 : 0);
        command(w, WC_URL, o, 0);
        w->url = dup(w, o);
        if (w->js) js_event(w->js, 0, "hashchange", 0, 0, 0, 0);
    } else command(w, WC_NAV, o, 0);
    kfree(o);
}
/* Стиль одного елемента просто зараз (getComputedStyle), без розкладки всієї сторінки */
static void style_now(struct web *w, struct node *n) {
    struct node *p = n->parent;
    if (p && p->type == N_ELEM) style_now(w, p);
    if (!n->st) n->st = pool_alloc(&w->d.pool, sizeof *n->st);
    css_compute(w->css, n, p && p->type == N_ELEM ? p->st : 0, n->st);
}
static int js_cmd(void *u, const char *c, const char *arg, struct node *n, int *o) {
    struct web *w = u;
    if (ks_eq(c, "style")) {
        if (!n || n->type != N_ELEM || (n->st && !stale(w)) || !dom_contains(w->d.root, n)) return 0;
        if (!w->css || w->css_sheets != w->nsheets) build_css(w);      /* файл стилів міг прийти після останньої розкладки */
        style_now(w, n);
        w->dirty = 1;
        return 0;
    }
    if (ks_eq(c, "rect")) {
        if (!n) return 0;
        /* Свіжі розміри: розкласти зараз. Не на стеку генератора (він малий) і не частіше, ніж є сенс */
        if (stale(w) && !w->in_layout && w->js && !js_in_coro(w->js) && w->state >= 0 && w->h.ms(w->h.u) - w->last_layout > 15) relayout(w);
        int any = 0;
        if (w->v && n->seen == w->frame && n->at < w->v->n) { const struct ditem *q = &w->v->it[n->at]; o[0] = q->x; o[1] = q->y; o[2] = q->w; o[3] = q->h; return 4; }
        if (n->type == N_ELEM && (!n->st || n->st->display == D_NONE)) return 4;
        if (w->v) for (uint32_t i = 0; i < w->v->n; i++) {
            const struct ditem *q = &w->v->it[i];
            if (!q->node || (q->node != n && !dom_contains(n, q->node))) continue;
            if (q->node == n && (q->kind == IT_BOX || q->kind == IT_IMG)) { o[0] = q->x; o[1] = q->y; o[2] = q->w; o[3] = q->h; return 4; }
            if (!any) { o[0] = q->x; o[1] = q->y; o[2] = q->x + q->w; o[3] = q->y + q->h; any = 1; continue; }
            if (q->x < o[0]) o[0] = q->x;
            if (q->y < o[1]) o[1] = q->y;
            if (q->x + q->w > o[2]) o[2] = q->x + q->w;
            if (q->y + q->h > o[3]) o[3] = q->y + q->h;
        }
        if (any) { o[2] -= o[0]; o[3] -= o[1]; }
        return 4;
    }
    if (ks_eq(c, "view")) { o[0] = w->vw; o[1] = w->vh; o[2] = w->h.scroll(w->h.u); return 4; }
    if (ks_eq(c, "natural")) { if (!n || !n->img || n->img->state != 1) return 0; o[0] = n->img->w; o[1] = n->img->h; return 2; }
    if (ks_eq(c, "media")) { o[0] = css_media(arg, w->vw, w->vh); return 1; }
    if (ks_eq(c, "script")) { if (n) queue_script(w, n); return 0; }
    if (ks_eq(c, "fetch")) {
        struct fetch *f = pool_alloc(&w->aux, sizeof *f);
        while (*arg >= '0' && *arg <= '9') f->id = f->id * 10 + *arg++ - '0';
        if (*arg) arg++;
        uint32_t k = 0;                                      /* адреса; якщо далі є рядок - це тип і тіло POST */
        while (arg[k] && arg[k] != '\n') k++;
        f->url = pool_strn(&w->aux, arg, k);
        if (arg[k]) f->post = dup(w, arg + k + 1);
        *w->fqt = f; w->fqt = &f->next;
        return 0;
    }
    if (ks_eq(c, "nav")) { if (ks_ieqn(arg, "javascript:", 11)) return 0; navigate(w, arg); return 0; }
    if (ks_eq(c, "back")) { command(w, WC_BACK, "", 0); return 0; }
    if (ks_eq(c, "reload")) { command(w, WC_RELOAD, "", 0); return 0; }
    if (ks_eq(c, "url")) { if (same_origin(w->url, arg)) { w->url = dup(w, arg); command(w, WC_URL, arg, 0); } return 0; }
    if (ks_eq(c, "cookie")) { if (w->h.cookie) w->h.cookie(w->h.u, w->url, arg, 0, 0); return 0; }
    if (ks_eq(c, "alert")) { command(w, WC_ALERT, arg, 0); return 0; }
    if (ks_eq(c, "scroll")) { int y = 0; while (*arg >= '0' && *arg <= '9' && y < 10000000) y = y * 10 + *arg++ - '0'; command(w, WC_SCROLL, "", y); return 0; }
    if (ks_eq(c, "focus")) { if (n && n != w->d.focus) { w->d.focus = n; w->dirty = 1; w->fval = 0; } return 0; }
    if (ks_eq(c, "blur")) { if (n == w->d.focus) { w->d.focus = 0; w->dirty = 1; } return 0; }
    if (ks_eq(c, "submit")) { if (n) submit(w, n, arg); return 0; }
    return 0;
}
static const char *js_info(void *u, const char *k) {
    struct web *w = u;
    if (ks_eq(k, "url")) return w->url;
    if (ks_eq(k, "base")) return w->base;
    if (ks_eq(k, "cookie")) {
        if (!w->cookies) w->cookies = pool_alloc(&w->aux, 8192);
        w->cookies[0] = 0;
        if (w->h.cookie) w->h.cookie(w->h.u, w->url, 0, w->cookies, 8192);
        return w->cookies;
    }
    if (ks_eq(k, "state")) return w->state == 0 ? "loading" : w->state == 1 ? "interactive" : "complete";
    return 0;
}

/* ================= форми ================= */
static void enc(struct sbuf *b, const char *s) {
    static const char hx[] = "0123456789ABCDEF";
    for (; *s; s++) {
        uint8_t c = (uint8_t)*s;
        if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '-' || c == '_' || c == '.' || c == '*') sb_add(b, s, 1);
        else if (c == ' ') sb_add(b, "+", 1);
        else { char t[3] = { '%', hx[c >> 4], hx[c & 15] }; sb_add(b, t, 3); }
    }
}
static int type_is(const struct node *n, const char *t) { const char *v = dom_attr(n, "type"); return v && strlen(v) == strlen(t) && ks_ieqn(v, t, (uint32_t)strlen(t)); }
static int is_check(const struct node *n) { return n->tag == T_input && (type_is(n, "checkbox") || type_is(n, "radio")); }
static int is_button(const struct node *n) { return n->tag == T_button || (n->tag == T_input && (type_is(n, "submit") || type_is(n, "button") || type_is(n, "reset") || type_is(n, "image"))); }
static int editable(const struct node *n) { return n && (n->tag == T_textarea || (n->tag == T_input && !is_check(n) && !is_button(n) && !type_is(n, "hidden") && !type_is(n, "file") && !type_is(n, "range"))) && !dom_attr(n, "disabled") && !dom_attr(n, "readonly"); }
static struct node *up_to(struct node *n, int tag) { while (n && n->tag != tag) n = n->parent; return n; }

static void submit(struct web *w, struct node *form, const char *extra) {
    const char *m = dom_attr(form, "method"), *act = dom_attr(form, "action");
    int post = m && ks_ieqn(m, "post", 4);
    struct sbuf b = { 0, 0, 0, 0 };
    char *u = resolve(w, act && *act ? act : w->url);
    if (!u) return;
    if (post) sb_str(&b, "application/x-www-form-urlencoded\n");
    else { for (const char *c = u; *c && *c != '?'; c++) sb_add(&b, c, 1); sb_add(&b, "?", 1); }
    int k = 0;
    for (struct node *n = form->first; n; n = dom_next(n, form)) {
        const char *nm = dom_attr(n, "name"), *v;
        if (!nm || !*nm || dom_attr(n, "disabled") || is_button(n) || (n->tag != T_input && n->tag != T_textarea && n->tag != T_select)) continue;
        if (is_check(n) && !(n->touched ? n->checked : dom_attr(n, "checked") != 0)) continue;
        struct sbuf ob = { 0, 0, 0, 0 };
        v = dom_value(n);
        if (n->tag == T_select) {
            struct node *o = 0;
            for (struct node *q = n->first; q; q = dom_next(q, n)) if (q->tag == T_option) { if (!o) o = q; if (dom_attr(q, "selected")) { o = q; break; } }
            v = o ? dom_attr(o, "value") : "";
            if (o && !v) { dom_text_of(o, &ob); v = ob.p ? ob.p : ""; }
        }
        if (k++) sb_add(&b, "&", 1);
        enc(&b, nm); sb_add(&b, "=", 1); enc(&b, v);
        kfree(ob.p);
    }
    if (extra && *extra) {
        if (k) sb_add(&b, "&", 1);
        const char *e = extra; while (*e && *e != '=') e++;
        char *nm = pool_strn(&w->aux, extra, (size_t)(e - extra));
        enc(&b, nm); sb_add(&b, "=", 1); enc(&b, *e ? e + 1 : "");
    }
    if (b.p && !b.oom) {
        if (post && https(w->url) && !https(u)) command(w, WC_ALERT, "Захищена сторінка хоче надіслати форму незахищеним каналом. Скасовано.", 0);
        else if (post) { struct cmd **t = w->cqt; command(w, WC_POST, u, 0); (*t)->post = dup(w, b.p); }
        else command(w, WC_NAV, b.p, 0);
    }
    kfree(b.p);
}
static void do_submit(struct web *w, struct node *form) {
    int no = 0;
    if (w->js) js_event(w->js, form, "submit", 0, 0, 0, &no);
    if (!no && dom_contains(w->d.root, form)) submit(w, form, 0);
}
static uint32_t val_hash(const struct node *n) { const char *v = dom_value(n); return mix(2166136261u, v, (uint32_t)strlen(v)) | 1; }
static void set_focus(struct web *w, struct node *n) {
    struct node *o = w->d.focus;
    if (o == n) return;
    if (o && w->js) {
        if (editable(o) && w->fval && w->fval != val_hash(o)) js_event(w->js, o, "change", 0, 0, 0, 0);
        if (w->d.focus == o) js_event(w->js, o, "blur", 0, 0, 0, 0);
    }
    if (n && !dom_contains(w->d.root, n)) n = 0;
    w->d.focus = n; w->dirty = 1;
    if (n) { w->fval = editable(n) ? val_hash(n) : 0; if (w->js) js_event(w->js, n, "focus", 0, 0, 0, 0); }
}
const char *web_url(const struct web *w) { return w->url ? w->url : ""; }
int web_editing(const struct web *w) { return editable(w->d.focus); }

/* ================= миша і клавіатура ================= */
static struct node *hit(struct web *w, int x, int y) {
    const struct ditem *q = w->v ? view_hit(w->v, x, y) : 0;
    struct node *n = q ? q->node : w->d.body;
    real_node(&n);
    return n && dom_contains(w->d.root, n) ? n : 0;
}
static void radio_off(struct web *w, struct node *n) {       /* зняти решту перемикачів групи */
    const char *nm = dom_attr(n, "name");
    struct node *f = up_to(n, T_form);
    if (!f) f = w->d.root;
    for (struct node *q = f->first; nm && q; q = dom_next(q, f)) { const char *m = q != n && q->tag == T_input && type_is(q, "radio") ? dom_attr(q, "name") : 0; if (m && ks_eq(m, nm)) { q->touched = 1; q->checked = 0; } }
}
static void plain_click(struct web *w, struct node *n) {     /* дії за замовчуванням, коли скрипти вимкнено */
    for (; n && n->type == N_ELEM; n = n->parent) {
        const char *h = n->tag == T_a ? dom_attr(n, "href") : 0;
        if (h) { navigate(w, h); return; }
        if (is_check(n)) { int on = n->touched ? n->checked : dom_attr(n, "checked") != 0; if (type_is(n, "radio")) { radio_off(w, n); on = 0; } n->touched = 1; n->checked = !on; w->dirty = 1; return; }
        if ((n->tag == T_button && !type_is(n, "button") && !type_is(n, "reset")) || (n->tag == T_input && type_is(n, "submit"))) { struct node *f = up_to(n, T_form); if (f) submit(w, f, 0); return; }
        if (n->tag == T_summary && n->parent && n->parent->tag == T_details) { if (dom_attr(n->parent, "open")) dom_del_attr(&w->d, n->parent, "open"); else dom_set_attr(&w->d, n->parent, "open", ""); return; }
        if (n->tag == T_select) {
            struct node *first = 0, *cur = 0, *nx = 0;
            for (struct node *q = n->first; q; q = dom_next(q, n)) if (q->tag == T_option) { if (!first) first = q; if (cur && !nx) nx = q; if (!cur && dom_attr(q, "selected")) cur = q; }
            if (!cur && first) for (struct node *q = dom_next(first, n); q && !nx; q = dom_next(q, n)) if (q->tag == T_option) nx = q;
            if (cur) dom_del_attr(&w->d, cur, "selected");
            if (nx || first) dom_set_attr(&w->d, nx ? nx : first, "selected", "");
            return;
        }
    }
}
void web_click(struct web *w, int x, int y) {
    if (trap_set(w->trap)) { w->oom = 1; return; }
    if (stale(w)) relayout(w);
    struct node *n = hit(w, x, y);
    if (!n) return;
    struct node *e = n;
    while (e && !editable(e) && !is_button(e) && e->tag != T_a) e = e->parent;
    int no = 0;
    if (w->js && !js_dead(w->js)) {
        js_event(w->js, n, "mousedown", 0, x, y, &no);
        if (!dom_contains(w->d.root, n)) return;
        if (!no) set_focus(w, editable(e) ? e : 0);
        js_event(w->js, n, "mouseup", 0, x, y, 0);
        if (dom_contains(w->d.root, n)) js_event(w->js, n, "click", 0, x, y, &no);
        if (!js_dead(w->js)) return;
    }
    set_focus(w, editable(e) ? e : 0);
    plain_click(w, n);
}
void web_hover(struct web *w, int x, int y) {
    if (!w->js || js_dead(w->js) || w->state < 1) return;
    if (trap_set(w->trap)) { w->oom = 1; return; }
    struct node *n = hit(w, x, y), *o = w->hover;
    if (o && !dom_contains(w->d.root, o)) o = 0;
    if (n && n->type != N_ELEM) n = 0;
    if (n) js_event(w->js, n, "mousemove", 0, x, y, 0);
    if (n == o) return;
    w->hover = n;
    if (o) js_event(w->js, o, "mouseout", 0, x, y, 0);
    for (struct node *q = o, *p; q && q->type == N_ELEM; q = p) { p = q->parent; if (!n || !dom_contains(q, n)) js_event(w->js, q, "mouseleave", 0, x, y, 0); }
    if (n && dom_contains(w->d.root, n)) js_event(w->js, n, "mouseover", 0, x, y, 0);
    for (struct node *q = n, *p; q && q->type == N_ELEM; q = p) { p = q->parent; if (!o || !dom_contains(q, o)) js_event(w->js, q, "mouseenter", 0, x, y, 0); }
}
int web_key(struct web *w, const char *key) {
    if (trap_set(w->trap)) { w->oom = 1; return 0; }
    struct node *f = w->d.focus;
    int no = 0, one = key[0] && ((uint8_t)key[0] >= 128 || !key[1]), used = 0;
    if (w->js) { js_event(w->js, f, "keydown", key, 0, 0, &no); if (!no && one) js_event(w->js, f, "keypress", key, 0, 0, &no); }
    f = w->d.focus;
    if (no) used = 1;
    else if (editable(f)) {
        const char *v = dom_value(f); uint32_t n = (uint32_t)strlen(v);
        int enter = ks_eq(key, "Enter"), back = ks_eq(key, "Backspace");
        used = 1;
        if (ks_eq(key, "Escape")) set_focus(w, 0);
        else if (enter && f->tag != T_textarea) {
            if (w->js && w->fval != val_hash(f)) { w->fval = val_hash(f); js_event(w->js, f, "change", 0, 0, 0, 0); }
            struct node *fm = up_to(w->d.focus, T_form);
            if (fm) do_submit(w, fm);
        } else if (one || enter || back) {
            uint32_t mx = 0; const char *ml = dom_attr(f, "maxlength");
            if (ml) while (*ml >= '0' && *ml <= '9' && mx < 100000) mx = mx * 10 + (uint32_t)(*ml++ - '0');
            char *b = kmalloc(n + 8);
            if (!b) return 1;
            memcpy(b, v, n + 1);
            if (back) { if (n) { do n--; while (n && ((uint8_t)b[n] & 0xC0) == 0x80); b[n] = 0; } }
            else if (n < 60000 && (!mx || n < mx)) ks_cat(b, enter ? "\n" : key, n + 8);
            dom_set_value(&w->d, f, b);
            kfree(b);
            if (w->js) js_event(w->js, f, "input", back ? "" : key, 0, 0, 0);
        } else used = 0;
    }
    if (w->js) js_event(w->js, w->d.focus, "keyup", key, 0, 0, 0);
    return used;
}
void web_event(struct web *w, const char *type) {
    if (!w->js || trap_set(w->trap)) return;
    js_event(w->js, 0, type, 0, 0, 0, 0);
}
void web_resize(struct web *w, int vw, int vh) {
    if (vw == w->vw && vh == w->vh) return;
    int wide = vw != w->vw;
    w->vw = vw; w->vh = vh;
    if (wide) w->dirty = 1;
    web_event(w, "resize");
}
int web_timers(struct web *w) {
    if (!w->js || js_dead(w->js)) return -1;
    if (trap_set(w->trap)) { w->oom = 1; return -1; }
    return js_timers(w->js);
}

/* ================= завантаження ================= */
static void refresh(struct web *w) {                         /* <meta http-equiv=refresh content="0; url=..."> */
    for (struct node *n = w->d.root; n; n = dom_next(n, w->d.root)) {
        const char *h = n->tag == T_meta ? dom_attr(n, "http-equiv") : 0, *c = h && ks_ieqn(h, "refresh", 7) ? dom_attr(n, "content") : 0; int t = 0;
        if (!c) continue;
        while (*c == ' ') c++;
        while (*c >= '0' && *c <= '9' && t < 1000) t = t * 10 + *c++ - '0';
        while (*c && !ks_ieqn(c, "url", 3)) c++;
        if (!*c || t > 10) continue;
        for (c += 3; *c == ' ' || *c == '=' || *c == '\'' || *c == '"'; c++) { }
        char *u = dup(w, c); size_t k = strlen(u);
        while (k && (u[k - 1] == '\'' || u[k - 1] == '"' || u[k - 1] == ' ')) u[--k] = 0;
        if (*u && !ks_ieqn(u, "javascript:", 11)) navigate(w, u);
        return;
    }
}
/* Подію load шлемо, коли завантажено все, але не пізніше ніж за LOAD_WAIT після готовності DOM: файли йдуть по одному,
 * а чимало сайтів до цієї події закривають сторінку заставкою. Решта картинок з'явиться потім. */
#define LOAD_WAIT 1500
int web_cors(const struct web *w) { return w->cors; }
int web_styled(const struct web *w) { return w->styled || w->oom; }
static void finish(struct web *w) {
    w->state = 2;
    refresh(w);
    if (w->js && !js_dead(w->js)) { js_event(w->js, 0, "readystatechange", 0, 0, 0, 0); js_event(w->js, 0, "load", 0, 0, 0, 0); }
}
int web_step(struct web *w) {
    if (trap_set(w->trap)) { w->oom = 1; return 0; }
    int js = w->js && !js_dead(w->js);
    if (load_sheet(w)) return 1;
    w->styled = 1;
    if (js && run_script(w)) return 1;
    if (w->state == 0) {
        w->state = 1; w->ready_at = w->h.ms(w->h.u);
        if (js) { js_event(w->js, 0, "readystatechange", 0, 0, 0, 0); js_event(w->js, 0, "DOMContentLoaded", 0, 0, 0, 0); }
        return 1;
    }
    if (js && run_fetch(w)) return 1;
    scan(w);
    if (w->state == 1 && w->h.ms(w->h.u) - w->ready_at > LOAD_WAIT) { finish(w); return 1; }
    if (load_image(w)) return 1;
    if (w->state == 1) { finish(w); return 1; }
    return 0;
}
struct web *web_open(const struct web_host *h, const struct http_resp *r, int vw, int vh, int js, uintptr_t stack) {
    struct web *w = kmalloc(sizeof *w);
    char *t; uint32_t n;
    if (!w) return 0;
    memset(w, 0, sizeof *w);
    w->h = *h; w->vw = vw; w->vh = vh; w->sct = &w->sc; w->fqt = &w->fq; w->cqt = &w->cq;
    pool_init(&w->aux, DOC_LIMIT, &w->trap); pool_init(&w->cssp, DOC_LIMIT, &w->trap); pool_init(&w->tmp, DOC_LIMIT, &w->trap);
    dom_init(&w->d, DOC_LIMIT, &w->trap);
    w->d.scripting = js;
    if (!(t = html_to_utf8(r->body, r->len, r->charset, &n))) { kfree(w); return 0; }
    if (trap_set(w->trap)) { kfree(t); w->oom = 1; if (w->d.body && w->url) return w; web_close(w); return 0; }
    w->url = dup(w, r->url); w->base = w->url;
    dom_parse(&w->d, t, n);
    kfree(t); t = 0;
    for (struct node *q = w->d.head->first; q; q = q->next) if (q->tag == T_base && dom_attr(q, "href")) { char *b = resolve(w, dom_attr(q, "href")); if (b) w->base = b; break; }
    if (js) {
        struct js_host jh = { w, js_stop, js_log, js_ms, js_unix, js_cmd, js_info };
        w->js = js_new(&w->d, &jh, JS_LIMIT, stack);
        for (struct node *q = w->d.root; q && w->js; q = dom_next(q, w->d.root)) if (q->tag == T_script) queue_script(w, q);
    }
    w->dirty = 1;
    return w;
}
void web_close(struct web *w) {
    if (!w) return;
    js_free(w->js);
    view_free(w->v);
    for (struct rimg *r = w->imgs; r; r = r->next) rimg_free(r);
    for (struct rimg *r = w->d.svgs; r; r = r->next) rimg_free(r);
    dom_destroy(&w->d);
    pool_destroy(&w->aux); pool_destroy(&w->cssp); pool_destroy(&w->tmp);
    kfree(w);
}
const char *web_eval(struct web *w, const char *src) { if (!w->js || trap_set(w->trap)) return "(no js)"; return js_eval_str(w->js, src); }
