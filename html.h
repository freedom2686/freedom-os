#ifndef HTML_H
#define HTML_H
/* HTML -> послідовність фрагментів тексту зі стилями -> рядки потрібної ширини. Без CSS і JavaScript. */
#include <stdint.h>

enum { HF_BOLD = 1, HF_PRE = 2, HF_DIM = 4, HF_RULE = 8 };
struct hrun {
    uint32_t off, len;                   /* ділянка page.text (UTF-8, лише символи, які є у шрифті) */
    int link;                            /* номер посилання або -1 */
    uint8_t flags, size, brk, indent;    /* size 1 або 2; brk: 1 - новий рядок, 2 - новий абзац */
};
struct page {
    char title[128];
    char *text; uint32_t tlen, tcap;
    struct hrun *runs; uint32_t nruns, cruns;
    uint32_t *links; uint32_t nlinks, clinks;          /* зміщення адрес у lpool */
    char *lpool; uint32_t lplen, lpcap;
    int oom;                             /* не вистачило пам'яті: сторінка неповна */
};
struct page *html_parse(const uint8_t *src, uint32_t n, const char *charset, int plain);   /* 0 = немає пам'яті */
void page_free(struct page *p);

struct frag { int x, y, w; uint32_t off, len, run; };
struct layout { struct frag *f; uint32_t n, cap; int height; };
void page_layout(const struct page *p, int width, struct layout *l);   /* l має бути обнулений або вже використаний */
void layout_free(struct layout *l);
#define LINE_H 18
#endif
