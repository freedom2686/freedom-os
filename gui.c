/* Графічна стільниця Freedom OS: вікна, миша, панель завдань і прості програми.
 * Працює як задача ядра: миша й клавіатура будять її одразу, решту змін вона перевіряє ~50 разів
 * на секунду. Перемальовує лише змінені ділянки (damage), а курсор накладає поверх готового кадру. */
#include <stdint.h>
#include "gui.h"
#include "gfx.h"
#include "console.h"
#include "sched.h"
#include "fs.h"
#include "mem.h"
#include "ata.h"
#include "persist.h"
#include "net.h"
#include "browser.h"

extern int gui_active;
extern uint32_t sys_ram_kb;
void sys_reboot(void);                          /* kernel.c */
int sys_shell_cwd(void);                        /* kernel.c: каталог терміналу (його не можна видаляти) */
void sys_autosync(void);                        /* kernel.c: записати змінені файли на диск */

static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }

#define TITLE_H 24
#define TASK_H  32
#define MAXW    8
#define TERM_W  (CON_W * 8)
#define TERM_H  (CON_H * 16)
#define MENU_W  210
#define MENU_ITEM 28
#define MENU_N  7
#define MENU_H  (MENU_N * MENU_ITEM + 8)
#define BTN_X   4
#define SHADOW  5                               /* тінь вікна: на стільки вона виступає праворуч і вниз */
#define NET_X   232                             /* індикатор мережі: відступ від правого краю */

#define C_WHITE   0xFFFFFF
#define C_TITLE_F 0x2D6CDF
#define C_TITLE_U 0x586075
#define C_TASK    0x14213D
#define C_BTN     0x3D5A80
#define C_BTN_ACT 0x3A86FF

static const uint32_t vga_pal[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

/* ================= PS/2 миша ================= */
static volatile int mx = 512, my = 384, mbtn = 0, mwheel = 0;
static volatile int press = 0, press_x, press_y;       /* натискання, яке стільниця ще не обробила: короткий клік міг би загубитись між кадрами */
static volatile int gui_tid = -1;                      /* задача стільниці: її будять миша і клавіатура */
static int mouse_cycle = 0, mouse_ready = 0;
static int mouse_len = 3;                       /* 4, якщо є коліщатко */
static uint8_t mouse_pkt[4];
void mouse_set_wheel(int on) { mouse_len = on ? 4 : 3; }

void sys_mouse_enable(void);                    /* kernel.c: безпечна ініціалізація i8042 і миші */
static void mouse_init(void) {
    if (mouse_ready) return;
    sys_mouse_enable();
    mouse_ready = 1;
}
void mouse_byte(uint8_t b) {                    /* викликається з i8042_service (kernel.c) */
    if (!gui_active) return;
    if (mouse_cycle == 0 && !(b & 0x08)) return;   /* перший байт пакета завжди має біт 3 - ресинхронізація */
    mouse_pkt[mouse_cycle++] = b;
    if (mouse_cycle < mouse_len) return;
    mouse_cycle = 0;
    if (mouse_pkt[0] & 0xC0) return;               /* переповнення */
    int dx = mouse_pkt[1], dy = mouse_pkt[2];
    if (mouse_pkt[0] & 0x10) dx -= 256;
    if (mouse_pkt[0] & 0x20) dy -= 256;
    int w = gfx_w(), h = gfx_h();
    int nx = mx + dx, ny = my - dy;
    mx = nx < 0 ? 0 : (nx >= w ? w - 1 : nx);
    my = ny < 0 ? 0 : (ny >= h ? h - 1 : ny);
    if ((mouse_pkt[0] & 1) && !(mbtn & 1)) { press = 1; press_x = mx; press_y = my; }
    mbtn = mouse_pkt[0] & 7;
    if (mouse_len == 4) mwheel += (int8_t)(mouse_pkt[3] << 4) >> 4;       /* молодші 4 біти зі знаком */
    sched_wake(gui_tid, 1);
}

/* ================= клавіатура для вікон ================= */
static volatile uint8_t gk[64];
static volatile uint32_t gk_h = 0, gk_t = 0;
void gui_key_push(uint8_t b) {
    uint32_t n = (gk_h + 1) % 64;
    if (n != gk_t) { gk[gk_h] = b; gk_h = n; }
    sched_wake(gui_tid, 1);
}
static int gk_pop(void) {
    if (gk_h == gk_t) return -1;
    uint8_t b = gk[gk_t];
    gk_t = (gk_t + 1) % 64;
    return b;
}

/* ================= рядки ================= */
static char *scat(char *d, const char *s) {       /* дописати s у кінець d, повернути кінець */
    while (*d) d++;
    while ((*d = *s++)) d++;
    return d;
}
static void u2s(uint32_t v, char *out) {
    char t[11]; int n = 0;
    if (!v) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + v % 10); v /= 10; }
    int k = 0;
    while (n) out[k++] = t[--n];
    out[k] = 0;
}
static void hms(uint32_t secs, char *out) {
    uint32_t h = secs / 3600, m = secs / 60 % 60, s = secs % 60;
    out[0] = (char)('0' + h / 10 % 10); out[1] = (char)('0' + h % 10); out[2] = ':';
    out[3] = (char)('0' + m / 10); out[4] = (char)('0' + m % 10); out[5] = ':';
    out[6] = (char)('0' + s / 10); out[7] = (char)('0' + s % 10); out[8] = 0;
}

/* ================= вікна ================= */
enum { K_TERM, K_FILES, K_NOTES, K_BROWSER, K_NET, K_ABOUT };
struct win {
    int used, kind, x, y, w, h;
    int sel, dir;                       /* файли: вибраний рядок, поточний каталог */
    uint32_t click_tick; int click_item;
    char path[FS_PATH_MAX];             /* блокнот: шлях до файлу */
    char text[4096]; int len;
    char msg[64];                       /* короткий статус під панеллю кнопок */
    int msg_err;                        /* 1 - показати червоним */
    int fmode, fdel, flen, fskip;       /* "Файли": 0 звичайний, 1 новий файл, 2 нова папка, 3 підтвердження видалення */
    char finput[FS_NAME_MAX + 2];
    int maximized, minimized;           /* стан вікна */
    int rx, ry, rw, rh;                 /* розмір до розгортання */
    int minw, minh;                     /* мінімальний розмір */
};
static struct win wins[MAXW];
static int zo[MAXW], nz = 0;            /* порядок вікон знизу вгору */
static int menu_open = 0, menu_hover = -1, drag = -1, drag_dx = 0, drag_dy = 0, gui_quit = 0;

/* зміна розміру: за які краї тягнемо, початкові розміри і позиція курсору */
enum { E_L = 1, E_R = 2, E_T = 4, E_B = 8 };
enum { CUR_ARROW, CUR_H, CUR_V, CUR_D1, CUR_D2 };
#define EDGE 5
static int rs_win = -1, rs_edges = 0, rs_mx = 0, rs_my = 0, rs_x = 0, rs_y = 0, rs_w = 0, rs_h = 0;
static uint32_t title_tick = 0;
static int title_id = -1;

static const char *kind_name(int k) {
    static const char *const n[] = { "Термінал", "Файли", "Блокнот", "Браузер", "Мережа", "Про систему" };
    return n[k];
}

static void raise_win(int id) {
    int pos = -1;
    for (int i = 0; i < nz; i++) if (zo[i] == id) pos = i;
    if (pos < 0) return;
    for (int i = pos; i < nz - 1; i++) zo[i] = zo[i + 1];
    zo[nz - 1] = id;
}

static int focus_id(void) {
    for (int k = nz - 1; k >= 0; k--) if (!wins[zo[k]].minimized) return zo[k];
    return -1;
}

static void notes_load(struct win *w) {
    w->len = 0;
    int idx = fs_resolve(0, w->path);
    if (idx < 0) return;
    const struct fs_node *n = fs_get(idx);
    if (!n || n->type != FS_FILE) return;
    uint32_t f = irq_save();
    int len = n->size < 4095 ? (int)n->size : 4095;
    for (int i = 0; i < len; i++) w->text[i] = (char)n->data[i];
    w->len = len;
    irq_restore(f);
}

static void win_close(int id);
static int win_open(int kind, const char *path) {
    if (kind != K_FILES && kind != K_NOTES)                    /* решта вікон - по одному */
        for (int i = 0; i < MAXW; i++)
            if (wins[i].used && wins[i].kind == kind) { wins[i].minimized = 0; raise_win(i); return i; }
    int id = -1;
    for (int i = 0; i < MAXW; i++) if (!wins[i].used) { id = i; break; }
    if (id < 0) return -1;
    struct win *w = &wins[id];
    int off = 24 * (nz % 6);
    w->used = 1; w->kind = kind; w->sel = -1; w->dir = 0;
    w->click_tick = 0; w->click_item = -1; w->len = 0; w->text[0] = 0; w->msg[0] = 0; w->path[0] = 0;
    w->maximized = 0; w->minimized = 0;
    w->msg_err = 0; w->fmode = 0; w->fdel = 0; w->flen = 0; w->fskip = 0; w->finput[0] = 0;
    switch (kind) {
    case K_TERM:  w->x = 24 + off;  w->y = 14 + off;  w->w = TERM_W + 2; w->h = TERM_H + TITLE_H + 1; w->minw = 240; w->minh = 120; break;
    case K_FILES: w->x = 110 + off; w->y = 50 + off;  w->w = 440; w->h = 380; w->minw = 400; w->minh = 200; break;
    case K_NOTES: w->x = 150 + off; w->y = 80 + off;  w->w = 540; w->h = 380; w->minw = 320; w->minh = 180; break;
    case K_BROWSER: w->x = 60 + off; w->y = 24 + off; w->w = 820; w->h = 620; w->minw = 480; w->minh = 240; break;
    case K_NET:   w->x = 200 + off; w->y = 60 + off;  w->w = 580; w->h = 440; w->minw = 560; w->minh = 360; netui_open(); break;
    default:      w->x = 330;       w->y = 130;       w->w = 390; w->h = 260; w->minw = 320; w->minh = 200; break;
    }
    if (kind == K_NOTES) {
        scat(scat(w->path, ""), path ? path : "/home/user/untitled.txt");
        notes_load(w);
    }
    zo[nz++] = id;
    if (kind == K_BROWSER && browser_open()) { win_close(id); return -1; }
    return id;
}

static void win_close(int id) {
    int pos = -1;
    for (int i = 0; i < nz; i++) if (zo[i] == id) pos = i;
    if (pos >= 0) { for (int i = pos; i < nz - 1; i++) zo[i] = zo[i + 1]; nz--; }
    wins[id].used = 0;
    if (drag == id) drag = -1;
    if (rs_win == id) rs_win = -1;
}

int gui_focus_terminal(void) {
    int f = focus_id();
    return f < 0 || wins[f].kind == K_TERM;
}

static int files_list(int dir, int *out) {          /* спершу каталоги, потім файли */
    int n = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 1; i < FS_MAX_NODES; i++) {
            const struct fs_node *c = fs_get(i);
            if (!c || c->parent != dir) continue;
            if ((pass == 0) == (c->type == FS_DIR)) out[n++] = i;
        }
    return n;
}

/* ================= малювання ================= */
static void draw_desktop(void) {
    int W = gfx_w(), H = gfx_h();
    for (int y = 0; y < H; y++) {                    /* вертикальний градієнт */
        uint32_t t = (uint32_t)y * 256 / (uint32_t)H;
        uint32_t r = 0x1E + (0x0A - 0x1E) * (int)t / 256, g = 0x3A + (0x16 - 0x3A) * (int)t / 256, b = 0x5F + (0x30 - 0x5F) * (int)t / 256;
        gfx_rect(0, y, W, 1, (r << 16) | (g << 8) | b);
    }
    gfx_text_scaled(W / 2 - 5 * 8 * 5, H / 2 - 100, "Freedom", 0x2B4F7E, 5);
    gfx_text_scaled(W / 2 - 2 * 8 * 5, H / 2 - 20, "OS", 0x2B4F7E, 5);
    gfx_text(W / 2 - gfx_text_w("Вільна операційна система") / 2, H / 2 + 80, "Вільна операційна система", 0x4C78A8, -1);
}

static void draw_terminal(struct win *w, int cx, int cy) {
    gfx_clip(cx, cy, w->w - 2 < TERM_W ? w->w - 2 : TERM_W, w->h - TITLE_H - 1 < TERM_H ? w->h - TITLE_H - 1 : TERM_H);
    for (int y = 0; y < CON_H; y++)
        for (int x = 0; x < CON_W; x++) {
            const struct cell *c = con_cell(x, y);
            uint32_t bg = vga_pal[(c->attr >> 4) & 15], fg = vga_pal[c->attr & 15];
            gfx_glyph(cx + x * 8, cy + y * 16, c->cp ? c->cp : ' ', fg, bg);
        }
    int px, py;
    con_cursor(&px, &py);
    if ((sched_now() / 50) & 1) gfx_rect(cx + px * 8, cy + py * 16 + 13, 8, 2, C_WHITE);
    (void)w;
}

static void button(int x, int y, int w, int h, const char *t, uint32_t bg) {
    gfx_rect(x, y, w, h, bg);
    gfx_text(x + (w - gfx_text_w(t)) / 2, y + (h - 16) / 2, t, C_WHITE, -1);
}

#define LIST_Y 58                                   /* де в "Файлах" починається список */

static void draw_files(struct win *w, int cx, int cy, int cw, int ch) {
    const struct fs_node *dn = fs_get(w->dir);
    if (w->dir != 0 && (!dn || dn->type != FS_DIR)) { w->dir = 0; w->sel = -1; w->fmode = 0; }   /* каталог зник */
    int prot = fs_is_protected(w->dir);
    gfx_rect(cx, cy, cw, ch, 0xF4F4F4);
    gfx_rect(cx, cy, cw, 30, 0xDDDDDD);
    gfx_rect(cx, cy + 30, cw, 26, 0xE9E9E9);
    button(cx + 6, cy + 4, 86, 22, "↑ Вгору", C_BTN);
    button(cx + 96, cy + 4, 92, 22, "Файл +", prot ? 0x9AA3B5 : 0x2E8B57);
    button(cx + 192, cy + 4, 98, 22, "Папка +", prot ? 0x9AA3B5 : 0x2E8B57);
    button(cx + 294, cy + 4, 96, 22, "Видалити", prot ? 0x9AA3B5 : 0xB5382F);
    gfx_clip(cx, cy + 30, cw, 26);
    if (w->fmode == 0) {
        char path[FS_PATH_MAX];
        if (fs_path(w->dir, path, sizeof path) < 0) path[0] = 0;
        int tx = gfx_text(cx + 8, cy + 35, path, 0x111111, -1);
        if (prot) gfx_text(tx + 12, cy + 35, "[лише читання]", 0xB36B00, -1);
        if (w->msg[0]) gfx_text(cx + cw - 8 - gfx_text_w(w->msg), cy + 35, w->msg, w->msg_err ? 0xB5382F : 0x1B7F2B, -1);
    } else {
        button(cx + cw - 168, cy + 33, 74, 20, "Гаразд", 0x2E8B57);
        button(cx + cw - 90, cy + 33, 84, 20, "Скасувати", C_BTN);
        if (w->fmode == 3) {
            const struct fs_node *t = fs_get(w->fdel);
            char q[64]; q[0] = 0;
            scat(scat(q, "Видалити «"), t ? t->name : "?");
            scat(q, (t && t->type == FS_DIR) ? "» з вмістом?" : "»?");
            gfx_text(cx + 8, cy + 35, q, 0x7A1A12, -1);
        } else {
            int lx = gfx_text(cx + 8, cy + 35, w->fmode == 1 ? "Ім'я файлу:" : "Ім'я папки:", 0x111111, -1) + 6;
            gfx_rect(lx, cy + 33, cx + cw - 176 - lx, 20, C_WHITE);
            gfx_frame(lx, cy + 33, cx + cw - 176 - lx, 20, 0x777777);
            gfx_clip(lx + 1, cy + 33, cx + cw - 178 - lx, 20);
            int ex = gfx_text(lx + 4, cy + 35, w->finput, 0x111111, -1);
            if ((sched_now() / 50) & 1) gfx_rect(ex, cy + 49, 8, 2, 0x111111);
        }
    }
    int list[FS_MAX_NODES];
    int n = files_list(w->dir, list);
    gfx_clip(cx, cy + LIST_Y - 2, cw, ch - LIST_Y + 2);
    for (int k = 0; k < n; k++) {
        int y = cy + LIST_Y + k * 18;
        const struct fs_node *c = fs_get(list[k]);
        if (!c) continue;
        if (k == w->sel) gfx_rect(cx, y, cw, 18, C_BTN_ACT);
        uint32_t fg = k == w->sel ? C_WHITE : 0x111111;
        if (c->type == FS_DIR) gfx_rect(cx + 10, y + 4, 16, 11, 0xE8B923);
        else { gfx_rect(cx + 12, y + 2, 11, 14, C_WHITE); gfx_frame(cx + 12, y + 2, 11, 14, 0x777777); }
        gfx_text(cx + 34, y + 1, c->name, fg, -1);
        if (c->type == FS_FILE) {
            char sz[24]; u2s(c->size, sz); scat(sz, " Б");
            gfx_text(cx + cw - 12 - gfx_text_w(sz), y + 1, sz, fg, -1);
        }
    }
    if (n == 0) gfx_text(cx + 12, cy + LIST_Y + 6, "(порожньо)", 0x777777, -1);
}

/* Розкладка тексту по рядках вікна. Повертає номер останнього рядка; draw=1 - ще й малює (пропускаючи skip перших рядків) */
static int notes_layout(struct win *w, int cols, int tx, int ty, int skip, int maxy, int draw, int *lastcol) {
    int col = 0, row = 0;
    const char *p = w->text, *end = w->text + w->len;
    while (p < end) {
        const uint8_t b = (uint8_t)*p;
        if (b == '\n') { col = 0; row++; p++; continue; }
        char tmp[4]; int n = 1; tmp[0] = (char)b;
        if (b >= 0xC0 && b < 0xE0 && p + 1 < end) { tmp[1] = p[1]; n = 2; }
        else if (b >= 0xE0 && p + 2 < end) { tmp[1] = p[1]; tmp[2] = p[2]; n = 3; }
        tmp[n] = 0;
        if (col >= cols) { col = 0; row++; }
        if (draw && row >= skip) {
            int y = ty + (row - skip) * 16;
            if (y + 16 <= maxy) gfx_text(tx + col * 8, y, tmp, 0x111111, -1);
        }
        col++; p += n;
    }
    if (col >= cols) { col = 0; row++; }
    *lastcol = col;
    return row;
}

static void draw_notes(struct win *w, int cx, int cy, int cw, int ch) {
    gfx_rect(cx, cy, cw, ch, C_WHITE);
    gfx_rect(cx, cy, cw, 30, 0xDDDDDD);
    gfx_rect(cx + 6, cy + 4, 170, 22, C_BTN_ACT);
    gfx_text(cx + 14, cy + 7, "Зберегти (Ctrl+S)", C_WHITE, -1);
    gfx_text(cx + 188, cy + 7, w->msg, 0x1B7F2B, -1);
    gfx_clip(cx, cy + 30, cw, ch - 30);
    int cols = (cw - 16) / 8, tx = cx + 8, ty = cy + 38;
    if (cols < 1) cols = 1;
    int rows_vis = (ch - 38 - 4) / 16, lastcol;
    if (rows_vis < 1) rows_vis = 1;
    int lastrow = notes_layout(w, cols, tx, ty, 0, cy + ch, 0, &lastcol);       /* спершу міряємо */
    int skip = lastrow >= rows_vis ? lastrow - rows_vis + 1 : 0;                /* прокрутка до курсора */
    notes_layout(w, cols, tx, ty, skip, cy + ch, 1, &lastcol);
    if ((sched_now() / 50) & 1) gfx_rect(tx + lastcol * 8, ty + (lastrow - skip) * 16 + 13, 8, 2, 0x111111);
}

static void draw_about(int cx, int cy, int cw, int ch) {
    gfx_rect(cx, cy, cw, ch, 0xF4F4F4);
    char b[96], t[24];
    gfx_text_scaled(cx + 16, cy + 12, "Freedom OS", 0x2D6CDF, 2);
    gfx_text(cx + 16, cy + 52, "Версія 1.5 · написана мовою C з нуля", 0x333333, -1);
    b[0] = 0; u2s(sys_ram_kb / 1024, t); scat(scat(scat(b, "Пам'ять: "), t), " МБ");
    gfx_text(cx + 16, cy + 84, b, 0x111111, -1);
    b[0] = 0;
    if (ata_sectors()) { u2s(ata_sectors() / 2048, t); scat(scat(scat(scat(b, "Диск: "), ata_model()), ", "), t); scat(b, " МБ"); }
    else scat(b, "Диск: немає (файли в пам'яті)");
    gfx_text(cx + 16, cy + 104, b, 0x111111, -1);
    gfx_text(cx + 16, cy + 124, persist_ready() ? "Файли зберігаються автоматично" : "Збереження на диск вимкнено", 0x111111, -1);
    hms(sched_now() / 100, t); b[0] = 0; scat(scat(b, "Час роботи: "), t);
    gfx_text(cx + 16, cy + 148, b, 0x111111, -1);
    int tasks = 0;
    for (int i = 0; i < MAX_TASKS; i++) { const struct task *k = task_get(i); if (k && k->state != T_UNUSED) tasks++; }
    u2s((uint32_t)tasks, t); b[0] = 0; scat(scat(b, "Задач: "), t);
    gfx_text(cx + 16, cy + 168, b, 0x111111, -1);
    gfx_text(cx + 16, cy + 196, "Alt+Shift - перемкнути розкладку EN/УК", 0x555555, -1);
    (void)ch;
}

static int btn_x(const struct win *w, int k) { return w->x + w->w - 26 - 24 * k; }   /* 0 закрити, 1 розгорнути, 2 згорнути */

static void draw_window(int id, int focused) {
    struct win *w = &wins[id];
    gfx_noclip();
    if (!w->maximized) gfx_rect(w->x + SHADOW, w->y + SHADOW, w->w, w->h, 0x0A1424);        /* тінь */
    gfx_rect(w->x, w->y, w->w, w->h, 0x15151F);
    gfx_rect(w->x + 1, w->y + 1, w->w - 2, TITLE_H - 1, focused ? C_TITLE_F : C_TITLE_U);
    char t[FS_PATH_MAX + 48];
    t[0] = 0; scat(t, kind_name(w->kind));
    if (w->kind == K_NOTES) scat(scat(t, " — "), w->path);
    if (w->kind == K_BROWSER && browser_title()) scat(scat(t, " — "), browser_title());
    gfx_clip(w->x + 1, w->y, w->w - 80, TITLE_H);
    gfx_text(w->x + 10, w->y + 4, t, C_WHITE, -1);
    gfx_noclip();
    int by = w->y + 3, bx;
    bx = btn_x(w, 0);                                                           /* закрити */
    gfx_rect(bx, by, 22, 18, 0xC1121F); gfx_glyph(bx + 4, by + 1, 0xD7, C_WHITE, -1);
    bx = btn_x(w, 1);                                                           /* розгорнути / відновити */
    gfx_rect(bx, by, 22, 18, C_BTN);
    if (!w->maximized) gfx_frame(bx + 6, by + 4, 10, 10, C_WHITE);
    else { gfx_frame(bx + 9, by + 3, 8, 8, C_WHITE); gfx_frame(bx + 5, by + 7, 8, 8, C_WHITE); }
    bx = btn_x(w, 2);                                                           /* згорнути */
    gfx_rect(bx, by, 22, 18, C_BTN); gfx_rect(bx + 6, by + 11, 10, 2, C_WHITE);
    int cx = w->x + 1, cy = w->y + TITLE_H, cw = w->w - 2, ch = w->h - TITLE_H - 1;
    gfx_clip(cx, cy, cw, ch);
    switch (w->kind) {
    case K_TERM:  gfx_rect(cx, cy, cw, ch, 0x000000); draw_terminal(w, cx, cy); break;
    case K_FILES: draw_files(w, cx, cy, cw, ch); break;
    case K_NOTES: draw_notes(w, cx, cy, cw, ch); break;
    case K_BROWSER: browser_draw(cx, cy, cw, ch); break;
    case K_NET:   netui_draw(cx, cy, cw, ch); break;
    default:      draw_about(cx, cy, cw, ch); break;
    }
    gfx_noclip();
    if (!w->maximized)                                                          /* "ручка" у правому нижньому куті */
        for (int a = 0; a < 3; a++)
            for (int b = 0; a + b < 3; b++) gfx_rect(w->x + w->w - 5 - a * 4, w->y + w->h - 5 - b * 4, 2, 2, 0x8A8A99);
}

static const char *menu_text[MENU_N] = { "Термінал", "Файли", "Блокнот", "Браузер", "Мережа", "Про систему", "Перезавантажити" };

static void draw_taskbar(void) {
    int W = gfx_w(), H = gfx_h(), y0 = H - TASK_H;
    gfx_noclip();
    gfx_rect(0, y0, W, TASK_H, C_TASK);
    gfx_rect(0, y0, W, 1, C_BTN_ACT);
    gfx_rect(BTN_X, y0 + 4, 112, TASK_H - 8, menu_open ? C_BTN_ACT : C_BTN);
    gfx_text(BTN_X + 8, y0 + 8, "▲ Freedom OS", C_WHITE, -1);
    int bx = 130;
    for (int i = 0; i < MAXW; i++) {
        if (!wins[i].used) continue;
        int act = focus_id() == i;
        gfx_rect(bx, y0 + 4, 140, TASK_H - 8, act ? C_BTN_ACT : (wins[i].minimized ? 0x26324D : C_BTN));
        gfx_clip(bx, y0 + 4, 140, TASK_H - 8);
        gfx_text(bx + 8, y0 + 8, kind_name(wins[i].kind), C_WHITE, -1);
        gfx_noclip();
        bx += 146;
    }
    struct netif *na = net_active();                                            /* індикатор мережі; клік відкриває "Мережа" */
    gfx_text(W - NET_X, y0 + 8, na ? (na == net_if(IF_WLAN) ? "Wi-Fi" : "LAN") : "офлайн", na ? 0x7BE495 : 0x9AA3B5, -1);
    gfx_text(W - 168, y0 + 8, kb_is_ua() ? "УК" : "EN", 0xFFD166, -1);
    char t[12]; hms(sched_now() / 100, t);
    gfx_text(W - 100, y0 + 8, t, C_WHITE, -1);
}

static void draw_menu(void) {
    int H = gfx_h(), x0 = BTN_X, y0 = H - TASK_H - MENU_H;
    gfx_rect(x0, y0, MENU_W, MENU_H, 0x1B2A49);
    gfx_frame(x0, y0, MENU_W, MENU_H, C_BTN_ACT);
    for (int i = 0; i < MENU_N; i++) {
        int y = y0 + 4 + i * MENU_ITEM;
        if (i == menu_hover) gfx_rect(x0 + 2, y, MENU_W - 4, MENU_ITEM, C_BTN_ACT);
        gfx_text(x0 + 16, y + 6, menu_text[i], C_WHITE, -1);
    }
}

static const char *cur_spr[17] = {
    "X           ", "XX          ", "X.X         ", "X..X        ", "X...X       ", "X....X      ",
    "X.....X     ", "X......X    ", "X.......X   ", "X........X  ", "X.....XXXXX ", "X..X..X     ",
    "X.X X..X    ", "XX  X..X    ", "X    X..X   ", "     X..X   ", "      XX    ",
};

/* курсори зміни розміру 13x13: маски будуються при старті, малюються з чорним контуром */
static uint16_t cur_mask[5][13];
#define CSET(k, r, c) (cur_mask[k][r] = (uint16_t)(cur_mask[k][r] | (1u << (12 - (c)))))
static int cm_get(int k, int r, int c) { return (cur_mask[k][r] >> (12 - c)) & 1; }
static void cur_init(void) {
    for (int k = 0; k < 5; k++) for (int r = 0; r < 13; r++) cur_mask[k][r] = 0;
    for (int r = 5; r <= 7; r++) for (int c = 3; c <= 9; c++) CSET(CUR_H, r, c);            /* ↔ */
    for (int c = 0; c <= 5; c++)
        for (int r = 0; r < 13; r++) {
            int d = r > 6 ? r - 6 : 6 - r;
            if (d <= c) { CSET(CUR_H, r, c); CSET(CUR_H, r, 12 - c); }
        }
    for (int r = 0; r < 13; r++) for (int c = 0; c < 13; c++) if (cm_get(CUR_H, r, c)) CSET(CUR_V, c, r);   /* ↕ */
    for (int i = 0; i < 13; i++) {                                                           /* ↖↘ */
        CSET(CUR_D1, i, i);
        if (i + 1 < 13) CSET(CUR_D1, i, i + 1);
        if (i > 0) CSET(CUR_D1, i, i - 1);
    }
    for (int r = 0; r < 13; r++)
        for (int c = 0; c < 13; c++)
            if (r + c <= 4 || (12 - r) + (12 - c) <= 4) CSET(CUR_D1, r, c);
    for (int r = 0; r < 13; r++) for (int c = 0; c < 13; c++) if (cm_get(CUR_D1, r, c)) CSET(CUR_D2, r, 12 - c);  /* ↗↙ */
}

static void draw_cursor(int x, int y, int kind) {
    gfx_noclip();
    if (kind == CUR_ARROW) {
        for (int r = 0; r < 17; r++)
            for (int c = 0; c < 12; c++) {
                char ch = cur_spr[r][c];
                if (ch == 'X') gfx_pixel(x + c, y + r, 0x000000);
                else if (ch == '.') gfx_pixel(x + c, y + r, C_WHITE);
            }
        return;
    }
    int ox = x - 6, oy = y - 6;                      /* центр курсора - у точці вказівника */
    for (int pass = 0; pass < 2; pass++)
        for (int r = 0; r < 13; r++)
            for (int c = 0; c < 13; c++) {
                if (!cm_get(kind, r, c)) continue;
                if (pass == 0) { for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) gfx_pixel(ox + c + dx, oy + r + dy, 0x000000); }
                else gfx_pixel(ox + c, oy + r, C_WHITE);
            }
}

/* ================= часткове перемальовування ================= */
struct rect { int x, y, w, h; };
#define DMG_MAX 16
static struct rect dmg[DMG_MAX];                     /* змінені ділянки екрана; між собою не перетинаються */
static int ndmg = 0;

static int overlap(const struct rect *a, const struct rect *b) {
    return a->x < b->x + b->w && b->x < a->x + a->w && a->y < b->y + b->h && b->y < a->y + a->h;
}
static struct rect join(const struct rect *a, const struct rect *b) {
    int x0 = a->x < b->x ? a->x : b->x, y0 = a->y < b->y ? a->y : b->y;
    int x1 = a->x + a->w > b->x + b->w ? a->x + a->w : b->x + b->w;
    int y1 = a->y + a->h > b->y + b->h ? a->y + a->h : b->y + b->h;
    struct rect r = { x0, y0, x1 - x0, y1 - y0 };
    return r;
}

static void damage(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > gfx_w()) w = gfx_w() - x;
    if (y + h > gfx_h()) h = gfx_h() - y;
    if (w <= 0 || h <= 0) return;
    struct rect r = { x, y, w, h };
    for (int i = 0; i < ndmg; i++)
        if (ndmg == DMG_MAX || overlap(&r, &dmg[i])) {  /* об'єднати; більший прямокутник міг зачепити й попередні */
            r = join(&r, &dmg[i]);
            dmg[i] = dmg[--ndmg];
            i = -1;
        }
    dmg[ndmg++] = r;
}
static void damage_all(void) { damage(0, 0, gfx_w(), gfx_h()); }
static void damage_taskbar(void) { damage(0, gfx_h() - TASK_H, gfx_w(), TASK_H); }
static void damage_menu(void) { damage(BTN_X, gfx_h() - TASK_H - MENU_H, MENU_W, MENU_H); }
static void damage_win(int id) {
    const struct win *w = &wins[id];
    if (w->used && !w->minimized) damage(w->x, w->y, w->w + SHADOW, w->h + SHADOW);
}
static void damage_kind(int kind) { for (int i = 0; i < MAXW; i++) if (wins[i].kind == kind) damage_win(i); }
static void damage_strip(int kind, int y, int h) {   /* смуга вмісту вікон цього виду: y - відносно вмісту */
    for (int i = 0; i < MAXW; i++) {
        const struct win *w = &wins[i];
        if (!w->used || w->minimized || w->kind != kind) continue;
        int ch = w->h - TITLE_H - 1;
        if (y < ch) damage(w->x + 1, w->y + TITLE_H + y, w->w - 2, y + h > ch ? ch - y : h);
    }
}
static void damage_term_rows(uint32_t rows) {        /* біт y = рядок консолі y; сусідні рядки - одним прямокутником */
    for (int y = 0; y < CON_H; y++) {
        int y0 = y;
        while (y < CON_H && ((rows >> y) & 1)) y++;
        if (y > y0) damage_strip(K_TERM, y0 * 16, (y - y0) * 16);
    }
}

static void draw_scene(const struct rect *r) {       /* перемалювати ділянку r (без курсора) у задній буфер */
    int from = nz, fid = focus_id();                 /* усе, що нижче from, повністю закрите - не малюємо */
    if (r->y < gfx_h() - TASK_H)
        for (from = nz - 1; from >= 0; from--) {
            const struct win *w = &wins[zo[from]];
            if (!w->minimized && r->x >= w->x && r->y >= w->y && r->x + r->w <= w->x + w->w && r->y + r->h <= w->y + w->h) break;
        }
    gfx_bounds(r->x, r->y, r->w, r->h);
    if (from < 0) { draw_desktop(); from = 0; }
    for (int k = from; k < nz; k++) {
        const struct win *w = &wins[zo[k]];
        struct rect b = { w->x, w->y, w->w + SHADOW, w->h + SHADOW };
        if (!w->minimized && overlap(r, &b)) draw_window(zo[k], zo[k] == fid);
    }
    if (r->y + r->h > gfx_h() - TASK_H) draw_taskbar();
    if (menu_open) draw_menu();
    gfx_bounds(0, 0, gfx_w(), gfx_h());
}

/* Курсор лежить у задньому буфері поверх сцени, а пікселі під ним - у cur_under. Рух миші лише повертає їх
 * на місце і малює курсор деінде: сцена не перемальовується, на екран копіюються дві маленькі ділянки. */
static uint32_t cur_under[17 * 17];
static struct rect cur_box;                          /* w = 0 - курсора в буфері немає */
static int cur_px, cur_py, cur_kind = CUR_ARROW;

static void present(const struct rect *r) { gfx_present_rect(r->x, r->y, r->w, r->h); }

static void repaint(int x, int y, int kind) {        /* змінені ділянки + курсор у точці (x, y) */
    int moved = !cur_box.w || x != cur_px || y != cur_py || kind != cur_kind;
    if (!ndmg && !moved) return;
    struct rect old = cur_box, box = { x, y, 12, 17 };
    if (kind != CUR_ARROW) { box.x = x - 7; box.y = y - 7; box.w = box.h = 15; }
    if (old.w) gfx_restore(old.x, old.y, old.w, old.h, cur_under);
    for (int i = 0; i < ndmg; i++) draw_scene(&dmg[i]);
    gfx_save(box.x, box.y, box.w, box.h, cur_under);
    draw_cursor(x, y, kind);
    cur_box = box; cur_px = x; cur_py = y; cur_kind = kind;
    for (int i = 0; i < ndmg; i++) present(&dmg[i]);
    ndmg = 0;
    if (!moved) return;
    if (old.w && overlap(&old, &box)) box = join(&old, &box);   /* однією копією, щоб курсор не блимав */
    else if (old.w) present(&old);
    present(&box);
}

/* ================= події ================= */
static int inside(int px, int py, int x, int y, int w, int h) { return px >= x && px < x + w && py >= y && py < y + h; }

static void menu_action(int item) {
    switch (item) {
    case 0: win_open(K_TERM, 0); break;
    case 1: win_open(K_FILES, 0); break;
    case 2: win_open(K_NOTES, 0); break;
    case 3: win_open(K_BROWSER, 0); break;
    case 4: win_open(K_NET, 0); break;
    case 5: win_open(K_ABOUT, 0); break;
    default: sys_reboot(); break;               /* зберігає файли на диск і перезавантажує */
    }
}

static void notes_save(struct win *w) {
    int r = fs_write_path(0, w->path, w->text, (uint32_t)w->len, 0);
    w->msg[0] = 0;
    scat(w->msg, r == 0 ? "Збережено" : "Помилка збереження");
    if (r == 0) sys_autosync();                          /* одразу на диск, не чекаючи шелла */
}

static void notes_key(struct win *w, uint8_t b) {
    if (b == 0x13) { notes_save(w); return; }
    w->msg[0] = 0;
    if (b == 0x08) {                                     /* Backspace: видалити цілий символ UTF-8 */
        if (w->len > 0) { do { w->len--; } while (w->len > 0 && ((uint8_t)w->text[w->len] & 0xC0) == 0x80); }
    } else if ((b == '\n' || b >= 32) && b != 127 && w->len < 4095) {
        w->text[w->len++] = (char)b;
    }
    w->text[w->len] = 0;
}

static const char *err_uk(int e) {
    switch (e) {
    case FS_ENOENT: return "Не знайдено";
    case FS_EEXIST: return "Вже існує";
    case FS_ENOTDIR: return "Це не папка";
    case FS_EISDIR: return "Це папка";
    case FS_ENOSPC: return "Немає місця";
    case FS_EINVAL: return "Некоректне ім'я";
    case FS_ENOTEMPTY: return "Папка не порожня";
    case FS_EBUSY: return "Папка використовується";
    case FS_EPERM: return "Тільки для читання (/bin)";
    default: return "Помилка";
    }
}
static void fmsg(struct win *w, const char *text, int err) {
    w->msg[0] = 0; scat(w->msg, text); w->msg_err = err;
}

static void files_confirm(struct win *w) {                /* Enter / "Гаразд" */
    if (w->fmode == 1 || w->fmode == 2) {
        if (w->flen == 0) { fmsg(w, "Введіть ім'я", 1); return; }
        int r = fs_create(w->dir, w->finput, w->fmode == 1 ? FS_FILE : FS_DIR);
        if (r < 0) { fmsg(w, err_uk(r), 1); w->fmode = 0; return; }
        char m[64]; m[0] = 0;
        scat(scat(m, w->fmode == 1 ? "Створено файл: " : "Створено папку: "), w->finput);
        fmsg(w, m, 0);
        w->fmode = 0;
        int list[FS_MAX_NODES];
        int n = files_list(w->dir, list);
        for (int k = 0; k < n; k++) if (list[k] == r) w->sel = k;       /* виділити щойно створене */
    } else if (w->fmode == 3) {
        char path[FS_PATH_MAX];
        int r = fs_path(w->fdel, path, sizeof path) == 0 ? fs_remove_tree(0, path, sys_shell_cwd()) : FS_ENOENT;
        w->fmode = 0; w->sel = -1;
        if (r < 0) fmsg(w, err_uk(r), 1); else fmsg(w, "Видалено", 0);
    }
}

static void files_key(struct win *w, uint8_t b) {
    if (w->fmode == 0) return;
    if (b == 27) { w->fmode = 0; return; }                 /* Esc */
    if (b == '\n') { files_confirm(w); return; }
    if (w->fmode == 3) return;
    if (b == 0x08) {                                       /* Backspace: цілий символ UTF-8 */
        if (w->flen > 0) { do { w->flen--; } while (w->flen > 0 && ((uint8_t)w->finput[w->flen] & 0xC0) == 0x80); }
        w->finput[w->flen] = 0; w->fskip = 0;
        return;
    }
    if (b < 32 || b == 127 || b == '/') return;            /* '/' в імені заборонено */
    if ((b & 0xC0) == 0x80) {                              /* продовження символу */
        if (w->fskip > 0) { w->fskip--; return; }
    } else if (b >= 0xC0 && w->flen + 2 > FS_NAME_MAX) { w->fskip = 1; return; }   /* не вміщається цілий символ */
    if (w->flen < FS_NAME_MAX) { w->finput[w->flen++] = (char)b; w->finput[w->flen] = 0; }
}

static void files_start_input(struct win *w, int mode) {
    if (fs_is_protected(w->dir)) { fmsg(w, err_uk(FS_EPERM), 1); return; }
    w->fmode = mode; w->flen = 0; w->fskip = 0; w->finput[0] = 0; w->msg[0] = 0;
}

static void files_start_delete(struct win *w, const int *list, int n) {
    if (w->sel < 0 || w->sel >= n) { fmsg(w, "Спершу виберіть файл чи папку", 1); return; }
    if (fs_is_protected(list[w->sel])) { fmsg(w, err_uk(FS_EPERM), 1); return; }
    w->fmode = 3; w->fdel = list[w->sel]; w->msg[0] = 0;
}

static void content_click(int id, int x, int y) {
    struct win *w = &wins[id];
    int cx = w->x + 1, cy = w->y + TITLE_H, cw = w->w - 2;
    if (w->kind == K_FILES) {
        int list[FS_MAX_NODES];
        int n = files_list(w->dir, list);
        if (inside(x, y, cx + 6, cy + 4, 86, 22)) {                       /* вгору */
            if (w->dir != 0) { const struct fs_node *d = fs_get(w->dir); w->dir = d ? d->parent : 0; }
            w->sel = -1; w->fmode = 0; w->msg[0] = 0;
            return;
        }
        if (inside(x, y, cx + 96, cy + 4, 92, 22)) { files_start_input(w, 1); return; }
        if (inside(x, y, cx + 192, cy + 4, 98, 22)) { files_start_input(w, 2); return; }
        if (inside(x, y, cx + 294, cy + 4, 96, 22)) { files_start_delete(w, list, n); return; }
        if (w->fmode && inside(x, y, cx + cw - 168, cy + 33, 74, 20)) { files_confirm(w); return; }
        if (w->fmode && inside(x, y, cx + cw - 90, cy + 33, 84, 20)) { w->fmode = 0; return; }
        if (y < cy + LIST_Y || x >= cx + cw) return;
        int k = (y - (cy + LIST_Y)) / 18;
        if (k >= n) { w->sel = -1; return; }
        uint32_t now = sched_now();
        if (w->click_item == k && now - w->click_tick < 40) {              /* подвійний клік */
            const struct fs_node *c = fs_get(list[k]);
            if (c && c->type == FS_DIR) { w->dir = list[k]; w->sel = -1; w->click_item = -1; w->fmode = 0; w->msg[0] = 0; }
            else if (c) { char path[FS_PATH_MAX]; if (fs_path(list[k], path, sizeof path) == 0) win_open(K_NOTES, path); w->click_item = -1; }
        } else { w->sel = k; w->click_item = k; w->click_tick = now; }
    } else if (w->kind == K_NOTES) {
        if (inside(x, y, cx + 6, cy + 4, 170, 22)) notes_save(w);
    } else if (w->kind == K_BROWSER) browser_press(x - cx, y - cy);
    else if (w->kind == K_NET) netui_press(x - cx, y - cy);
}

static void win_toggle_max(struct win *w) {
    if (!w->maximized) {
        w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
        w->x = 0; w->y = 0; w->w = gfx_w(); w->h = gfx_h() - TASK_H;
        w->maximized = 1;
    } else {
        w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh;
        w->maximized = 0;
    }
}

static int hit_edges(const struct win *w, int px, int py) {
    if (w->maximized) return 0;
    int e = 0;
    if (px < w->x + EDGE) e |= E_L;
    if (px >= w->x + w->w - EDGE) e |= E_R;
    if (py >= w->y + w->h - EDGE) e |= E_B;
    if (py < w->y + 3) e |= E_T;
    return e;
}

static int kind_from_edges(int e) {
    int h = e & (E_L | E_R), v = e & (E_T | E_B);
    if (h && v) return ((h == E_L) == (v == E_T)) ? CUR_D1 : CUR_D2;
    if (h) return CUR_H;
    if (v) return CUR_V;
    return CUR_ARROW;
}

static int hover_kind(int x, int y) {                /* який курсор показати над точкою (x, y) */
    if (menu_open || y >= gfx_h() - TASK_H) return CUR_ARROW;
    for (int k = nz - 1; k >= 0; k--) {
        struct win *w = &wins[zo[k]];
        if (w->minimized || !inside(x, y, w->x, w->y, w->w, w->h)) continue;
        for (int b = 0; b < 3; b++) if (inside(x, y, btn_x(w, b), w->y + 3, 22, 18)) return CUR_ARROW;
        return kind_from_edges(hit_edges(w, x, y));
    }
    return CUR_ARROW;
}

static void mouse_down(int x, int y) {
    int W = gfx_w(), H = gfx_h();
    if (menu_open) {
        int y0 = H - TASK_H - MENU_H;
        menu_open = 0;
        if (inside(x, y, BTN_X, y0, MENU_W, MENU_H)) {
            int item = (y - y0 - 4) / MENU_ITEM;
            if (item >= 0 && item < MENU_N) menu_action(item);
            return;
        }
        if (inside(x, y, BTN_X, H - TASK_H, 112, TASK_H)) return;   /* повторний клік по кнопці закриває меню */
    }
    if (y >= H - TASK_H) {
        if (x >= BTN_X && x < BTN_X + 112) { menu_open = 1; return; }
        if (x >= W - NET_X && x < W - 176) { win_open(K_NET, 0); return; }
        int bx = 130;
        for (int i = 0; i < MAXW; i++) {
            if (!wins[i].used) continue;
            if (inside(x, y, bx, H - TASK_H + 4, 140, TASK_H - 8)) {
                if (wins[i].minimized) { wins[i].minimized = 0; raise_win(i); }
                else if (focus_id() == i) wins[i].minimized = 1;      /* клік по активному - згорнути */
                else raise_win(i);
                return;
            }
            bx += 146;
        }
        return;
    }
    for (int k = nz - 1; k >= 0; k--) {
        int id = zo[k];
        struct win *w = &wins[id];
        if (w->minimized || !inside(x, y, w->x, w->y, w->w, w->h)) continue;
        raise_win(id);
        if (y < w->y + TITLE_H && inside(x, y, btn_x(w, 0), w->y + 3, 22, 18)) { win_close(id); return; }
        if (y < w->y + TITLE_H && inside(x, y, btn_x(w, 1), w->y + 3, 22, 18)) { win_toggle_max(w); return; }
        if (y < w->y + TITLE_H && inside(x, y, btn_x(w, 2), w->y + 3, 22, 18)) { w->minimized = 1; return; }
        int e = hit_edges(w, x, y);
        if (e) {                                     /* починаємо зміну розміру */
            rs_win = id; rs_edges = e; rs_mx = x; rs_my = y;
            rs_x = w->x; rs_y = w->y; rs_w = w->w; rs_h = w->h;
            return;
        }
        if (y < w->y + TITLE_H) {
            uint32_t now = sched_now();
            if (title_id == id && now - title_tick < 40) { win_toggle_max(w); title_id = -1; }   /* подвійний клік */
            else { title_id = id; title_tick = now; if (!w->maximized) { drag = id; drag_dx = x - w->x; drag_dy = y - w->y; } }
        } else content_click(id, x, y);
        return;
    }
}

/* ================= задача стільниці ================= */
static void browser_mouse(int x, int y, int down) {
    int id = focus_id();
    if (id >= 0 && wins[id].kind == K_BROWSER && browser_move(x - wins[id].x - 1, y - wins[id].y - TITLE_H, down)) damage_win(id);
}

static int menu_item_at(int x, int y) {
    int y0 = gfx_h() - TASK_H - MENU_H + 4;
    return menu_open && inside(x, y, BTN_X, y0, MENU_W, MENU_N * MENU_ITEM) ? (y - y0) / MENU_ITEM : -1;
}

static void gui_task(void *arg) {
    (void)arg;
    int pmx = -1, pmy = -1, pb = 0, last_ua = -1;
    uint32_t last_sec = 0xFFFFFFFFu, last_blink = 0xFFFFFFFFu, last_fs = fs_generation();
    gui_tid = task_current();
    while (!gui_quit) {
        int x = mx, y = my, b = mbtn;
        if (x != pmx || y != pmy) {
            if (rs_win >= 0 && (b & 1)) {
                struct win *w = &wins[rs_win];
                int W = gfx_w(), H = gfx_h();
                int dx = x - rs_mx, dy = y - rs_my;
                int nx = rs_x, ny = rs_y, nw = rs_w, nh = rs_h;
                if (rs_edges & E_R) nw = rs_w + dx;
                if (rs_edges & E_B) nh = rs_h + dy;
                if (rs_edges & E_L) { nw = rs_w - dx; nx = rs_x + dx; }
                if (rs_edges & E_T) { nh = rs_h - dy; ny = rs_y + dy; }
                if (nx < 0) { nw += nx; nx = 0; }                       /* не виходимо за екран */
                if (ny < 0) { nh += ny; ny = 0; }
                if (nx + nw > W) nw = W - nx;
                if (ny + nh > H - TASK_H) nh = H - TASK_H - ny;
                if (nw < w->minw) { if (rs_edges & E_L) nx -= w->minw - nw; nw = w->minw; }   /* мінімальний розмір */
                if (nh < w->minh) { if (rs_edges & E_T) ny -= w->minh - nh; nh = w->minh; }
                damage_win(rs_win);
                w->x = nx; w->y = ny; w->w = nw; w->h = nh;
                damage_win(rs_win);
            }
            if (drag >= 0 && (b & 1)) {
                struct win *w = &wins[drag];
                int W = gfx_w(), H = gfx_h();
                int nx = x - drag_dx, ny = y - drag_dy;
                if (ny < 0) ny = 0;
                if (ny > H - TASK_H - TITLE_H) ny = H - TASK_H - TITLE_H;
                if (nx < 60 - w->w) nx = 60 - w->w;
                if (nx > W - 60) nx = W - 60;
                damage_win(drag);
                w->x = nx; w->y = ny;
                damage_win(drag);
            }
            if (drag < 0 && rs_win < 0) browser_mouse(x, y, b & 1);
            pmx = x; pmy = y;
        }
        if (mwheel) {
            uint32_t f = irq_save();
            int dz = mwheel; mwheel = 0;
            irq_restore(f);
            int bw = focus_id();
            if (bw >= 0 && wins[bw].kind == K_BROWSER) { browser_wheel(dz); damage_win(bw); }
        }
        int pressed = press;
        if (pressed) { press = 0; mouse_down(press_x, press_y); damage_all(); }    /* клік міг змінити що завгодно */
        if (!(b & 1) && ((pb & 1) || pressed)) { drag = -1; rs_win = -1; browser_mouse(x, y, 0); }
        pb = b;
        int k;
        while ((k = gk_pop()) >= 0) {
            int fid = focus_id();
            if (fid < 0) continue;
            if (wins[fid].kind == K_NOTES) notes_key(&wins[fid], (uint8_t)k);
            else if (wins[fid].kind == K_FILES) files_key(&wins[fid], (uint8_t)k);
            else if (wins[fid].kind == K_BROWSER) browser_key((uint8_t)k);
            else if (wins[fid].kind == K_NET) netui_key((uint8_t)k);
            damage_win(fid);
        }
        int mh = menu_item_at(x, y);
        if (mh != menu_hover) { menu_hover = mh; damage_menu(); }
        uint32_t rows = con_take_dirty(), fsg = fs_generation();
        if (fsg != last_fs) { last_fs = fsg; damage_kind(K_FILES); }               /* файли міг змінити й термінал */
        if (browser_tick()) damage_kind(K_BROWSER);
        if (netui_tick()) { damage_kind(K_NET); damage_taskbar(); }
        if (kb_is_ua() != last_ua) { last_ua = kb_is_ua(); damage_taskbar(); }
        uint32_t sec = sched_now() / 100, blink = sched_now() / 50;
        if (sec != last_sec) {
            last_sec = sec;
            sys_autosync();                              /* раз на секунду: зміни від програм і термінала теж на диск */
            damage_taskbar(); damage_kind(K_ABOUT);
        }
        if (blink != last_blink) {                       /* блимають текстові курсори; "Мережа" заодно оновлює адреси */
            int px, py;
            last_blink = blink;
            con_cursor(&px, &py);
            rows |= 1u << py;
            damage_kind(K_NOTES); damage_kind(K_NET);
            damage_strip(K_FILES, 30, LIST_Y - 30); damage_strip(K_BROWSER, 0, BROWSER_BAR_H);
        }
        damage_term_rows(rows);
        repaint(x, y, rs_win >= 0 ? kind_from_edges(rs_edges) : (drag >= 0 ? CUR_ARROW : hover_kind(x, y)));
        task_sleep(2);                                   /* миша і клавіатура розбудять раніше */
    }
}

/* Паніка ядра: планувальник уже не працює, тож малюємо консоль напряму на весь екран */
void gui_panic_render(void) {
    gfx_bounds(0, 0, gfx_w(), gfx_h());              /* паніка могла статись посеред кадру */
    gfx_rect(0, 0, gfx_w(), gfx_h(), 0x6E0A0A);
    gfx_text(40, 12, "Freedom OS - KERNEL PANIC", 0xFFFFFF, -1);
    for (int y = 0; y < CON_H; y++)
        for (int x = 0; x < CON_W; x++) {
            const struct cell *c = con_cell(x, y);
            gfx_glyph(40 + x * 8, 48 + y * 16, c->cp ? c->cp : ' ', 0xFFFFFF, -1);
        }
    gfx_present();
}

const char *gui_strerror(int e) {
    switch (e) {
    case GFX_ENODEV: return "no supported video card (needs QEMU/VirtualBox VGA or a GRUB framebuffer)";
    case GFX_EFORMAT: return "unsupported video mode (need 32 bits per pixel)";
    case GFX_ENOMEM: return "not enough memory for the screen buffer";
    case GFX_ENOPAGING: return "paging is off (no memory info)";
    case GUI_EALREADY: return "the desktop is already running";
    case GUI_ETASK: return "no free task slot";
    default: return "unknown error";
    }
}

int gui_start(const struct fbinfo *fb) {
    if (gui_active) return GUI_EALREADY;
    int r = gfx_init(fb);
    if (r != GFX_OK) return r;
    for (int i = 0; i < MAXW; i++) wins[i].used = 0;
    nz = 0; menu_open = 0; drag = -1; gui_quit = 0; gk_h = gk_t = 0;
    mx = gfx_w() / 2; my = gfx_h() / 2; mbtn = 0; mwheel = 0; press = 0; mouse_cycle = 0;
    mouse_init();
    cur_init();
    rs_win = -1; menu_hover = -1; gui_tid = -1;
    gui_active = 1;
    win_open(K_TERM, 0);
    ndmg = 0; cur_box.w = 0; damage_all();
    if (task_create("gui", gui_task, 0) < 0) {
        gui_active = 0;
        gfx_exit();
        return GUI_ETASK;
    }
    return GUI_OK;
}
