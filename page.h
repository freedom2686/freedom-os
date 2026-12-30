#ifndef PAGE_H
#define PAGE_H
/* Жива сторінка: документ + стилі + скрипти + картинки. Керує порядком завантаження, подіями і перемальовуванням.
 * Мережу, час і журнал дає той, хто створив сторінку (browser.c, а в тестах - підроблений "інтернет"). */
#include <stdint.h>
#include "http.h"
#include "layout.h"

struct web_host {
    void *u;
    int      (*get)(void *u, const char *url, const char *post, struct http_resp *r);     /* post - тіло форми або 0; 0 = ok; тіло відповіді звільнить http_free */
    int      (*stop)(void *u);                            /* 1 = сторінка вже не потрібна */
    uint32_t (*ms)(void *u);
    uint32_t (*unix_now)(void *u);
    void     (*log)(void *u, int level, const char *s);
    const char *(*strerror)(int e);
    int      (*scroll)(void *u);                          /* поточна прокрутка вікна */
    void     (*cookie)(void *u, const char *url, const char *set, char *out, uint32_t max);      /* document.cookie: set - записати, інакше прочитати в out */
};
struct web;
/* r - завантажена сторінка (тіло копіюється). stack - найнижча адреса стека, яку можна зайняти. js = 0: без скриптів */
struct web *web_open(const struct web_host *h, const struct http_resp *r, int vw, int vh, int js, uintptr_t stack);
void web_close(struct web *w);
int  web_step(struct web *w);                             /* одна дія завантаження; 0 = більше нічого робити */
int  web_styled(const struct web *w);                     /* 0 = стилі ще вантажаться: сторінка виглядала б голою */
int  web_cors(const struct web *w);                       /* під час host.get: 1 = це fetch() до чужого сайту, потрібен Origin */
int  web_timers(struct web *w);                           /* таймери скриптів: мс до наступного або -1 */
struct view *web_render(struct web *w);                   /* новий кадр (одне посилання - викликачу) або 0, якщо нічого не змінилось */
void web_resize(struct web *w, int vw, int vh);
void web_click(struct web *w, int x, int y);              /* координати сторінки */
void web_hover(struct web *w, int x, int y);
int  web_key(struct web *w, const char *key);             /* "a", "Enter", "ArrowUp"...; 1 = клавішу використано */
void web_event(struct web *w, const char *type);          /* scroll, resize - подія window */
const char *web_url(const struct web *w);                 /* адреса після переадресацій і pushState */
int  web_editing(const struct web *w);                    /* 1 = курсор у полі вводу сторінки */

/* Чого хоче сторінка від вікна; забирає і скидає */
enum { WC_NAV = 1, WC_BACK, WC_RELOAD, WC_URL, WC_ALERT, WC_SCROLL, WC_POST };
int  web_command(struct web *w, char *arg, uint32_t max, int *y);
const char *web_post(const struct web *w);                 /* тіло форми останньої WC_POST (формат - як у http_request) */
const char *web_eval(struct web *w, const char *src);     /* для тестів */
#endif
