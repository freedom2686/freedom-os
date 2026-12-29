#ifndef DOM_H
#define DOM_H
/* Дерево документа (DOM): його будує розбір HTML, стилізує css.c, розкладає layout.c і змінює JavaScript.
 * Увесь текст - UTF-8. Вузли й рядки живуть у пулі документа. */
#include <stdint.h>
#include "pool.h"

/* За абеткою (dom_tag шукає двійковим пошуком) */
#define TAGS(X) X(a) X(abbr) X(address) X(area) X(article) X(aside) X(audio) X(b) X(base) X(big) X(blockquote) X(body) X(br) X(button) \
    X(canvas) X(caption) X(center) X(cite) X(code) X(col) X(colgroup) X(dd) X(del) X(details) X(dfn) X(dialog) X(dir) X(div) X(dl) X(dt) \
    X(em) X(embed) X(fieldset) X(figcaption) X(figure) X(font) X(footer) X(form) X(frame) X(frameset) X(h1) X(h2) X(h3) X(h4) X(h5) X(h6) \
    X(head) X(header) X(hr) X(html) X(i) X(iframe) X(img) X(input) X(ins) X(kbd) X(label) X(legend) X(li) X(link) X(main) X(mark) X(math) X(menu) \
    X(meta) X(nav) X(noframes) X(noscript) X(object) X(ol) X(optgroup) X(option) X(p) X(param) X(picture) X(pre) X(progress) X(q) X(s) \
    X(samp) X(script) X(search) X(section) X(select) X(small) X(source) X(span) X(strike) X(strong) X(style) X(sub) X(summary) X(sup) X(svg) \
    X(table) X(tbody) X(td) X(template) X(textarea) X(tfoot) X(th) X(thead) X(time) X(title) X(tr) X(track) X(tt) X(u) X(ul) X(var) X(video) \
    X(wbr) X(xmp)
#define X(t) T_##t,
enum { T_NONE = 0, TAGS(X) T_COUNT };
#undef X

enum { N_DOC = 9, N_ELEM = 1, N_TEXT = 3, N_COMMENT = 8, N_FRAG = 11 };          /* як nodeType у JavaScript */
struct dattr { struct dattr *next; char *name, *val; };
struct style; struct image; struct bitmap;
struct node {
    struct node *parent, *first, *last, *next, *prev;
    struct node *allprev, *allnext;      /* усі вузли документа, зокрема від'єднані */
    char *name;                          /* елемент: ім'я тега малими; текст: сам текст */
    uint32_t len;                        /* довжина тексту */
    uint8_t type, tag, sflags, mark;
    struct dattr *attrs;
    const char *id, *cls;                /* швидкий доступ для селекторів (0 = немає) */
    struct style *st;
    void *js;                            /* обгортка JavaScript */
    struct rimg *img;                    /* картинка (page.c) */
    char *value; uint32_t vcap;          /* поле вводу: поточний текст (0 = ще зі значення атрибута) */
    uint8_t checked, touched;
    int imin, imax; uint32_t ipass;      /* кеш ширин для розкладки */
    uint32_t seen, at;                   /* рамка цього вузла в кадрі номер seen: view.it[at] (page.c) */
};
extern const size_t style_size;          /* css.c */
struct doc {
    struct pool pool;
    struct node *root, *html, *head, *body, *all;
    uint32_t version;                    /* зростає після кожної зміни дерева */
    uint32_t nnodes;
    int scripting;                       /* 1 = <noscript> не показувати */
    struct node *focus;                  /* поле вводу з курсором (0 = немає) */
    struct rimg *svgs;                   /* намальовані теги <svg> (layout.c) */
};

int  dom_init(struct doc *d, size_t limit, trap_t *trap);
void dom_destroy(struct doc *d);
void dom_parse(struct doc *d, const char *s, uint32_t n);                         /* цілий документ */
void dom_parse_into(struct doc *d, struct node *parent, const char *s, uint32_t n);   /* innerHTML: дописати дітей */

int  dom_tag(const char *name);
struct node *dom_elem(struct doc *d, const char *name);
struct node *dom_text(struct doc *d, const char *s, uint32_t n);
struct node *dom_frag(struct doc *d);
void dom_insert(struct doc *d, struct node *parent, struct node *n, struct node *before);   /* before = 0: у кінець */
void dom_remove(struct doc *d, struct node *n);          /* від'єднати від батька */
void dom_clear(struct doc *d, struct node *n);           /* від'єднати всіх дітей */
void dom_free_tree(struct doc *d, struct node *n);       /* звільнити від'єднане піддерево */
int  dom_contains(const struct node *a, const struct node *n);     /* 1, якщо a == n або a - предок n */
void dom_set_text(struct doc *d, struct node *n, const char *s, uint32_t len);
const char *dom_attr(const struct node *n, const char *name);      /* 0 = немає */
void dom_set_attr(struct doc *d, struct node *n, const char *name, const char *val);
void dom_del_attr(struct doc *d, struct node *n, const char *name);
struct node *dom_by_id(const struct doc *d, const char *id);
struct node *dom_next(const struct node *n, const struct node *root);     /* обхід у глибину в межах root */
const char *dom_value(const struct node *n);             /* поточне значення поля вводу */
void dom_set_value(struct doc *d, struct node *n, const char *v);

struct sbuf { char *p; uint32_t n, cap; int oom; };      /* рядок, що росте (kmalloc) */
void sb_add(struct sbuf *b, const char *s, uint32_t n);
void sb_str(struct sbuf *b, const char *s);
void dom_text_of(const struct node *n, struct sbuf *b);            /* textContent */
void dom_html_of(const struct node *n, struct sbuf *b, int outer); /* innerHTML / outerHTML */
#endif
