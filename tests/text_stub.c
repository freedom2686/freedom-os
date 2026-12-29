/* Шрифт для перевірок розкладки: кожен символ завширшки пів розміру, тож позиції легко порахувати в голові
 * (16 px: символ 8 x 16, базова лінія 13, рядок 18). Справжні шрифти перевіряє test_text.c. */
#include "../text.h"
int  txt_adv(int fl, int size, uint32_t cp) { (void)fl; (void)cp; return size * 32; }
int  txt_width(int fl, int size, const char *s, uint32_t n) { int k = 0; for (uint32_t i = 0; i < n; i++) k += (s[i] & 0xC0) != 0x80; return k * txt_adv(fl, size, 0); }
int  txt_has(uint32_t cp) { return cp >= 32 && cp < 0x2E80 && cp != 0x200B; }
void txt_metrics(int fl, int size, int *asc, int *desc, int *line) { (void)fl; *asc = size * 13 / 16; *desc = size - *asc; *line = size * 18 / 16; }
int  txt_draw(int x, int base, const char *s, uint32_t n, int fl, int size, int ls, int ws, txt_put put, void *u) { (void)base; (void)ls; (void)ws; (void)put; (void)u; return x + txt_width(fl, size, s, n) / 64; }
void txt_flush(void) { }
