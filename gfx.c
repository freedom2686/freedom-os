/* Графіка: режим 32 біти (типово 1024x768), задній буфер, прямокутники, текст UTF-8 растровим шрифтом.
 * Режим вмикається або через Bochs VBE (QEMU/VirtualBox, знаходимо відеокарту через PCI),
 * або береться готовий кадровий буфер, який передав GRUB (справжнє "залізо"). */
#include "gfx.h"
#include "font.h"
#include "mem.h"

static uint32_t *bb;                 /* задній буфер: w*h пікселів 0x00RRGGBB */
static uint8_t *fb;
static uint32_t fb_pitch;
static int W, H;
static int cx0, cy0, cx1, cy1;       /* прямокутник відсікання [x0,x1) x [y0,y1) */
static int bx0, by0, bx1, by1;       /* межі кадру: відсікання ніколи не виходить за них */
static int can_exit_mode;
static int bochs_mode;
static int switchable;               /* є Bochs VBE: режим можна змінювати */
static uint32_t vram;                /* відеопам'ять, байтів */

const struct gfx_mode gfx_modes[GFX_MODES] = { { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1280, 1024 }, { 1600, 900 }, { GFX_MAX_W, GFX_MAX_H } };

#ifdef GFX_FAKE_PORTS                /* тести на хості: відеокарту імітує сам тест */
void outw(uint16_t p, uint16_t v); uint16_t inw(uint16_t p); void outl(uint16_t p, uint32_t v); uint32_t inl(uint16_t p);
#else
static inline void outw(uint16_t p, uint16_t v) { __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(p)); }
static inline uint16_t inw(uint16_t p) { uint16_t v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outl(uint16_t p, uint32_t v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(p)); }
static inline uint32_t inl(uint16_t p) { uint32_t v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); return v; }
#endif

static uint32_t pci_read(int bus, int dev, int fn, int off) {
    outl(0xCF8, 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) | ((uint32_t)fn << 8) | (uint32_t)(off & 0xFC));
    return inl(0xCFC);
}

static int find_vga(uint32_t *bar0) {            /* QEMU std VGA (1234:1111) і VirtualBox (80EE:BEEF) */
    for (int dev = 0; dev < 32; dev++)
        for (int fn = 0; fn < 8; fn++) {
            uint32_t id = pci_read(0, dev, fn, 0);
            if (id == 0xFFFFFFFFu) continue;
            uint16_t ven = id & 0xFFFF, devid = id >> 16;
            if ((ven == 0x1234 && devid == 0x1111) || (ven == 0x80EE && devid == 0xBEEF)) {
                *bar0 = pci_read(0, dev, fn, 0x10) & ~0xFu;
                return 1;
            }
        }
    return 0;
}

static void vbe_w(uint16_t idx, uint16_t val) { outw(0x1CE, idx); outw(0x1CF, val); }

static uint16_t vbe_r(uint16_t idx) { outw(0x1CE, idx); return inw(0x1CF); }
static void vbe_mode(int w, int h) {             /* вимкнути, налаштувати, ввімкнути з лінійним буфером */
    vbe_w(4, 0);
    vbe_w(1, (uint16_t)w); vbe_w(2, (uint16_t)h); vbe_w(3, 32);
    vbe_w(4, 0x41);
}
static int vbe_present(void) { uint16_t id = vbe_r(0); return id >= 0xB0C4 && id <= 0xB0CF; }
static void vbe_probe(void) {
    switchable = 1;
    vram = (uint32_t)vbe_r(0x0A) * 65536u;       /* старі версії не кажуть: вважаємо, що 4 МБ */
    if (!vram) vram = 4u << 20;
}

int gfx_init(const struct fbinfo *mb) {
    uintptr_t addr; uint32_t pitch; int w, h;
    if (!paging_cr3()) return GFX_ENOPAGING;
    switchable = 0; vram = 0;
    if (mb) {
        if (mb->bpp != 32 || mb->type != 1) return GFX_EFORMAT;
        addr = mb->addr; pitch = mb->pitch; w = (int)mb->w; h = (int)mb->h;
        bochs_mode = 0; can_exit_mode = 0;
        uint32_t bar;                            /* GRUB у QEMU/VirtualBox: та сама карта, режим зможемо змінити */
        if (find_vga(&bar) && addr == bar && vbe_present()) vbe_probe();
    } else {
        uint32_t bar;
        if (!find_vga(&bar)) return GFX_ENODEV;
        if (!vbe_present()) return GFX_ENODEV;
        vbe_probe();
        w = 1024; h = 768;
        vbe_mode(w, h);
        addr = bar; pitch = (uint32_t)w * 4;
        bochs_mode = 1; can_exit_mode = 1;
    }
    uint32_t span = pitch * (uint32_t)h;
    if (switchable) {                            /* одразу відображаємо все, що знадобиться найбільшому режиму */
        uint32_t most = (uint32_t)GFX_MAX_W * GFX_MAX_H * 4;
        if (most > vram) most = vram;
        if (most > span) span = most;
    }
    for (uintptr_t a = addr & ~(FRAME_SIZE - 1); a < addr + span; a += FRAME_SIZE)
        paging_map(a, a, PAGE_WRITE);            /* кадровий буфер лежить поза RAM - відображаємо його */
    bb = kmalloc((uint32_t)w * (uint32_t)h * 4);
    if (!bb) { if (bochs_mode) vbe_w(4, 0); return GFX_ENOMEM; }
    fb = (uint8_t *)addr; fb_pitch = pitch; W = w; H = h;
    for (int i = 0; i < W * H; i++) bb[i] = 0;
    gfx_bounds(0, 0, W, H);
    return GFX_OK;
}

void gfx_exit(void) {
    if (bochs_mode) vbe_w(4, 0);                 /* назад у стандартний VGA-текст */
    if (bb) { kfree(bb); bb = 0; }
}
int gfx_can_exit(void) { return can_exit_mode; }

int gfx_can_set_mode(int w, int h) {
    if (!switchable) return 0;
    for (int i = 0; i < GFX_MODES; i++)
        if (gfx_modes[i].w == w && gfx_modes[i].h == h) return (uint32_t)w * (uint32_t)h * 4 <= vram;
    return 0;
}
int gfx_set_mode(int w, int h) {
    if (!bb || !gfx_can_set_mode(w, h)) return GFX_EFORMAT;
    if (w == W && h == H) return GFX_OK;
    uint32_t *nb = kmalloc((uint32_t)w * (uint32_t)h * 4);      /* спершу пам'ять: без неї режим не чіпаємо */
    if (!nb) return GFX_ENOMEM;
    vbe_mode(w, h);
    if (vbe_r(1) != w || vbe_r(2) != h) {                       /* карта відмовила: повертаємо як було */
        vbe_mode(W, H); fb_pitch = (uint32_t)W * 4; kfree(nb);
        return GFX_EFORMAT;
    }
    kfree(bb); bb = nb; W = w; H = h; fb_pitch = (uint32_t)w * 4;
    for (int i = 0; i < W * H; i++) bb[i] = 0;
    gfx_bounds(0, 0, W, H);
    return GFX_OK;
}
int gfx_w(void) { return W; }
int gfx_h(void) { return H; }
uint32_t *gfx_surface(int *x0, int *y0, int *x1, int *y1) { *x0 = cx0; *y0 = cy0; *x1 = cx1; *y1 = cy1; return bb; }

void gfx_bounds(int x, int y, int w, int h) {
    bx0 = x < 0 ? 0 : x; by0 = y < 0 ? 0 : y;
    bx1 = x + w > W ? W : x + w; by1 = y + h > H ? H : y + h;
    gfx_noclip();
}
void gfx_clip(int x, int y, int w, int h) {
    cx0 = x < bx0 ? bx0 : x; cy0 = y < by0 ? by0 : y;
    cx1 = x + w > bx1 ? bx1 : x + w; cy1 = y + h > by1 ? by1 : y + h;
}
void gfx_noclip(void) { gfx_clip(0, 0, W, H); }

void gfx_rect(int x, int y, int w, int h, uint32_t c) {
    int x0 = x < cx0 ? cx0 : x, y0 = y < cy0 ? cy0 : y;
    int x1 = x + w > cx1 ? cx1 : x + w, y1 = y + h > cy1 ? cy1 : y + h;
    if (x0 >= x1) return;
    for (int j = y0; j < y1; j++) {
        uint32_t *p = bb + j * W + x0;
        size_t n = (size_t)(x1 - x0);
        if (n < 8) while (n) p[--n] = c;         /* запуск rep дорожчий за кілька записів */
        else __asm__ volatile("rep stosl" : "+D"(p), "+c"(n) : "a"(c) : "memory");
    }
}
static uint32_t blend(uint32_t d, uint32_t s, uint32_t a) {      /* два канали за одне множення; a: 0..256 */
    uint32_t rb = d & 0xFF00FF, g = d & 0x00FF00;
    rb += (((s & 0xFF00FF) - rb) * a) >> 8; g += (((s & 0x00FF00) - g) * a) >> 8;
    return (rb & 0xFF00FF) | (g & 0x00FF00);
}
void gfx_fill(int x, int y, int w, int h, uint32_t c) {
    uint32_t a = c >> 24;
    if (a == 255) { gfx_rect(x, y, w, h, c & 0xFFFFFF); return; }
    if (!a) return;
    a += a >> 7;
    int x0 = x < cx0 ? cx0 : x, y0 = y < cy0 ? cy0 : y, x1 = x + w > cx1 ? cx1 : x + w, y1 = y + h > cy1 ? cy1 : y + h;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) bb[j * W + i] = blend(bb[j * W + i], c, a);
}
void gfx_blit(int x, int y, int w, int h, const uint32_t *px) {
    int x0 = x < cx0 ? cx0 : x, y0 = y < cy0 ? cy0 : y, x1 = x + w > cx1 ? cx1 : x + w, y1 = y + h > cy1 ? cy1 : y + h;
    for (int j = y0; j < y1; j++) {
        const uint32_t *s = px + (size_t)(j - y) * (size_t)w - x;
        uint32_t *d = bb + j * W;
        for (int i = x0; i < x1; i++) { uint32_t a = s[i] >> 24; if (a == 255) d[i] = s[i] & 0xFFFFFF; else if (a) d[i] = blend(d[i], s[i], a + (a >> 7)); }
    }
}
void gfx_frame(int x, int y, int w, int h, uint32_t c) {
    gfx_rect(x, y, w, 1, c); gfx_rect(x, y + h - 1, w, 1, c);
    gfx_rect(x, y, 1, h, c); gfx_rect(x + w - 1, y, 1, h, c);
}
void gfx_pixel(int x, int y, uint32_t c) {
    if (x >= cx0 && x < cx1 && y >= cy0 && y < cy1) bb[y * W + x] = c;
}

static int glyph_index(uint32_t cp) {            /* двійковий пошук у відсортованій таблиці */
    int lo = 0, hi = FONT_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (font_cps[mid] == cp) return mid;
        if (font_cps[mid] < cp) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

void gfx_glyph(int x, int y, uint32_t cp, uint32_t fg, int64_t bg) {
    if (x >= cx1 || x + 8 <= cx0 || y >= cy1 || y + 16 <= cy0) return;
    int gi = glyph_index(cp);
    if (gi < 0) gi = glyph_index('?');
    const uint8_t *g = font_bits[gi];
    for (int r = 0; r < 16; r++) {
        int py = y + r;
        if (py < cy0 || py >= cy1) continue;
        uint8_t bits = g[r];
        for (int c = 0; c < 8; c++) {
            int px = x + c;
            if (px < cx0 || px >= cx1) continue;
            if (bits & (0x80 >> c)) bb[py * W + px] = fg;
            else if (bg >= 0) bb[py * W + px] = (uint32_t)bg;
        }
    }
}

static uint32_t u8_next(const char **pp) {       /* декодувати один символ UTF-8 */
    const uint8_t *p = (const uint8_t *)*pp;
    uint32_t cp = *p++;
    if (cp >= 0xC0 && cp < 0xE0 && (*p & 0xC0) == 0x80) { cp = ((cp & 0x1F) << 6) | (*p++ & 0x3F); }
    else if (cp >= 0xE0 && cp < 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) {
        cp = ((cp & 0x0F) << 12) | ((uint32_t)(p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2;
    } else if (cp >= 0x80) cp = '?';
    *pp = (const char *)p;
    return cp;
}

int gfx_text(int x, int y, const char *s, uint32_t fg, int64_t bg) {
    while (*s) { uint32_t cp = u8_next(&s); gfx_glyph(x, y, cp, fg, bg); x += 8; }
    return x;
}
void gfx_text_scaled(int x, int y, const char *s, uint32_t fg, int scale) {
    while (*s) {
        uint32_t cp = u8_next(&s);
        int gi = glyph_index(cp);
        if (gi >= 0)
            for (int r = 0; r < 16; r++)
                for (int c = 0; c < 8; c++)
                    if (font_bits[gi][r] & (0x80 >> c)) gfx_rect(x + c * scale, y + r * scale, scale, scale, fg);
        x += 8 * scale;
    }
}

int gfx_text_w(const char *s) {
    int n = 0;
    while (*s) { u8_next(&s); n++; }
    return n * 8;
}

void gfx_save(int x, int y, int w, int h, uint32_t *buf) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            if (x + i >= 0 && x + i < W && y + j >= 0 && y + j < H) buf[j * w + i] = bb[(y + j) * W + x + i];
}
void gfx_restore(int x, int y, int w, int h, const uint32_t *buf) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            if (x + i >= 0 && x + i < W && y + j >= 0 && y + j < H) bb[(y + j) * W + x + i] = buf[j * w + i];
}

void gfx_present_rect(int x, int y, int w, int h) {
    int x1 = x + w > W ? W : x + w, y1 = y + h > H ? H : y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (!bb || x >= x1) return;
    for (; y < y1; y++) {
        const uint32_t *src = bb + y * W + x;
        uint8_t *dst = fb + (uint32_t)y * fb_pitch + (uint32_t)x * 4;
        size_t n = (size_t)(x1 - x);
        __asm__ volatile("rep movsl" : "+S"(src), "+D"(dst), "+c"(n) : : "memory");
    }
}
void gfx_present(void) { gfx_present_rect(0, 0, W, H); }
