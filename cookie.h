#ifndef COOKIE_H
#define COOKIE_H
/* Cookies: лише в пам'яті, до вимкнення або cookie_clear(). Сторонні сайти (реклама, лічильники) їх не отримують. */
#include <stdint.h>
#include "http.h"

void cookie_set(const struct url *u, const char *v, uint32_t vn, int script, uint32_t now);      /* рядок Set-Cookie; script - його дав document.cookie */
void cookie_get(const struct url *u, int script, uint32_t now, char *o, uint32_t max);           /* "a=1; b=2"; script - без HttpOnly */
int  cookie_same_site(const char *a, const char *b);      /* чи належать два вузли одному сайту: www.x.ua і shop.x.ua */
int  cookie_count(void);
void cookie_clear(void);
#endif
