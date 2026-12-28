#ifndef GUI_H
#define GUI_H
#include <stdint.h>
#include "gfx.h"
enum { GUI_OK = 0, GUI_EALREADY = -10, GUI_ETASK = -11 };
int  gui_start(const struct fbinfo *fb);     /* запустити стільницю (0 = ok) */
const char *gui_strerror(int e);
void mouse_byte(uint8_t b);                  /* байт від миші (контролер i8042) */
void mouse_set_wheel(int on);                /* миша шле 4-байтові пакети з коліщатком */
void gui_key_push(uint8_t b);                /* клавіша для вікна, що не є терміналом */
int  gui_focus_terminal(void);               /* 1, якщо клавіатура належить терміналу */
void gui_panic_render(void);                 /* показати консоль на весь екран при паніці ядра */
int  kb_is_ua(void);                         /* kernel.c: активна українська розкладка */
#endif
