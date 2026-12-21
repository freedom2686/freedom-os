#ifndef CONSOLE_H
#define CONSOLE_H
#include <stdint.h>
/* Тіньовий буфер консолі 80x25: у текстовому режимі дзеркалиться у VGA, у графічному
 * його малює вікно "Термінал". Клітинка зберігає кодову точку Unicode. */
#define CON_W 80
#define CON_H 25
struct cell { uint16_t cp; uint8_t attr; };
const struct cell *con_cell(int x, int y);
void con_cursor(int *x, int *y);
int  con_take_dirty(void);                              /* 1, якщо екран змінився з останнього виклику */
void con_set(int x, int y, uint32_t cp, uint8_t attr);
void con_repaint_text(void);                            /* перемалювати VGA-текст із буфера */
#endif
