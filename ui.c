/* Елементи інтерфейсу. Значки й вказівники - SVG: малюються один раз при старті стільниці. */
#include "ui.h"
#include "paint.h"
#include "text.h"
#include "svg.h"
#include "klib.h"
#include "mem.h"

int ui_font = TF_FIXEL;
char ui_clip[4096];
int  ui_caret;

static struct surf canvas(void) { struct surf s; s.px = gfx_surface(&s.x0, &s.y0, &s.x1, &s.y1); s.w = gfx_w(); return s; }
static int flags(int bold) { return ui_font | (bold ? TF_BOLD : 0); }
int ui_text(int x, int base, const char *s, int size, int bold, uint32_t c) { struct surf f = canvas(); return paint_text(&f, x, base, s, (uint32_t)strlen(s), flags(bold), size, c); }
int ui_text_w(const char *s, int size, int bold) { return (txt_width(flags(bold), size, s, (uint32_t)strlen(s)) + 63) >> 6; }
int ui_text_fit(int x, int base, int maxw, const char *s, int size, int bold, uint32_t c) {
    if (ui_text_w(s, size, bold) <= maxw) return ui_text(x, base, s, size, bold, c);
    uint32_t n = 0, k; int w = ui_text_w("...", size, bold);
    while (s[n]) {
        for (k = 1; (s[n + k] & 0xC0) == 0x80; k++) { }
        int a = (txt_width(flags(bold), size, s + n, k) + 63) >> 6;
        if (w + a > maxw) break;
        w += a; n += k;
    }
    struct surf f = canvas();
    x = paint_text(&f, x, base, s, n, flags(bold), size, c);
    return ui_text(x, base, "...", size, bold, c);
}
int ui_mid(int y, int h, int size) { int a, d, l; txt_metrics(flags(0), size, &a, &d, &l); return y + (h + a - d) / 2; }
void ui_round(int x, int y, int w, int h, int r, uint32_t argb) { struct surf s = canvas(); if (w > 0 && h > 0) paint_round(&s, x, y, w, h, r, argb); }
void ui_card(int x, int y, int w, int h, int r, uint32_t fill, uint32_t border) {
    ui_round(x, y, w, h, r, 0xFF000000u | border);
    ui_round(x + 1, y + 1, w - 2, h - 2, r > 0 ? r - 1 : 0, 0xFF000000u | fill);
}
void ui_button(int x, int y, int w, int h, const char *s, int kind, int enabled) {
    uint32_t fg = kind == UB_PLAIN || kind == UB_FLAT ? UI_INK : 0xFFFFFF;
    int r = h / 2 < 9 ? h / 2 : 9;
    if (!enabled) { ui_card(x, y, w, h, r, 0xEEF1F6, 0xE2E7EF); fg = UI_FAINT; }
    else if (kind == UB_PLAIN) ui_card(x, y, w, h, r, 0xFFFFFF, 0xC9D2DF);
    else if (kind != UB_FLAT) ui_round(x, y, w, h, r, 0xFF000000u | (kind == UB_ACCENT ? UI_ACCENT : UI_RED));
    ui_text(x + (w - ui_text_w(s, 14, 0)) / 2, ui_mid(y, h, 14), s, 14, 0, fg);
}
void ui_input(int x, int y, int w, int h, const char *s, int focus) {
    int x0, y0, x1, y1, tw = ui_text_w(s, 14, 0), tx = x + 8;
    gfx_surface(&x0, &y0, &x1, &y1);
    ui_card(x, y, w, h, 7, 0xFFFFFF, focus ? UI_ACCENT : 0xC9D2DF);
    int a = x + 6 > x0 ? x + 6 : x0, b = x + w - 6 < x1 ? x + w - 6 : x1;
    if (a >= b) return;
    gfx_clip(a, y0 > y ? y0 : y, b - a, (y1 < y + h ? y1 : y + h) - (y0 > y ? y0 : y));
    if (tw > w - 20) tx -= tw - (w - 20);
    int e = ui_text(tx, ui_mid(y, h, 14), s, 14, 0, UI_INK);
    if (focus) gfx_rect(e + 1, y + (h - 17) / 2, 1, 17, UI_INK);
    gfx_clip(x0, y0, x1 - x0, y1 - y0);
}
void ui_blit(int x, int y, const struct bitmap *b) { if (b) gfx_blit(x, y, b->w, b->h, b->px); }

/* ================= значки ================= */
#define APP(a, b, body) "<svg viewBox='0 0 48 48'><defs><linearGradient id='g' x1='0' y1='0' x2='0' y2='1'><stop offset='0' stop-color='" a "'/><stop offset='1' stop-color='" b "'/></linearGradient></defs><rect x='2' y='2' width='44' height='44' rx='11' fill='url(#g)'/>" body "</svg>"
#define LINE_ICON(body) "<svg viewBox='0 0 24 24' fill='none' stroke='#334155' stroke-width='2' stroke-linecap='round' stroke-linejoin='round'>" body "</svg>"
static const char *const icon_svg[IC_COUNT] = {
    [IC_TERM] = APP("#334155", "#0f172a", "<path d='M12 16l8 8-8 8M24 33h12' fill='none' stroke='#fff' stroke-width='4' stroke-linecap='round' stroke-linejoin='round'/>"),
    [IC_FILES] = APP("#fcd34d", "#f59e0b", "<path d='M10 16a3 3 0 0 1 3-3h7l4 4h11a3 3 0 0 1 3 3v12a3 3 0 0 1-3 3H13a3 3 0 0 1-3-3z' fill='#fff'/><path d='M10 22h28' stroke='#fbbf24' stroke-width='2'/>"),
    [IC_NOTES] = APP("#4ade80", "#16a34a", "<rect x='13' y='10' width='22' height='28' rx='3' fill='#fff'/><path d='M18 18h12M18 24h12M18 30h7' stroke='#16a34a' stroke-width='2.5' stroke-linecap='round'/>"),
    [IC_BROWSER] = APP("#60a5fa", "#2563eb", "<g fill='none' stroke='#fff' stroke-width='2.6'><circle cx='24' cy='24' r='13'/><ellipse cx='24' cy='24' rx='5.5' ry='13'/><path d='M11 24h26'/></g>"),
    [IC_NET] = APP("#38bdf8", "#0284c7", "<g fill='none' stroke='#fff' stroke-width='3.4' stroke-linecap='round'><path d='M11 21a19 19 0 0 1 26 0M16 27a12 12 0 0 1 16 0'/></g><circle cx='24' cy='33' r='3' fill='#fff'/>"),
    [IC_ABOUT] = APP("#a5b4fc", "#6366f1", "<circle cx='24' cy='15' r='2.8' fill='#fff'/><path d='M24 22v12' stroke='#fff' stroke-width='5' stroke-linecap='round'/>"),
    [IC_CALC] = APP("#fb923c", "#ea580c", "<rect x='13' y='9' width='22' height='30' rx='4' fill='#fff'/><rect x='17' y='13' width='14' height='6' rx='1.5' fill='#fdba74'/><g fill='#ea580c'><circle cx='18.5' cy='25' r='2'/><circle cx='24' cy='25' r='2'/><circle cx='29.500' cy='25' r='2'/><circle cx='18.500' cy='32' r='2'/><circle cx='24' cy='32' r='2'/><circle cx='29.500' cy='32' r='2'/></g>"),
    [IC_PAINT] = APP("#f472b6", "#a21caf", "<path d='M24 10c-8 0-14 6-14 14s6 14 13 14c3 0 4-2 3-4s0-4 3-4h4c3 0 5-2 5-6 0-8-6-14-14-14z' fill='#fff'/><circle cx='17' cy='21' r='2.500' fill='#ef4444'/><circle cx='24' cy='16.500' r='2.500' fill='#f59e0b'/><circle cx='31' cy='21' r='2.500' fill='#2563eb'/><circle cx='17' cy='29' r='2.500' fill='#16a34a'/>"),
    [IC_LOOK] = APP("#2dd4bf", "#0f766e", "<rect x='11' y='12' width='26' height='18' rx='3' fill='#fff'/><path d='M13 28l7-8 5 5 4-3 6 6z' fill='#0f766e'/><path d='M20 36h8' stroke='#fff' stroke-width='3' stroke-linecap='round'/>"),
    [IC_CLOCK] = APP("#a78bfa", "#6d28d9", "<circle cx='24' cy='24' r='13' fill='#fff'/><path d='M24 16v8l6 4' fill='none' stroke='#6d28d9' stroke-width='3' stroke-linecap='round' stroke-linejoin='round'/>"),
    [IC_DISKS] = APP("#94a3b8", "#334155", "<rect x='10' y='13' width='28' height='22' rx='4' fill='#fff'/><path d='M10 26h28' stroke='#334155' stroke-width='2.500'/><circle cx='32' cy='30.500' r='2' fill='#22c55e'/><path d='M15 30.500h9' stroke='#94a3b8' stroke-width='2.500' stroke-linecap='round'/>"),
    [IC_POWER] = APP("#f87171", "#dc2626", "<path d='M17 16a11 11 0 1 0 14 0M24 11v11' fill='none' stroke='#fff' stroke-width='3.600' stroke-linecap='round'/>"),
    [IC_LOGO] = "<svg viewBox='0 0 24 24'><path d='M3 5c5-3 8 2 18-1v7c-10 3-13-2-18 1z' fill='#3b82f6'/><path d='M3 12c5-3 8 2 18-1v7c-10 3-13-2-18 1z' fill='#fcd34d'/></svg>",
    [IC_FOLDER] = "<svg viewBox='0 0 24 24'><path d='M2 6.500A2.500 2.500 0 0 1 4.500 4h4.300l2.400 2.500h8.300A2.500 2.500 0 0 1 22 9v9a2.500 2.500 0 0 1-2.500 2.500h-15A2.500 2.500 0 0 1 2 18z' fill='#f59e0b'/><path d='M2 10h20v8a2.500 2.500 0 0 1-2.500 2.500h-15A2.500 2.500 0 0 1 2 18z' fill='#fcd34d'/></svg>",
    [IC_DRIVE] = "<svg viewBox='0 0 24 24'><rect x='2.500' y='6' width='19' height='12' rx='2.500' fill='#cbd5e1' stroke='#64748b' stroke-width='1.500'/><path d='M3 13h18' stroke='#64748b' stroke-width='1.500'/><circle cx='17.500' cy='15.500' r='1.300' fill='#22c55e'/></svg>",
    [IC_FILE] = "<svg viewBox='0 0 24 24'><path d='M5 4a2 2 0 0 1 2-2h7l5 5v13a2 2 0 0 1-2 2H7a2 2 0 0 1-2-2z' fill='#fff' stroke='#94a3b8' stroke-width='1.500'/><path d='M14 2v5h5M8.500 12h7M8.500 16h5' fill='none' stroke='#94a3b8' stroke-width='1.500'/></svg>",
    [IC_IMAGE] = "<svg viewBox='0 0 24 24'><rect x='3' y='4' width='18' height='16' rx='2.500' fill='#dbeafe' stroke='#60a5fa' stroke-width='1.500'/><circle cx='8.500' cy='9.500' r='1.800' fill='#f59e0b'/><path d='M4 18l5-5 3 3 4-5 4 5v2z' fill='#3b82f6'/></svg>",
    [IC_PEN] = LINE_ICON("<path d='M4 20l1-4L16 5l3 3L8 19z'/><path d='M14 7l3 3'/>"),
    [IC_ERASER] = LINE_ICON("<path d='M4 15l9-10 7 6-8 9H8z'/><path d='M9 10l7 6M8 20h12'/>"),
    [IC_LINE] = LINE_ICON("<path d='M5 19L19 5'/>"),
    [IC_RECT] = LINE_ICON("<rect x='4' y='6' width='16' height='12' rx='1'/>"),
    [IC_OVAL] = LINE_ICON("<ellipse cx='12' cy='12' rx='8.500' ry='6.500'/>"),
    [IC_FILL] = LINE_ICON("<path d='M5 12l7-7 7 7-7 7z' fill='#93c5fd'/><path d='M12 5L9 2M21 16c1 2 1 4-.5 4s-1.500-2 .5-4z'/>"),
};
/* ================= вказівники: темний контур, світла середина, гострі форми ================= */
#define CUR(body) "<svg viewBox='0 0 32 32' stroke-linejoin='round'>" body "</svg>"
#define ARROWS "<path d='M2 16l7-7v4.500h14V9l7 7-7 7v-4.500H9V23z' fill='#fff' stroke='#0f172a' stroke-width='1.800'/>"
static const struct { const char *svg; int hx, hy; } cur_svg[CUR_COUNT] = {
    [CUR_ARROW] = { CUR("<path d='M3 2v21.500l5.600-5 3.700 8.300 4-1.800-3.700-8.200H20z' fill='#0f172a' stroke='#fff' stroke-width='2'/>"), 2, 1 },
    [CUR_H] = { CUR(ARROWS), 12, 12 },
    [CUR_V] = { CUR("<g transform='rotate(90 16 16)'>" ARROWS "</g>"), 12, 12 },
    [CUR_D1] = { CUR("<g transform='rotate(45 16 16)'>" ARROWS "</g>"), 12, 12 },
    [CUR_D2] = { CUR("<g transform='rotate(-45 16 16)'>" ARROWS "</g>"), 12, 12 },
    [CUR_HAND] = { CUR("<path d='M11 15V5.500a2.300 2.300 0 0 1 4.600 0V12a2.200 2.200 0 0 1 4.300.500 2.200 2.200 0 0 1 4 1 2 2 0 0 1 3.600 1.300V21c0 5-3 8-8 8h-2.500c-3 0-5-1.500-6.500-4L6 18.500c-1.500-2.500 1.500-4.500 3.200-2.500z' fill='#fff' stroke='#0f172a' stroke-width='1.800'/>"), 10, 2 },
    [CUR_TEXT] = { CUR("<path d='M11 5c3 0 5 1 5 3 0-2 2-3 5-3M16 8v16M11 27c3 0 5-1 5-3 0 2 2 3 5 3' fill='none' stroke='#fff' stroke-width='4.500' stroke-linecap='round'/><path d='M11 5c3 0 5 1 5 3 0-2 2-3 5-3M16 8v16M11 27c3 0 5-1 5-3 0 2 2 3 5 3' fill='none' stroke='#0f172a' stroke-width='2' stroke-linecap='round'/>"), 12, 12 },
    [CUR_CROSS] = { CUR("<path d='M16 3v9M16 20v9M3 16h9M20 16h9' stroke='#fff' stroke-width='4.500' stroke-linecap='round'/><path d='M16 3v9M16 20v9M3 16h9M20 16h9' stroke='#0f172a' stroke-width='2' stroke-linecap='round'/>"), 12, 12 },
};
#define CUR_SIZE 24
static struct bitmap *big[IC_COUNT], *cur[CUR_COUNT];        /* big - 72 px, звідки беруться всі розміри */
static struct { int id, size; struct bitmap *b; } small[64];
static int nsmall, inited;

void ui_init(void) {
    if (inited) return;
    inited = 1;
    for (int i = 0; i < IC_COUNT; i++) big[i] = svg_draw((const uint8_t *)icon_svg[i], (uint32_t)strlen(icon_svg[i]), 72, 72);
    for (int i = 0; i < CUR_COUNT; i++) cur[i] = svg_draw((const uint8_t *)cur_svg[i].svg, (uint32_t)strlen(cur_svg[i].svg), CUR_SIZE, CUR_SIZE);
}
void ui_icon(int id, int x, int y, int size) {
    if (id < 0 || id >= IC_COUNT) return;
    if (!big[id]) { ui_round(x, y, size, size, size / 4, 0xFF94A3B8); return; }      /* забракло пам'яті */
    for (int i = 0; i < nsmall; i++) if (small[i].id == id && small[i].size == size) { ui_blit(x, y, small[i].b); return; }
    struct bitmap *b = bm_scale(big[id], size, size);
    if (!b) return;
    ui_blit(x, y, b);
    if (nsmall < 64) { small[nsmall].id = id; small[nsmall].size = size; small[nsmall++].b = b; } else bm_unref(b);
}
const struct bitmap *ui_cursor(int k, int *hx, int *hy) { *hx = cur_svg[k].hx; *hy = cur_svg[k].hy; return cur[k]; }
