#ifndef BROWSER_H
#define BROWSER_H
#include <stdint.h>
/* Клавіші-команди, які клавіатура передає вікнам стільниці (не друковані символи) */
enum { GK_UP = 1, GK_DOWN, GK_PGUP, GK_PGDN, GK_HOME, GK_END, GK_F5,
       GK_COPY = 0x0E, GK_SAVE = 0x13, GK_PASTE = 0x16, GK_UNDO = 0x1A };      /* Ctrl+C, S, V, Z; код 3 зайнятий PageUp */

#define BROWSER_BAR_H 42                 /* висота панелі з адресним рядком */

/* Вікно "Браузер" (одне на систему). Координати кліків - відносно вмісту вікна. */
int  browser_open(void);                 /* 0 = ok, -1 = немає вільної задачі */
void browser_draw(int cx, int cy, int cw, int ch);
void browser_press(int x, int y);        /* натиснуто ліву кнопку */
int  browser_move(int x, int y, int down);   /* рух миші: підсвітка посилань, смуга прокрутки; 1 = треба перемалювати */
void browser_key(uint8_t b);
void browser_wheel(int dz);
int  browser_tick(void);                 /* 1 = треба перемалювати */
const char *browser_title(void);
int  browser_cursor(void);               /* вказівник над сторінкою: 0 звичайний, 1 рука (посилання), 2 текст (адресний рядок) */
int  browser_link_at(int x, int y, char *o, uint32_t max);      /* повна адреса посилання під мишею; 1 = є */
enum { BA_BACK, BA_RELOAD, BA_HOME, BA_LINK, BA_COPYLINK, BA_COPYURL, BA_PASTE };
void browser_action(int a, const char *link);                   /* команди контекстного меню */

/* Вікно "Мережа" */
void netui_open(void);
void netui_draw(int cx, int cy, int cw, int ch);
void netui_press(int x, int y);
void netui_key(uint8_t b);
int  netui_tick(void);
#endif
