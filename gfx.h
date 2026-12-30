#ifndef GFX_H
#define GFX_H
#include <stdint.h>
struct fbinfo { uintptr_t addr; uint32_t pitch, w, h; uint8_t bpp, type; };   /* кадровий буфер від завантажувача */
enum { GFX_OK = 0, GFX_ENODEV = -1, GFX_EFORMAT = -2, GFX_ENOMEM = -3, GFX_ENOPAGING = -4 };

int  gfx_init(const struct fbinfo *fb);    /* fb = 0: самі вмикаємо режим 1024x768 (Bochs/QEMU VBE), далі його можна змінити */
void gfx_exit(void);                       /* повернутись у текстовий режим (якщо можливо) */
int  gfx_can_exit(void);
/* Роздільна здатність можна змінювати на ходу лише на відеокарті з Bochs VBE (QEMU, VirtualBox) */
struct gfx_mode { uint16_t w, h; };
#define GFX_MODES 6
#define GFX_MAX_W 1920
#define GFX_MAX_H 1080
extern const struct gfx_mode gfx_modes[GFX_MODES];
int  gfx_can_set_mode(int w, int h);       /* 1 - відеокарта вміє такий режим і відеопам'яті вистачає */
int  gfx_set_mode(int w, int h);           /* GFX_OK; при помилці лишається попередній режим. Вміст екрана стирається */
int  gfx_w(void);
int  gfx_h(void);
uint32_t *gfx_surface(int *x0, int *y0, int *x1, int *y1);      /* задній буфер (gfx_w() пікселів у рядку) і поточні межі малювання */
void gfx_bounds(int x, int y, int w, int h);   /* межі кадру: поза ними не малює ніхто, навіть після gfx_noclip */
void gfx_clip(int x, int y, int w, int h);
void gfx_noclip(void);
void gfx_rect(int x, int y, int w, int h, uint32_t c);
void gfx_frame(int x, int y, int w, int h, uint32_t c);
void gfx_pixel(int x, int y, uint32_t c);
void gfx_fill(int x, int y, int w, int h, uint32_t argb);               /* прямокутник із прозорістю: 0xAARRGGBB */
void gfx_blit(int x, int y, int w, int h, const uint32_t *argb);        /* картинка w*h з прозорістю */
void gfx_glyph(int x, int y, uint32_t cp, uint32_t fg, int64_t bg);   /* bg < 0 - прозорий фон */
int  gfx_text(int x, int y, const char *utf8, uint32_t fg, int64_t bg);  /* повертає x після тексту */
int  gfx_text_w(const char *utf8);
void gfx_text_scaled(int x, int y, const char *utf8, uint32_t fg, int scale);
void gfx_save(int x, int y, int w, int h, uint32_t *buf);           /* запам'ятати пікселі заднього буфера (buf: w*h) ... */
void gfx_restore(int x, int y, int w, int h, const uint32_t *buf);  /* ... і повернути їх на місце */
void gfx_present(void);                    /* показати задній буфер на екрані */
void gfx_present_rect(int x, int y, int w, int h);                  /* показати лише частину */
#endif
