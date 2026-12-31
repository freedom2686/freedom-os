#ifndef UI_H
#define UI_H
/* Спільний вигляд стільниці й програм: текст, кнопки, картки, значки, вказівники, буфер обміну.
 * Малювати може лише задача стільниці, у межах gfx_clip. Кольори - 0xRRGGBB, де сказано argb - з прозорістю. */
#include <stdint.h>
#include "gfx.h"
#include "img.h"

#define UI_INK    0x1E293B
#define UI_DIM    0x64748B
#define UI_FAINT  0xA3AFC0
#define UI_LINE   0xD9E0EA
#define UI_PANEL  0xF4F6FA
#define UI_ACCENT 0x2563EB
#define UI_GREEN  0x15803D
#define UI_RED    0xDC2626

extern int ui_font;                                       /* 0 (Roboto), TF_FIXEL або TF_ARSENAL */
int  ui_text(int x, int base, const char *s, int size, int bold, uint32_t c);      /* base - базова лінія; повертає x після тексту */
int  ui_text_w(const char *s, int size, int bold);
int  ui_text_fit(int x, int base, int maxw, const char *s, int size, int bold, uint32_t c);      /* не вміщається - з "..." */
int  ui_mid(int y, int h, int size);                      /* базова лінія, за якої текст стоїть посередині висоти h */
void ui_round(int x, int y, int w, int h, int r, uint32_t argb);
void ui_card(int x, int y, int w, int h, int r, uint32_t fill, uint32_t border);
enum { UB_PLAIN, UB_ACCENT, UB_DANGER, UB_FLAT };
void ui_button(int x, int y, int w, int h, const char *s, int kind, int enabled);
void ui_input(int x, int y, int w, int h, const char *s, int focus);      /* поле вводу з курсором у кінці */
void ui_blit(int x, int y, const struct bitmap *b);

enum { IC_TERM, IC_FILES, IC_NOTES, IC_BROWSER, IC_NET, IC_ABOUT, IC_CALC, IC_PAINT, IC_LOOK, IC_CLOCK, IC_DISKS, IC_POWER, IC_LOGO, IC_FOLDER, IC_DRIVE, IC_FILE, IC_IMAGE,
       IC_PEN, IC_ERASER, IC_LINE, IC_RECT, IC_OVAL, IC_FILL, IC_COUNT };
void ui_icon(int id, int x, int y, int size);
enum { CUR_ARROW, CUR_H, CUR_V, CUR_D1, CUR_D2, CUR_HAND, CUR_TEXT, CUR_CROSS, CUR_COUNT };
#define CUR_MAX 32                                        /* найбільша сторона вказівника */
const struct bitmap *ui_cursor(int kind, int *hx, int *hy);      /* hx, hy - гаряча точка */
void ui_init(void);                                       /* намалювати значки й вказівники (один раз, до запуску браузера) */

extern int  ui_caret;                                     /* малювати курсор тексту: вікно активне і зараз фаза "видно" */
extern char ui_clip[4096];                                /* буфер обміну: текст UTF-8 */
#endif
