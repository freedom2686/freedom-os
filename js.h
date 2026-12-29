#ifndef JS_H
#define JS_H
/* Інтерпретатор JavaScript: розбір (jsparse.c) -> дерево -> обхід дерева (js.c); бібліотека - jslib.c, регулярні
 * вирази - jsregex.c, доступ до сторінки - jsdom.c, решта бібліотеки написана самою мовою у jslib.js.
 * Файли js*.c збираються з SSE2: числа JavaScript - це double (стан FPU планувальник зберігає для кожної задачі). */
#include <stdint.h>
#include "pool.h"

struct js; struct doc; struct node;
/* host - те, що рушій просить у сторінки */
struct js_host {
    void *u;
    int      (*stop)(void *u);                            /* 1 = перервати скрипт (задовго, сторінку закривають) */
    void     (*log)(void *u, int level, const char *s);   /* console.*; level 2 - помилка */
    uint32_t (*ms)(void *u);                              /* мілісекунди від запуску */
    uint32_t (*unix_now)(void *u);
    /* команди сторінці: "nav" адреса, "alert" текст, "scroll" y ... Відповідь - у out (може бути порожня) */
    int      (*cmd)(void *u, const char *name, const char *arg, struct node *n, int *out);
    const char *(*info)(void *u, const char *name);       /* "url", "referrer" ... */
};
/* stack - найнижча адреса, до якої скрипту можна зануритись; limit - байтів пам'яті. 0 = немає пам'яті */
struct js *js_new(struct doc *d, const struct js_host *h, size_t limit, uintptr_t stack);
void js_free(struct js *j);
void js_run(struct js *j, const char *src, uint32_t n, const char *name);          /* скрипт сторінки; помилка - у журнал */
void js_event(struct js *j, struct node *n, const char *type, const char *arg, int x, int y, int *prevented);     /* n = 0: window */
int  js_timers(struct js *j);                             /* виконати таймери; повертає мс до наступного або -1 */
void js_reply(struct js *j, int id, int status, const char *body, uint32_t len, const char *url);     /* відповідь на "fetch" */
int  js_dead(const struct js *j);                         /* 1 = скрипти сторінки зупинено (пам'ять, час) */
int  js_in_coro(const struct js *j);                      /* 1 = зараз виконується генератор чи async: його стек малий */
/* Для тестів: виконати і повернути результат рядком (у внутрішньому буфері) */
const char *js_eval_str(struct js *j, const char *src);
#endif
