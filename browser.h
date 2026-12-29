#ifndef BROWSER_H
#define BROWSER_H
#include <stdint.h>
/* Клавіші-команди, які клавіатура передає вікнам стільниці (не друковані символи) */
enum { GK_UP = 1, GK_DOWN, GK_PGUP, GK_PGDN, GK_HOME, GK_END, GK_F5 };

#define BROWSER_BAR_H 34                 /* висота панелі з адресним рядком */

/* Вікно "Браузер" (одне на систему). Координати кліків - відносно вмісту вікна. */
int  browser_open(void);                 /* 0 = ok, -1 = немає вільної задачі */
void browser_draw(int cx, int cy, int cw, int ch);
void browser_press(int x, int y);        /* натиснуто ліву кнопку */
int  browser_move(int x, int y, int down);   /* рух миші: підсвітка посилань, смуга прокрутки; 1 = треба перемалювати */
void browser_key(uint8_t b);
void browser_wheel(int dz);
int  browser_tick(void);                 /* 1 = треба перемалювати */
const char *browser_title(void);

/* Вікно "Мережа" */
void netui_open(void);
void netui_draw(int cx, int cy, int cw, int ch);
void netui_press(int x, int y);
void netui_key(uint8_t b);
int  netui_tick(void);
#endif
