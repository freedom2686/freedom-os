/* Калькулятор і Freedom Draw: вікна програм. Обчислення - calc.c, запис малюнків - png.c, читання - img.c. */
#include "apps.h"
#include "ui.h"
#include "calc.h"
#include "png.h"
#include "raster.h"
#include "browser.h"                                    /* коди GK_* */
#include "fs.h"
#include "klib.h"
#include "mem.h"

static int in(int x, int y, int bx, int by, int w, int h) { return x >= bx && x < bx + w && y >= by && y < by + h; }

/* ================= калькулятор ================= */
static struct calc calc;
static int calc_hot = -1, kw = 70, kh = 50;                  /* розмір клавіші з останнього малювання */
static const char calc_keys[21] = "cb%/789*456-123+n0,=";
static const char *const calc_cap[20] = { "C", "\xE2\x86\x90", "%", "\xC3\xB7", "7", "8", "9", "\xC3\x97", "4", "5", "6", "\xE2\x88\x92", "1", "2", "3", "+", "\xC2\xB1", "0", ",", "=" };
#define CALC_TOP 108

void calc_open(void) { calc_reset(&calc); calc_hot = -1; }
static int calc_at(int x, int y) {
    x -= 10; y -= CALC_TOP;
    if (x < 0 || y < 0 || x % (kw + 6) >= kw || y % (kh + 6) >= kh) return -1;
    int c = x / (kw + 6), r = y / (kh + 6);
    return c < 4 && r < 5 ? r * 4 + c : -1;
}
void calc_draw(int cx, int cy, int cw, int ch) {
    char t[64];
    kw = (cw - 20 - 18) / 4; kh = (ch - CALC_TOP - 10 - 24) / 5;
    if (kh < 20) kh = 20;
    gfx_rect(cx, cy, cw, ch, UI_PANEL);
    ui_card(cx + 10, cy + 10, cw - 20, CALC_TOP - 22, 10, 0xFFFFFF, UI_LINE);
    int size = 34, w = ui_text_w(calc.line, 14, 0);
    if (w <= cw - 44) ui_text(cx + cw - 22 - w, cy + 36, calc.line, 14, 0, UI_DIM);
    else { const char *s = calc.line; while (*s && ui_text_w(s, 14, 0) > cw - 44) { s++; while ((*s & 0xC0) == 0x80) s++; } ui_text(cx + cw - 22 - ui_text_w(s, 14, 0), cy + 36, s, 14, 0, UI_DIM); }
    calc_show(&calc, t, sizeof t);
    while (size > 14 && (w = ui_text_w(t, size, 1)) > cw - 44) size -= 2;
    ui_text(cx + cw - 22 - w, cy + 80, t, size, 1, calc.err ? UI_RED : UI_INK);
    for (int i = 0; i < 20; i++) {
        int x = cx + 10 + i % 4 * (kw + 6), y = cy + CALC_TOP + i / 4 * (kh + 6), op = i % 4 == 3, hot = i == calc_hot, eq = i == 19, fn = i < 3 || i == 16;
        uint32_t bg = eq ? (hot ? 0x1D4ED8 : UI_ACCENT) : op ? (hot ? 0xBFDBFE : 0xDBEAFE) : fn ? (hot ? 0xD3DBE7 : 0xE5EAF2) : hot ? 0xE8EDF5 : 0xFFFFFF, fg = eq ? 0xFFFFFF : op ? 0x1D4ED8 : i == 0 ? UI_RED : UI_INK;
        ui_card(x, y, kw, kh, 10, bg, eq ? bg : op || fn ? bg : UI_LINE);
        ui_text(x + (kw - ui_text_w(calc_cap[i], 20, 0)) / 2, ui_mid(y, kh, 20), calc_cap[i], 20, 0, fg);
    }
}
void calc_press(int x, int y) { int k = calc_at(x, y); if (k >= 0) calc_key(&calc, calc_keys[k]); }
int calc_move(int x, int y) { int k = calc_at(x, y), d = k != calc_hot; calc_hot = k; return d; }
void calc_input(uint8_t b) {
    if (b == GK_COPY) { calc_copy(); return; }
    if (b == GK_PASTE) { calc_insert(); return; }
    calc_key(&calc, b == '\n' ? '=' : b == 0x08 ? 'b' : b == 27 ? 'c' : b == 'x' || b == 'X' ? '*' : b == ':' ? '/' : (b >= '0' && b <= '9') || b == '+' || b == '-' || b == '*' || b == '/' || b == '=' || b == '%' || b == ',' || b == '.' ? (char)b : 0);
}
void calc_copy(void) { calc_plain(&calc, ui_clip, sizeof ui_clip); }
void calc_insert(void) { calc_paste(&calc, ui_clip); }

/* ================= Freedom Draw ================= */
#define PIX ((size_t)DRAW_W * DRAW_H)
#define UNDO 6
enum { T_PEN, T_ERASE, T_LINE, T_RECT, T_OVAL, T_FILL, TOOLS };
static uint32_t *sheet, *undo[UNDO];                         /* undo[0] - найсвіжіша копія */
static uint8_t *mask;                                        /* найбільше покриття пікселя від початку дії: стики відрізків не темнішають */
static int nundo, tool, width = 1, color, dirty, hold, sx, sy, px, py, shown[4];      /* hold: кнопку натиснуто над аркушем; shown - ділянка попереднього контуру фігури */
static char dpath[FS_PATH_MAX], note[64]; static int bad;
static const uint8_t radius[4] = { 1, 3, 6, 12 };
static const uint32_t pal[18] = { 0x111827, 0x6B7280, 0xD1D5DB, 0xFFFFFF, 0x7F1D1D, 0xEF4444, 0xF97316, 0xFACC15, 0x84CC16, 0x16A34A, 0x14B8A6, 0x38BDF8, 0x2563EB, 0x1E3A8A, 0x8B5CF6, 0xEC4899, 0xFDBA74, 0x92400E };
#define BAR 48                                               /* панель інструментів */
#define SHEET_X 12
#define SHEET_Y (BAR + 44)

int is_picture(const char *n) {
    static const char *const ext[] = { ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".webp", ".ico" };
    uint32_t l = (uint32_t)strlen(n);
    for (int i = 0; i < 7; i++) { uint32_t k = (uint32_t)strlen(ext[i]); if (l > k && ks_ieqn(n + l - k, ext[i], k)) return 1; }
    return 0;
}
static void say(const char *s, int err) { ks_cpy(note, s, sizeof note); bad = err; }
static void snapshot(void) {                                 /* перед кожною дією */
    uint32_t *b = nundo == UNDO ? undo[--nundo] : kmalloc((uint32_t)PIX * 4);
    if (!b) { if (!nundo) return; b = undo[--nundo]; }       /* пам'яті обмаль: забуваємо найдавнішу */
    memmove(undo + 1, undo, (size_t)nundo * sizeof undo[0]);
    memcpy(b, sheet, PIX * 4);
    undo[0] = b; nundo++;
}
void draw_close(void) { kfree(sheet); kfree(mask); sheet = 0; mask = 0; while (nundo) kfree(undo[--nundo]); hold = 0; }
int draw_open(const char *path) {
    draw_close();
    if (!(sheet = kmalloc((uint32_t)PIX * 4)) || !(mask = kmalloc((uint32_t)PIX))) { draw_close(); return -1; }
    for (size_t i = 0; i < PIX; i++) sheet[i] = 0xFFFFFF;
    dpath[0] = 0; note[0] = 0; dirty = 0; tool = T_PEN;
    if (!path) return 0;
    const struct fs_node *n = fs_get(fs_resolve(0, path));
    uint8_t *d = 0; uint32_t len = 0;
    uint32_t f = irq_save();                                 /* файл міг би змінити термінал, поки розпаковуємо */
    if (n && n->type == FS_FILE && n->size && (d = kmalloc(n->size))) memcpy(d, n->data, len = n->size);
    irq_restore(f);
    struct image *im = d ? kmalloc(sizeof *im) : 0;
    if (im && !img_decode(d, len, 0, 0, im)) {
        int w = im->fr[0]->w, h = im->fr[0]->h;
        if (w > DRAW_W || h > DRAW_H) { if (w * DRAW_H > h * DRAW_W) { h = (int)((int64_t)h * DRAW_W / w); w = DRAW_W; } else { w = (int)((int64_t)w * DRAW_H / h); h = DRAW_H; } }
        struct bitmap *b = bm_scale(im->fr[0], w < 1 ? 1 : w, h < 1 ? 1 : h);
        for (int y = 0; b && y < b->h; y++) for (int x = 0; x < b->w; x++) {
            uint32_t p = b->px[y * b->w + x], a = p >> 24, o = 0;
            for (int s = 0; s < 24; s += 8) o |= ((p >> s & 255) * a + 255 * (255 - a)) / 255 << s;
            sheet[y * DRAW_W + x] = o;
        }
        bm_unref(b); img_free(im);
        ks_cpy(dpath, path, sizeof dpath);
        uint32_t l = (uint32_t)strlen(dpath);                /* зберігаємо лише в PNG: для інших форматів - новий файл */
        if (l < 4 || !ks_ieqn(dpath + l - 4, ".png", 4) || im->w > DRAW_W || im->h > DRAW_H) dpath[0] = 0;
    } else say("Не вдалося відкрити картинку", 1);
    kfree(im); kfree(d);
    return 0;
}
const char *draw_title(void) { return dpath[0] ? dpath : "новий малюнок"; }

static void save(void) {
    uint32_t n; uint8_t *p = png_encode(sheet, DRAW_W, DRAW_H, &n);
    if (!p) { say("Не вистачає пам'яті", 1); return; }
    if (!dpath[0]) for (uint32_t i = 1; i < 100; i++) {
        ks_cpy(dpath, "/home/user/малюнок-", sizeof dpath); ks_catu(dpath, i, sizeof dpath); ks_cat(dpath, ".png", sizeof dpath);
        if (fs_resolve(0, dpath) < 0) break;
    }
    int e = n > FS_MAX_FILE ? FS_ENOSPC : fs_write_path(0, dpath, p, n, 0);
    kfree(p);
    if (e < 0) { say(n > FS_MAX_FILE ? "Малюнок завеликий для файлу" : "Не вдалося зберегти", 1); return; }
    dirty = 0; say("Збережено", 0);
}
void draw_action(int a) {
    note[0] = 0;
    if (!sheet) return;
    hold = 0;
    if (a == DM_UNDO) { if (nundo) { kfree(sheet); sheet = undo[0]; memmove(undo, undo + 1, (size_t)--nundo * sizeof undo[0]); } }
    else if (a == DM_SAVE) save();
    else { snapshot(); for (size_t i = 0; i < PIX; i++) sheet[i] = 0xFFFFFF; dirty = 1; if (a == DM_NEW) dpath[0] = 0; }
}

static void grow(int *b, int x, int y, int r) { if (x - r < b[0]) b[0] = x - r; if (y - r < b[1]) b[1] = y - r; if (x + r > b[2]) b[2] = x + r; if (y + r > b[3]) b[3] = y + r; }
static uint32_t mix(uint32_t d, uint32_t s, uint32_t a) { uint32_t o = 0; for (int k = 0; k < 24; k += 8) o |= ((d >> k & 255) * (255 - a) + (s >> k & 255) * a + 127) / 255 << k; return o; }
/* Згладжений відрізок із круглими кінцями, координати в 1/256 пікселя: покриття - за відстанню пікселя до відрізка */
static void stroke(int x0, int y0, int x1, int y1, int r, uint32_t c) {
    int64_t dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy, lim = (int64_t)((r + 1) * 256) * ((r + 1) * 256);
    int a = ((x0 < x1 ? x0 : x1) >> 8) - r - 1, b = ((x0 > x1 ? x0 : x1) >> 8) + r + 2, t = ((y0 < y1 ? y0 : y1) >> 8) - r - 1, e = ((y0 > y1 ? y0 : y1) >> 8) + r + 2;
    const uint32_t *base = nundo ? undo[0] : sheet;          /* аркуш до початку дії */
    if (a < 0) a = 0;
    if (t < 0) t = 0;
    if (b >= DRAW_W) b = DRAW_W - 1;
    if (e >= DRAW_H) e = DRAW_H - 1;
    for (int y = t; y <= e; y++) for (int x = a; x <= b; x++) {
        int64_t qx = x * 256 - x0, qy = y * 256 - y0, k = l2 ? (qx * dx + qy * dy) * 65536 / l2 : 0;
        if (k < 0) k = 0;
        if (k > 65536) k = 65536;
        int64_t ex = qx - dx * k / 65536, ey = qy - dy * k / 65536, d2 = ex * ex + ey * ey;
        if (d2 >= lim) continue;
        int cov = r * 256 + 128 - (int)isqrt32((uint32_t)d2), q = y * DRAW_W + x;
        if (cov > 255) cov = 255;
        if (cov <= mask[q]) continue;
        mask[q] = (uint8_t)cov;
        sheet[q] = mix(base[q], c, (uint32_t)cov);
    }
}
static void line(int x0, int y0, int x1, int y1, int r, uint32_t c) { stroke(x0 * 256, y0 * 256, x1 * 256, y1 * 256, r, c); }
static void shape(int x0, int y0, int x1, int y1) {
    int r = radius[width]; uint32_t c = pal[color];
    if (tool == T_LINE) line(x0, y0, x1, y1, r, c);
    else if (tool == T_RECT) { line(x0, y0, x1, y0, r, c); line(x1, y0, x1, y1, r, c); line(x1, y1, x0, y1, r, c); line(x0, y1, x0, y0, r, c); }
    else {                                                   /* еліпс - 72 відрізки, поворот на 5 градусів */
        int64_t cx = (x0 + x1) * 128, cy = (y0 + y1) * 128, rx = (x1 - x0) * 128, ry = (y1 - y0) * 128, u = 1 << 24, v = 0;
        int ax = x1 * 256, ay = (int)cy;
        for (int i = 1; i <= 72; i++) {
            int64_t nu = (u * 16713374 - v * 1462231) >> 24; v = (u * 1462231 + v * 16713374) >> 24; u = nu;
            int bx = i == 72 ? x1 * 256 : (int)(cx + ((rx * u) >> 24)), by = i == 72 ? (int)cy : (int)(cy + ((ry * v) >> 24));
            stroke(ax, ay, bx, by, r, c);
            ax = bx; ay = by;
        }
    }
}
static int close_to(uint32_t a, uint32_t b) { for (int s = 0; s < 24; s += 8) { int d = (int)(a >> s & 255) - (int)(b >> s & 255); if (d > 48 || d < -48) return 0; } return 1; }
/* Згладжений край фігури: p - суміш старого кольору заливки from і контуру o; замінюємо в ній лише from */
static uint32_t recolor(uint32_t p, uint32_t from, uint32_t o, uint32_t c) {
    int best = 0, t = 0;
    for (int s = 0; s < 24; s += 8) {
        int f = (int)(from >> s & 255), g = (int)(o >> s & 255), d = f > g ? f - g : g - f;
        if (d > best) { best = d; t = ((int)(p >> s & 255) - g) * 255 / (f - g); }
    }
    return best < 16 || t <= 0 ? p : mix(o, c, t > 255 ? 255 : (uint32_t)t);
}
static void flood(int x, int y) {
    uint32_t from = sheet[y * DRAW_W + x], c = pal[color], n = 0, cap = (uint32_t)PIX;
    const uint32_t *base = nundo ? undo[0] : sheet;
    int32_t *st = kmalloc(cap * 4); uint8_t *seen = kmalloc((uint32_t)PIX);
    if (!st || !seen) { kfree(st); kfree(seen); say("Не вистачає пам'яті", 1); return; }
    memset(seen, 0, PIX);
    st[n++] = y * DRAW_W + x; seen[y * DRAW_W + x] = 1;
    while (n) {
        int32_t i = st[--n]; int X = i % DRAW_W, Y = i / DRAW_W;
        static const int8_t d[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int k = 0; k < 4; k++) {
            int a = X + d[k][0], b = Y + d[k][1], q = b * DRAW_W + a;
            if (a < 0 || b < 0 || a >= DRAW_W || b >= DRAW_H || seen[q]) continue;
            seen[q] = 1;                                     /* кожен піксель потрапляє в стек не більше разу */
            if (close_to(base[q], from)) { st[n++] = q; continue; }
            int fx = a + d[k][0], fy = b + d[k][1];          /* сусід далі від заливки - вже чистий контур */
            if (fx >= 0 && fy >= 0 && fx < DRAW_W && fy < DRAW_H) sheet[q] = recolor(base[q], from, base[fy * DRAW_W + fx], c);
        }
        sheet[i] = c;
    }
    kfree(st); kfree(seen);
}

static const char *const tips[TOOLS] = { "Олівець", "Гумка", "Лінія", "Прямокутник", "Еліпс", "Заливка" };
static int bar_at(int x, int y, int *what) {                 /* елемент панелей: what 0 інструмент, 1 товщина, 2 кнопка, 3 колір */
    if (in(x, y, 10, 7, TOOLS * 38, 34) && (x - 10) % 38 < 34) { *what = 0; return (x - 10) / 38; }
    if (in(x, y, 252, 7, 4 * 32, 34) && (x - 252) % 32 < 30) { *what = 1; return (x - 252) / 32; }
    if (in(x, y, 394, 9, 3 * 90, 30) && (x - 394) % 90 < 84) { *what = 2; return (x - 394) / 90; }
    if (in(x, y, 12, BAR + 8, 18 * 28, 26) && (x - 12) % 28 < 26) { *what = 3; return (x - 12) / 28; }
    return -1;
}
void draw_draw(int cx, int cy, int cw, int ch) {
    int x0, y0, x1, y1; uint32_t *bb = gfx_surface(&x0, &y0, &x1, &y1);
    gfx_rect(cx, cy, cw, ch, 0xDDE3EC);
    gfx_rect(cx, cy, cw, BAR, 0xFFFFFF);
    gfx_rect(cx, cy + BAR, cw, 1, UI_LINE);
    for (int i = 0; i < TOOLS; i++) { if (i == tool) ui_round(cx + 10 + i * 38, cy + 7, 34, 34, 9, 0xFFDBEAFE); ui_icon(IC_PEN + i, cx + 16 + i * 38, cy + 13, 22); }
    for (int i = 0; i < 4; i++) { int d = radius[i] + 3; if (i == width) ui_round(cx + 252 + i * 32, cy + 7, 30, 34, 9, 0xFFDBEAFE); ui_round(cx + 267 + i * 32 - d, cy + 24 - d, d * 2, d * 2, d, 0xFF334155); }
    ui_button(cx + 394, cy + 9, 84, 30, "Скасувати", UB_PLAIN, nundo > 0); ui_button(cx + 484, cy + 9, 84, 30, "Очистити", UB_PLAIN, 1); ui_button(cx + 574, cy + 9, 84, 30, "Зберегти", UB_ACCENT, 1);
    for (int i = 0; i < 18; i++) {
        if (i == color) ui_round(cx + 10 + i * 28, cy + BAR + 6, 30, 30, 9, 0xFF000000u | UI_ACCENT);
        ui_card(cx + 12 + i * 28, cy + BAR + 8, 26, 26, 7, pal[i], i == color ? 0xFFFFFF : 0xB8C2D0);
    }
    const char *s = note[0] ? note : tips[tool];
    ui_text_fit(cx + 528, cy + BAR + 26, cw - 536, s, 14, 0, note[0] ? (bad ? UI_RED : UI_GREEN) : UI_DIM);
    if (!sheet) return;
    int sx0 = cx + SHEET_X, sy0 = cy + SHEET_Y;
    gfx_rect(sx0 - 1, sy0 - 1, DRAW_W + 2, DRAW_H + 2, 0xB8C2D0);
    for (int y = sy0 > y0 ? sy0 : y0; y < y1 && y < sy0 + DRAW_H; y++) {
        int a = sx0 > x0 ? sx0 : x0, b = sx0 + DRAW_W < x1 ? sx0 + DRAW_W : x1;
        if (a < b) memcpy(bb + (size_t)y * (size_t)gfx_w() + a, sheet + (size_t)(y - sy0) * DRAW_W + (a - sx0), (size_t)(b - a) * 4);
    }
}
int draw_on_sheet(int x, int y) { return hold || in(x, y, SHEET_X, SHEET_Y, DRAW_W, DRAW_H); }
void draw_press(int x, int y) {
    int what, k = bar_at(x, y, &what);
    note[0] = 0;
    if (!sheet) return;
    if (k >= 0) {
        if (what == 0) tool = k; else if (what == 1) width = k; else if (what == 2) draw_action(k); else { color = k; if (tool == T_ERASE) tool = T_PEN; }
        return;
    }
    if (!in(x, y, SHEET_X, SHEET_Y, DRAW_W, DRAW_H)) return;
    sx = px = x - SHEET_X; sy = py = y - SHEET_Y;
    snapshot(); dirty = 1;
    if (tool == T_FILL) { flood(sx, sy); return; }
    memset(mask, 0, PIX);
    hold = 1; shown[0] = shown[2] = sx; shown[1] = shown[3] = sy;
    if (tool <= T_ERASE) line(sx, sy, sx, sy, tool == T_ERASE ? radius[width] + 4 : radius[width], tool == T_ERASE ? 0xFFFFFF : pal[color]);
}
int draw_move(int x, int y, int down, int *r) {
    if (!hold || !down || !sheet) return 0;
    x -= SHEET_X; y -= SHEET_Y;
    x = x < -200 ? -200 : x > DRAW_W + 200 ? DRAW_W + 200 : x; y = y < -200 ? -200 : y > DRAW_H + 200 ? DRAW_H + 200 : y;
    if (x == px && y == py) return 0;
    int b[4] = { x, y, x, y }, rad = radius[width] + 7;
    if (tool <= T_ERASE) {
        line(px, py, x, y, tool == T_ERASE ? radius[width] + 4 : radius[width], tool == T_ERASE ? 0xFFFFFF : pal[color]);
        grow(b, px, py, rad); grow(b, x, y, rad);
    } else if (nundo) {                                      /* фігура тягнеться за мишею: щоразу з чистої копії */
        memcpy(sheet, undo[0], PIX * 4); memset(mask, 0, PIX);
        shape(sx, sy, x, y);
        grow(b, sx, sy, rad); grow(b, x, y, rad);
        int o[4] = { b[0], b[1], b[2], b[3] };
        for (int i = 0; i < 2; i++) { if (shown[i] < b[i]) b[i] = shown[i]; if (shown[i + 2] > b[i + 2]) b[i + 2] = shown[i + 2]; }
        memcpy(shown, o, sizeof o);
    }
    px = x; py = y;
    r[0] = b[0] + SHEET_X; r[1] = b[1] + SHEET_Y; r[2] = b[2] - b[0] + 1; r[3] = b[3] - b[1] + 1;
    return 1;
}
void draw_release(void) { hold = 0; }
void draw_input(uint8_t b) {
    if (b == GK_SAVE) draw_action(DM_SAVE); else if (b == GK_UNDO) draw_action(DM_UNDO);
    else if (b >= '1' && b <= '4') width = b - '1';
}
