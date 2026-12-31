#ifndef DISKUI_H
#define DISKUI_H
/* Вікно "Диски": карта розділів і дії над ними. Координати натискань - відносно вмісту вікна. */
#include <stdint.h>
#define DISK_WIN_W 680
#define DISK_WIN_H 480
void diskui_open(void);
void diskui_draw(int cx, int cy, int cw, int ch);
const char *diskui_press(int x, int y);           /* шлях, який треба відкрити у "Файлах", або 0 */
void diskui_key(uint8_t b);
void diskui_wheel(int dz);
int  diskui_typing(void);                         /* 1 = відкрито поле вводу: блимає курсор */
void size_text(uint64_t bytes, char *o, uint32_t max);      /* "931,5 ГБ" */
const char *err_uk(int e);                        /* помилка FS_* або disk_* українською */
#endif
