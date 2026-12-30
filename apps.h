#ifndef APPS_H
#define APPS_H
/* Вікна "Калькулятор" і "Freedom Draw" (по одному на систему). Координати натискань - відносно вмісту вікна. */
#include <stdint.h>

#define CALC_WIN_W 300                                    /* розмір вмісту нового вікна */
#define CALC_WIN_H 430
void calc_open(void);
void calc_draw(int cx, int cy, int cw, int ch);
void calc_press(int x, int y);
int  calc_move(int x, int y);                             /* 1 = підсвічено іншу кнопку */
void calc_input(uint8_t b);
void calc_copy(void);                                     /* результат - у буфер обміну */
void calc_insert(void);                                   /* число з буфера обміну */

#define DRAW_W 640                                        /* розмір аркуша */
#define DRAW_H 400
enum { DM_UNDO, DM_CLEAR, DM_SAVE, DM_NEW };
int  draw_open(const char *path);                         /* 0 = чистий аркуш; -1 = забракло пам'яті */
void draw_close(void);
void draw_draw(int cx, int cy, int cw, int ch);
void draw_press(int x, int y);
int  draw_move(int x, int y, int down, int *r);           /* 1 = перемалювати r[4] (x, y, w, h відносно вмісту) */
void draw_release(void);
void draw_input(uint8_t b);
void draw_action(int a);                                  /* DM_* */
int  draw_on_sheet(int x, int y);                         /* 1 = над аркушем (вказівник - хрестик) */
const char *draw_title(void);
int  is_picture(const char *name);                        /* чи відкриє такий файл Freedom Draw */
#endif
