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
#include "ui.h"
#include "apps.h"
#include "clock.h"
#include "disk.h"
#include "klib.h"
#include "diskui.h"
#include "text.h"
#include "raster.h"

extern int gui_active;
extern uint32_t sys_ram_kb;
void sys_reboot(void);                          /* kernel.c */
const char *sys_shell_cwd(void);                        /* kernel.c: каталог терміналу (його не можна видаляти) */
void sys_autosync(void);                        /* kernel.c: записати змінені файли на диск */

static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }

#define TITLE_H 34
#define TASK_H  44
#define MAXW    10
#define GUI_STACK (256u * 1024)                 /* значки й картинки розпаковує сама стільниця */
#define TERM_W  (CON_W * 8)
#define TERM_H  (CON_H * 16)
#define ROUND   10                              /* радіус кутів вікна */
#define MENU_W  236
#define MENU_ITEM 36
#define BTN_X   8
#define START_W 138                             /* кнопка головного меню */
#define TASKS_X (BTN_X + START_W + 10)          /* звідки йдуть кнопки вікон */
#define NET_X   232                             /* індикатор мережі: відступ від правого краю */

#define C_WHITE   0xFFFFFF
#define C_TASK    0x0F172A

static const uint32_t vga_pal[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

/* ================= PS/2 миша ================= */
static volatile int mx = 512, my = 384, mbtn = 0, mwheel = 0;
static volatile int press = 0, press_x, press_y, rpress = 0, rpress_x, rpress_y;       /* натискання, яке стільниця ще не обробила: короткий клік міг би загубитись між кадрами */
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
    if ((mouse_pkt[0] & 2) && !(mbtn & 2)) { rpress = 1; rpress_x = mx; rpress_y = my; }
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
enum { K_TERM, K_FILES, K_NOTES, K_BROWSER, K_NET, K_ABOUT, K_CALC, K_PAINT, K_LOOK, K_CLOCK, K_DISKS, KINDS };      /* у тому ж порядку - значки IC_* */
struct win {
    int used, kind, x, y, w, h;
    int sel, scroll;                    /* файли: вибраний рядок, перший видимий рядок */
    struct vlist list; int lerr, lro; uint32_t lgen; uint64_t lfree;      /* файли: вміст каталогу path, прочитаний при lgen */
    uint32_t click_tick; int click_item;
    char path[VPATH_MAX];               /* блокнот: шлях до файлу; файли: поточний каталог */
    char text[4096]; int len;
    char msg[128];                      /* короткий статус під панеллю кнопок */
    int msg_err;                        /* 1 - показати червоним */
    char target[VPATH_MAX];             /* що видаляємо */
    int fmode, flen, fskip;       /* "Файли": 0 звичайний, 1 новий файл, 2 нова папка, 3 підтвердження видалення */
    char finput[FS_NAME_MAX + 2];
    int maximized, minimized;           /* стан вікна */
    int rx, ry, rw, rh;                 /* розмір до розгортання */
    int minw, minh;                     /* мінімальний розмір */
};
static struct win wins[MAXW];
static int zo[MAXW], nz = 0;            /* порядок вікон знизу вгору */
static int drag = -1, cap = -1, hot = -1, drag_dx = 0, drag_dy = 0, gui_quit = 0;

/* зміна розміру: за які краї тягнемо, початкові розміри і позиція курсору */
enum { E_L = 1, E_R = 2, E_T = 4, E_B = 8 };
#define EDGE 5
static int rs_win = -1, rs_edges = 0, rs_mx = 0, rs_my = 0, rs_x = 0, rs_y = 0, rs_w = 0, rs_h = 0;
static uint32_t title_tick = 0;
static int title_id = -1;

/* спливне меню: головне (кнопка "Freedom OS") або контекстне (права кнопка миші) */
#define MENU_MAX 16
enum { M_NONE, M_START, M_CTX };
static struct { int kind, x, y, w, h, n, hover, win, arg; struct { const char *text; int cmd, icon, off; } it[MENU_MAX]; } menu;      /* text = 0 - риска; win, arg - кого стосується */
enum { C_OPEN = 1, C_LAST = C_OPEN + KINDS - 1, C_REBOOT, C_MIN, C_MAX, C_CLOSE, C_FOPEN, C_FDUP, C_FDEL, C_FNEW, C_DNEW, C_FUP, C_FCOPY, C_FPASTE, C_COPY, C_PASTE, C_WIPE, C_SAVE, C_CCOPY, C_CPASTE, C_CRESET,
       C_BBACK, C_BRELOAD, C_BHOME, C_BLINK, C_BLINKCOPY, C_BURL, C_BPASTE, C_DRAW };      /* C_OPEN + вид вікна; C_DRAW + дія Freedom Draw */
static char menu_link[1024];

static const char *kind_name(int k) {
    static const char *const n[] = { "Термінал", "Файли", "Блокнот", "Браузер", "Мережа", "Про систему", "Калькулятор", "Freedom Draw", "Вигляд", "Дата й час", "Диски" };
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
    uint8_t *d; uint32_t n;
    w->len = 0; w->text[0] = 0;
    int r = vfs_load(w->path, &d, &n, sizeof w->text - 1);
    if (r == FS_ENOENT) return;                      /* новий файл */
    if (r) { scat(w->msg, err_uk(r)); w->msg_err = 1; return; }
    memcpy(w->text, d, n + 1); w->len = (int)n;
    kfree(d);
}

/* Вікно має вміститись на екрані: спершу розмір, потім позиція */
static void fit_rect(int *x, int *y, int *w, int *h) {
    int W = gfx_w(), H = gfx_h() - TASK_H;
    if (*w > W) *w = W;
    if (*h > H) *h = H;
    if (*x + *w > W) *x = W - *w;
    if (*y + *h > H) *y = H - *h;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
}

static void win_close(int id);
static void files_read(struct win *w);
static int win_open(int kind, const char *path) {
    if (kind != K_FILES && kind != K_NOTES && !(kind == K_PAINT && path))                    /* решта вікон - по одному */
        for (int i = 0; i < MAXW; i++)
            if (wins[i].used && wins[i].kind == kind) { wins[i].minimized = 0; raise_win(i); return i; }
    if (kind == K_PAINT && path)                               /* Freedom Draw один: нова картинка - у тому самому вікні */
        for (int i = 0; i < MAXW; i++)
            if (wins[i].used && wins[i].kind == kind) { draw_open(path); wins[i].minimized = 0; raise_win(i); return i; }
    int id = -1;
    for (int i = 0; i < MAXW; i++) if (!wins[i].used) { id = i; break; }
    if (id < 0) return -1;
    struct win *w = &wins[id];
    int off = 24 * (nz % 6);
    w->used = 1; w->kind = kind; w->sel = -1; w->scroll = 0; w->lgen = 0; w->lerr = 0; w->target[0] = 0; memset(&w->list, 0, sizeof w->list);
    w->click_tick = 0; w->click_item = -1; w->len = 0; w->text[0] = 0; w->msg[0] = 0; w->path[0] = 0;
    w->maximized = 0; w->minimized = 0;
    w->msg_err = 0; w->fmode = 0; w->flen = 0; w->fskip = 0; w->finput[0] = 0;
    switch (kind) {
    case K_TERM:  w->x = 24 + off;  w->y = 14 + off;  w->w = TERM_W + 2; w->h = TERM_H + TITLE_H + 1; w->minw = 240; w->minh = 120; break;
    case K_FILES: w->x = 110 + off; w->y = 50 + off;  w->w = 560; w->h = 430; w->minw = 470; w->minh = 220; break;
    case K_NOTES: w->x = 150 + off; w->y = 80 + off;  w->w = 560; w->h = 420; w->minw = 340; w->minh = 180; break;
    case K_BROWSER: w->x = 60 + off; w->y = 24 + off; w->w = 860; w->h = 640; w->minw = 480; w->minh = 240; break;
    case K_NET:   w->x = 200 + off; w->y = 60 + off;  w->w = 600; w->h = 460; w->minw = 580; w->minh = 380; netui_open(); break;
    case K_CALC:  w->x = 620 - off; w->y = 90 + off;  w->w = CALC_WIN_W + 2; w->h = CALC_WIN_H + TITLE_H + 1; w->minw = 250; w->minh = 360; calc_open(); break;
    case K_PAINT: w->x = 40 + off;  w->y = 20 + off;  w->w = DRAW_W + 26; w->h = DRAW_H + 104 + TITLE_H + 1; w->minw = 480; w->minh = 260; break;
    case K_DISKS: w->x = 120 + off; w->y = 50 + off;  w->w = DISK_WIN_W + 2; w->h = DISK_WIN_H + TITLE_H + 1; w->minw = 640; w->minh = 380; diskui_open(); break;
    case K_LOOK:  w->x = 260 + off; w->y = 70 + off;  w->w = 520; w->h = 495; w->minw = 520; w->minh = 495; break;
    case K_CLOCK: w->x = 180 + off; w->y = 30 + off;  w->w = CLOCK_WIN_W + 2; w->h = CLOCK_WIN_H + TITLE_H + 1; w->minw = w->w; w->minh = w->h; break;
    default:      w->x = 330;       w->y = 130;       w->w = 420; w->h = 330; w->minw = 380; w->minh = 300; break;
    }
    fit_rect(&w->x, &w->y, &w->w, &w->h);                       /* нове вікно завжди цілком на екрані */
    if (kind == K_NOTES) {
        scat(scat(w->path, ""), path ? path : "/home/user/untitled.txt");
        notes_load(w);
    }
    if (kind == K_FILES) { scat(scat(w->path, ""), path ? path : "/"); files_read(w); }
    zo[nz++] = id;
    if ((kind == K_BROWSER && browser_open()) || (kind == K_PAINT && draw_open(path))) { win_close(id); return -1; }
    return id;
}

static void win_close(int id) {
    int pos = -1;
    for (int i = 0; i < nz; i++) if (zo[i] == id) pos = i;
    if (pos >= 0) { for (int i = pos; i < nz - 1; i++) zo[i] = zo[i + 1]; nz--; }
    wins[id].used = 0;
    if (wins[id].kind == K_PAINT) draw_close();
    if (wins[id].kind == K_FILES) vlist_free(&wins[id].list);
    if (drag == id) drag = -1;
    if (cap == id) cap = -1;
    if (rs_win == id) rs_win = -1;
}

int gui_focus_terminal(void) {
    int f = focus_id();
    return f < 0 || wins[f].kind == K_TERM;
}

/* ---- вміст вікна "Файли": читаємо один раз і тримаємо, доки щось не зміниться ---- */
static uint32_t files_gen(void) { return fs_generation() + vfs_generation(); }
static int at_root(const struct win *w) { return !w->path[1]; }
static int nvols(const struct win *w) { int n = 0; if (at_root(w)) while (vfs_mount(n)) n++; return n; }      /* у корені перші рядки - розділи дисків */
static int files_n(const struct win *w) { return nvols(w) + (int)w->list.n; }
#define NO_FREE (~0ull)
static void files_read(struct win *w) {
    for (int k = 0; k < 2; k++) {
        vlist_free(&w->list);
        w->lerr = vfs_list(w->path, &w->list);
        if (w->lerr != FS_ENOENT && w->lerr != FS_ENOTDIR) break;
        w->path[0] = '/'; w->path[1] = 0; w->sel = -1; w->scroll = 0; w->fmode = 0;      /* каталог зник (або розділ від'єднали) */
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < w->list.n; i++) {       /* .look - налаштування вигляду; /mnt замінюють самі розділи */
        const struct vent *v = &w->list.v[i];
        if (v->name[0] == '.' || (at_root(w) && vfs_mount(0) && ks_eq(v->name, "mnt"))) continue;
        w->list.v[n++] = *v;
    }
    w->list.n = n; w->lgen = files_gen();
    uint64_t total;
    w->lro = vfs_ro(w->path); if (vfs_space(w->path, &total, &w->lfree)) w->lfree = NO_FREE;      /* тут, а не в малюванні: диск може бути зайнятий */
    if (w->sel >= files_n(w)) w->sel = -1;
}
struct fitem { char name[160]; const char *real; uint8_t dir, ro, odd, vol; uint64_t size; };
static int files_at(const struct win *w, int k, struct fitem *f) {      /* рядок k; 0 = такого немає */
    int nv = nvols(w);
    memset(f, 0, sizeof *f);
    if (k < 0 || k >= files_n(w)) return 0;
    if (k < nv) {
        const struct vmount *m = vfs_mount(k);
        ks_cpy(f->name, m->vol->label[0] ? m->vol->label : "Диск", sizeof f->name);
        ks_cat(f->name, " (", sizeof f->name); ks_cat(f->name, m->name, sizeof f->name); ks_cat(f->name, ", ", sizeof f->name); ks_cat(f->name, m->vol->fs, sizeof f->name); ks_cat(f->name, ")", sizeof f->name);
        f->real = m->name; f->dir = f->vol = 1; f->ro = 1;
        return 1;
    }
    const struct vent *v = &w->list.v[k - nv];
    ks_cpy(f->name, v->name, sizeof f->name);
    f->real = v->name; f->dir = v->type == FS_DIR; f->ro = v->ro; f->odd = v->odd; f->size = v->size;
    return 1;
}
static int files_path(const struct win *w, int k, char *o) {      /* повний шлях рядка; o[VPATH_MAX] */
    struct fitem f;
    if (!files_at(w, k, &f)) return 0;
    ks_cpy(o, f.vol ? "/mnt" : w->path, VPATH_MAX);
    if (o[1]) ks_cat(o, "/", VPATH_MAX);
    if (strlen(o) + strlen(f.real) >= VPATH_MAX) return 0;
    ks_cat(o, f.real, VPATH_MAX);
    return 1;
}

/* ---- копіювання у фоні: великі файли не зупиняють стільницю ---- */
static char fclip[VPATH_MAX];                       /* що скопійовано (Ctrl+C у "Файлах") */
static struct { char from[VPATH_MAX], to[VPATH_MAX]; volatile int state, pct, stop; int result; } job;      /* state: 0 немає, 1 триває, 2 скінчилось */
static int job_tick(void *u, uint64_t done, uint64_t total) { (void)u; job.pct = total ? (int)(done * 100 / total) : 100; return job.stop; }
static void job_task(void *arg) { (void)arg; job.result = vfs_copy(job.from, job.to, 1, job_tick, 0); job.state = 2; }
static void job_start(const char *from, const char *to) {
    ks_cpy(job.from, from, VPATH_MAX); ks_cpy(job.to, to, VPATH_MAX);
    job.pct = job.stop = 0; job.state = 1;
    if (task_create_big("copy", job_task, 0, 64u * 1024) < 0) job_task(0);      /* немає вільної задачі - копіюємо тут же */
}

/* ================= тло стільниці і вигляд ================= */
static int wall = 0;                                /* номер шпалер */
static uint32_t *wall_px;                           /* готове тло на весь екран (0 - забракло пам'яті) */
static int wall_done = -1;
static int res_pref = -1;                           /* вибраний режим із gfx_modes (-1 - типовий) */
static int res_want = -1;                           /* режим, на який треба перемкнутись після кліку */
static int res_err;                                 /* 1 - останнє перемикання не вдалося */
#define WALLS 4
static const char *const wall_name[WALLS] = { "Карпати", "Світанок", "Поле", "Ніч" };
static const struct { uint32_t a, b, c; int hills; uint32_t h[4]; } walls[WALLS] = {      /* небо згори, посередині, внизу; гори від далеких до близьких */
    { 0x1E3A5F, 0x4E86B8, 0xCFE3F1, 4, { 0x8FB3CC, 0x5C8AA8, 0x35617E, 0x173B52 } },
    { 0x3B2A5E, 0xD8697A, 0xFFD9A0, 4, { 0xB5627A, 0x7E4468, 0x4C2E55, 0x281B3B } },
    { 0x1D5FBF, 0x4F97E8, 0xBFE0FB, 2, { 0xF2C230, 0xE0A512, 0, 0 } },
    { 0x050B18, 0x0E1D3A, 0x274472, 3, { 0x1B3157, 0x12233F, 0x0A1528, 0 } } };

static uint32_t mix3(uint32_t a, uint32_t b, int t) {      /* t: 0..256 */
    uint32_t o = 0;
    for (int s = 0; s < 24; s += 8) o |= (uint32_t)((int)(a >> s & 255) + ((int)(b >> s & 255) - (int)(a >> s & 255)) * t / 256) << s;
    return o;
}
static int wave(int x) {                            /* плавна хвиля з періодом 1024: -256..256 */
    x &= 1023;
    int neg = x >= 512; x &= 511;
    int v = x * (512 - x) / 256;
    return neg ? -v : v;
}
static uint32_t wall_at(int n, int x, int y, int W, int H) {      /* колір пікселя шпалер; координати масштабуються */
    int t = y * 512 / H;
    uint32_t c = t < 256 ? mix3(walls[n].a, walls[n].b, t) : mix3(walls[n].b, walls[n].c, t - 256);
    int u = x * 1024 / W, v = y * 4096 / H;
    for (int i = 0; i < walls[n].hills; i++) {
        int top = n == 2 ? 2600 + i * 500 + wave(u / 2 + i * 300) * (3 - i) / 4 : 2050 + i * 480 + wave(u + i * 260) + wave(u * 3 + i * 410) / 2 + wave(u * 7 + i * 130) / 6;
        int d = v - top;
        if (d >= 6) c = walls[n].h[i]; else if (d > 0) c = mix3(c, walls[n].h[i], d * 256 / 6);
    }
    return c;
}
static void wall_make(void) {
    int W = gfx_w(), H = gfx_h();
    if (wall_done == wall) return;
    if (!wall_px) wall_px = kmalloc((uint32_t)W * (uint32_t)H * 4);
    wall_done = wall;
    if (!wall_px) return;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) wall_px[y * W + x] = wall_at(wall, x, y, W, H);
    if (wall == 3) for (uint32_t i = 0, r = 7; i < 160; i++) {      /* зорі */
        r = r * 1103515245u + 12345u; int x = (int)(r >> 8) % W, y = (int)(r >> 4 & 0xFFFF) % (H / 2), k = (int)(r >> 28) * 10 + 40;
        wall_px[y * W + x] = mix3(wall_px[y * W + x], C_WHITE, k > 256 ? 256 : k);
    }
}
#define LOOK_FILE "/home/user/.look"
static void look_save(void) {                       /* шрифт, шпалери і, якщо вибрано, режим */
    char b[8] = { (char)('0' + (ui_font == TF_ARSENAL ? 2 : ui_font == TF_FIXEL)), (char)('0' + wall), '\n', 0, 0 };
    uint32_t n = 3;
    if (res_pref >= 0) { b[2] = (char)('0' + res_pref); b[3] = '\n'; n = 4; }
    fs_write_path(0, LOOK_FILE, b, n, 0);
}
static void look_load(void) {
    res_pref = -1;
    const struct fs_node *n = fs_get(fs_resolve(0, LOOK_FILE));
    if (!n || n->type != FS_FILE || n->size < 2) return;
    int f = n->data[0] - '0', w = n->data[1] - '0';
    ui_font = f == 0 ? 0 : f == 2 ? TF_ARSENAL : TF_FIXEL;
    if (w >= 0 && w < WALLS) wall = w;
    if (n->size >= 3 && n->data[2] >= '0' && n->data[2] < '0' + GFX_MODES) res_pref = n->data[2] - '0';
}

/* ================= малювання ================= */
static void draw_desktop(void) {
    int W = gfx_w(), H = gfx_h(), x0, y0, x1, y1;
    uint32_t *bb = gfx_surface(&x0, &y0, &x1, &y1);
    wall_make();
    for (int y = y0; y < y1; y++) {
        if (!wall_px) { gfx_rect(0, y, W, 1, mix3(walls[wall].a, walls[wall].c, y * 256 / H)); continue; }
        for (int x = x0; x < x1; x++) bb[y * W + x] = wall_px[y * W + x];
    }
    ui_text(W - 24 - ui_text_w("Freedom OS", 30, 1), H - TASK_H - 24, "Freedom OS", 30, 1, wall == 2 ? 0x8A5A00 : 0xE2E8F0);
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
    if (ui_caret) gfx_rect(cx + px * 8, cy + py * 16 + 13, 8, 2, C_WHITE);
    (void)w;
}

#define LIST_Y 84                                   /* де в "Файлах" починається список */
#define ROW 30
static int files_rows(int ch) { int n = (ch - LIST_Y - 4) / ROW; return n < 1 ? 1 : n; }

static void draw_files(struct win *w, int cx, int cy, int cw, int ch) {
    int prot = w->lro, n = files_n(w); struct fitem f; char sz[48];
    gfx_rect(cx, cy, cw, ch, C_WHITE);
    gfx_rect(cx, cy, cw, LIST_Y - 4, UI_PANEL);
    gfx_rect(cx, cy + LIST_Y - 4, cw, 1, UI_LINE);
    ui_button(cx + 10, cy + 8, 90, 30, "↑ Вгору", UB_PLAIN, !at_root(w));
    ui_button(cx + 108, cy + 8, 104, 30, "Новий файл", UB_PLAIN, !prot);
    ui_button(cx + 220, cy + 8, 104, 30, "Нова папка", UB_PLAIN, !prot);
    ui_button(cx + 332, cy + 8, 96, 30, "Видалити", UB_DANGER, files_at(w, w->sel, &f) && !f.ro && !prot);
    gfx_clip(cx, cy + 44, cw, LIST_Y - 48);
    int base = ui_mid(cy + 46, 28, 14);
    if (job.state == 1) {
        char q[96]; q[0] = 0; scat(q, "Копіюю... "); u2s((uint32_t)job.pct, sz); scat(scat(q, sz), "%   (Esc - скасувати)");
        ui_text(cx + 14, base, q, 14, 0, UI_ACCENT);
    } else if (w->fmode == 0) {
        int right = cx + cw - 14;
        if (w->msg[0]) { right -= ui_text_w(w->msg, 14, 0); ui_text(right, base, w->msg, 14, 0, w->msg_err ? UI_RED : UI_GREEN); }
        else if (w->lfree != NO_FREE) { char q[64] = "вільно "; size_text(w->lfree, sz, sizeof sz); ks_cat(q, sz, sizeof q); right -= ui_text_w(q, 14, 0); ui_text(right, base, q, 14, 0, UI_DIM); }
        if (prot) { right -= ui_text_w("лише читання", 14, 0) + 14; ui_text(right, base, "лише читання", 14, 0, 0xB45309); }
        ui_text_fit(cx + 14, base, right - cx - 28, w->path, 14, 0, UI_INK);
    } else {
        ui_button(cx + cw - 188, cy + 46, 82, 28, "Гаразд", w->fmode == 3 ? UB_DANGER : UB_ACCENT, 1);
        ui_button(cx + cw - 100, cy + 46, 90, 28, "Скасувати", UB_PLAIN, 1);
        if (w->fmode == 3) {
            char q[240]; struct vstat st; q[0] = 0;
            ks_cat(q, "Видалити «", sizeof q); ks_cat(q, vfs_base(w->target), sizeof q - 60);
            ks_cat(q, !vfs_stat(w->target, &st) && st.type == FS_DIR ? "» з усім вмістом?" : "»?", sizeof q);
            ui_text_fit(cx + 14, base, cw - 214, q, 14, 0, UI_RED);
        } else {
            int lx = ui_text(cx + 14, base, w->fmode == 1 ? "Ім'я файлу:" : "Ім'я папки:", 14, 0, UI_INK) + 8;
            ui_input(lx, cy + 46, cx + cw - 196 - lx, 28, w->finput, ui_caret);
        }
    }
    int vis = files_rows(ch);
    if (w->scroll > n - vis) w->scroll = n - vis;
    if (w->scroll < 0) w->scroll = 0;
    gfx_clip(cx, cy + LIST_Y - 2, cw, ch - LIST_Y + 2);
    for (int k = w->scroll; k < n; k++) {
        int y = cy + LIST_Y + (k - w->scroll) * ROW, b = ui_mid(y, ROW, 14);
        if (y >= cy + ch) break;
        if (!files_at(w, k, &f)) continue;
        if (k == w->sel) ui_round(cx + 6, y + 1, cw - 12, ROW - 2, 8, 0xFFDBEAFE);
        ui_icon(f.vol ? IC_DRIVE : f.dir ? IC_FOLDER : is_picture(f.name) ? IC_IMAGE : IC_FILE, cx + 14, y + 4, 22);
        ui_text_fit(cx + 46, b, cw - 160, f.name, 14, 0, f.odd ? UI_FAINT : UI_INK);
        if (!f.dir) { size_text(f.size, sz, sizeof sz); ui_text(cx + cw - 20 - ui_text_w(sz, 14, 0), b, sz, 14, 0, UI_DIM); }
    }
    if (n > vis) { int H = ch - LIST_Y - 4, h = H * vis / n; if (h < 16) h = 16; ui_round(cx + cw - 8, cy + LIST_Y + (int)((int64_t)(H - h) * w->scroll / (n - vis)), 5, h, 2, 0xFFC3CCDA); }
    if (w->lerr) ui_text(cx + 16, cy + LIST_Y + 24, err_uk(w->lerr), 14, 0, UI_RED);
    else if (n == 0) ui_text(cx + 16, cy + LIST_Y + 24, "Тут поки порожньо", 14, 0, UI_DIM);
}

#define NOTE_SIZE 15
#define NOTE_LINE 22
/* Розкладка тексту по рядках вікна. Повертає номер останнього рядка; draw=1 - ще й малює (пропускаючи skip перших рядків) */
static int notes_layout(struct win *w, int width, int tx, int ty, int skip, int maxy, int draw, int *lastx) {
    int x = 0, row = 0, from = 0, i = 0;                 /* x - ширина рядка, у 1/64 */
    char line[1200];
    for (;;) {
        int n = 1, a = 0, end = i >= w->len;
        if (!end) {
            while (i + n < w->len && ((uint8_t)w->text[i + n] & 0xC0) == 0x80) n++;
            a = txt_width(ui_font, NOTE_SIZE, w->text + i, (uint32_t)n);
        }
        int nl = !end && w->text[i] == '\n';
        if (end || nl || x + a > width * 64 || i - from + n >= (int)sizeof line) {
            if (draw && row >= skip && ty + (row - skip + 1) * NOTE_LINE <= maxy + 4) {
                for (int k = from; k < i; k++) line[k - from] = w->text[k];
                line[i - from] = 0;
                ui_text(tx, ty + (row - skip) * NOTE_LINE + 16, line, NOTE_SIZE, 0, UI_INK);
            }
            if (end) { *lastx = x >> 6; return row; }
            row++; x = 0;
            if (nl) i++;
            from = i;
            if (nl) continue;
        }
        x += a; i += n;
    }
}

static void draw_notes(struct win *w, int cx, int cy, int cw, int ch) {
    gfx_rect(cx, cy, cw, ch, C_WHITE);
    gfx_rect(cx, cy, cw, 46, UI_PANEL);
    gfx_rect(cx, cy + 46, cw, 1, UI_LINE);
    ui_button(cx + 10, cy + 8, 100, 30, "Зберегти", UB_ACCENT, 1);
    ui_text(cx + 122, ui_mid(cy + 8, 30, 14), w->msg[0] ? w->msg : "Ctrl+S", 14, 0, !w->msg[0] ? UI_FAINT : w->msg_err ? UI_RED : UI_GREEN);
    gfx_clip(cx, cy + 47, cw, ch - 47);
    int width = cw - 32, tx = cx + 16, ty = cy + 58, rows_vis = (ch - 58 - 6) / NOTE_LINE, lastx;
    if (width < 40) width = 40;
    if (rows_vis < 1) rows_vis = 1;
    int lastrow = notes_layout(w, width, tx, ty, 0, cy + ch, 0, &lastx);        /* спершу міряємо */
    int skip = lastrow >= rows_vis ? lastrow - rows_vis + 1 : 0;                /* прокрутка до курсора */
    notes_layout(w, width, tx, ty, skip, cy + ch, 1, &lastx);
    if (ui_caret) gfx_rect(tx + lastx + 1, ty + (lastrow - skip) * NOTE_LINE + 1, 1, 19, UI_INK);
}

static void draw_about(int cx, int cy, int cw, int ch) {
    gfx_rect(cx, cy, cw, ch, C_WHITE);
    char b[96], t[24]; int y = cy + 116;
    ui_icon(IC_LOGO, cx + 24, cy + 20, 64);
    ui_text(cx + 104, cy + 52, "Freedom OS", 28, 1, UI_INK);
    ui_text(cx + 104, cy + 76, "Версія 1.8, написана мовою C з нуля", 14, 0, UI_DIM);
    gfx_rect(cx + 24, cy + 98, cw - 48, 1, UI_LINE);
#define LINE(k, v) do { ui_text(cx + 24, y + 6, k, 14, 0, UI_DIM); ui_text_fit(cx + 140, y + 6, cw - 160, v, 14, 0, UI_INK); y += 26; } while (0)
    struct heap_stats hs;
    heap_get_stats(&hs);
    b[0] = 0; u2s(sys_ram_kb / 1024, t); scat(scat(b, t), " МБ, вільно "); u2s((uint32_t)(hs.free_bytes >> 20), t); scat(scat(b, t), " МБ"); LINE("Пам'ять", b);
    b[0] = 0;
    const struct disk *hd = disk_get(0);
    if (hd) { size_text(hd->dev.sectors * 512, t, sizeof t); scat(scat(scat(b, hd->model), ", "), t); if (disk_get(1)) scat(b, " та інші"); } else scat(b, "немає, файли живуть у пам'яті");
    LINE("Диск", b);
    LINE("Файли", persist_ready() ? "зберігаються автоматично" : "на диск не зберігаються");
    hms(sched_now() / 100, t); LINE("Час роботи", t);
    int tasks = 0;
    for (int i = 0; i < MAX_TASKS; i++) { const struct task *k = task_get(i); if (k && k->state != T_UNUSED) tasks++; }
    u2s((uint32_t)tasks, t); LINE("Задач", t);
    LINE("Розкладка", "Alt+Shift перемикає EN / УК");
}

/* ---- "Вигляд": шрифт, шпалери і роздільна здатність ---- */
static const struct { int fl; const char *name, *by; } look_fonts[3] = { { TF_FIXEL, "Fixel", "MacPaw, AlfaBravo" }, { TF_ARSENAL, "Arsenal", "Андрій Шевченко" }, { 0, "Roboto", "Google" } };
static void look_font_box(int i, int cw, int *x, int *w) { *w = (cw - 48 - 24) / 3; *x = 24 + i * (*w + 12); }
#define RES_Y 344                                   /* перший ряд кнопок режимів */
static void look_res_box(int i, int cw, int *x, int *y, int *w) { *w = (cw - 48 - 16) / 3; *x = 24 + i % 3 * (*w + 8); *y = RES_Y + i / 3 * 36; }
static void res_name(int w, int h, char *out) {
    out[0] = 0; u2s((uint32_t)w, out);
    char *e = scat(out, "×");
    u2s((uint32_t)h, e);
}
static void draw_look(int cx, int cy, int cw, int ch) {
    int x, wd, x0, y0, x1, y1, save = ui_font;
    gfx_rect(cx, cy, cw, ch, C_WHITE);
    ui_text(cx + 24, cy + 32, "Шрифт", 16, 1, UI_INK);
    for (int i = 0; i < 3; i++) {
        look_font_box(i, cw, &x, &wd);
        int on = look_fonts[i].fl == save;
        if (on) ui_round(cx + x - 2, cy + 44, wd + 4, 104, 13, 0xFF000000u | UI_ACCENT);
        ui_card(cx + x, cy + 46, wd, 100, 11, C_WHITE, on ? C_WHITE : UI_LINE);
        ui_font = look_fonts[i].fl;                      /* кожен зразок - власним шрифтом */
        ui_text(cx + x + 12, cy + 84, "Аа Її Ґґ", 26, 0, UI_INK);
        ui_text(cx + x + 12, cy + 112, look_fonts[i].name, 15, 1, UI_INK);
        ui_text_fit(cx + x + 12, cy + 132, wd - 20, look_fonts[i].by, 12, 0, UI_DIM);
        ui_font = save;
    }
    ui_text(cx + 24, cy + 182, "Шпалери", 16, 1, UI_INK);
    uint32_t *bb = gfx_surface(&x0, &y0, &x1, &y1); int W = gfx_w(), tw = (cw - 48 - 36) / 4, th = tw * 3 / 4;
    for (int i = 0; i < WALLS; i++) {
        int bx = cx + 24 + i * (tw + 12), by = cy + 196;
        if (i == wall) ui_round(bx - 4, by - 4, tw + 8, th + 8, 6, 0xFF000000u | UI_ACCENT);
        if (i == wall) gfx_rect(bx - 2, by - 2, tw + 4, th + 4, C_WHITE);
        for (int yy = 0; yy < th; yy++) for (int xx = 0; xx < tw; xx++) { int X = bx + xx, Y = by + yy; if (X >= x0 && X < x1 && Y >= y0 && Y < y1) bb[Y * W + X] = wall_at(i, xx, yy, tw, th); }
        ui_text(bx + (tw - ui_text_w(wall_name[i], 13, 0)) / 2, by + th + 22, wall_name[i], 13, 0, UI_DIM);
    }
    ui_text(cx + 24, cy + 330, "Роздільна здатність", 16, 1, UI_INK);
    int can = 0;
    for (int i = 0; i < GFX_MODES; i++) {
        int bx, by, on = gfx_modes[i].w == gfx_w() && gfx_modes[i].h == gfx_h(), ok = gfx_can_set_mode(gfx_modes[i].w, gfx_modes[i].h);
        char name[24];
        res_name(gfx_modes[i].w, gfx_modes[i].h, name);
        look_res_box(i, cw, &bx, &by, &wd);
        ui_button(cx + bx, cy + by, wd, 30, name, on ? UB_ACCENT : UB_PLAIN, on || ok);
        can |= ok;
    }
    if (res_err) ui_text(cx + 24, cy + ch - 22, "Не вдалося змінити режим: замало пам'яті.", 13, 0, UI_RED);
    else ui_text(cx + 24, cy + ch - 22, can ? "Вибір запам'ятовується на диску." : "Зміна режиму доступна у QEMU та VirtualBox.", 13, 0, UI_FAINT);
}
static void look_click(int x, int y, int cw) {
    int bx, w, tw = (cw - 48 - 36) / 4, th = tw * 3 / 4;
    for (int i = 0; i < 3; i++) { look_font_box(i, cw, &bx, &w); if (x >= bx && x < bx + w && y >= 46 && y < 146) { ui_font = look_fonts[i].fl; look_save(); } }
    for (int i = 0; i < WALLS; i++) if (x >= 24 + i * (tw + 12) && x < 24 + i * (tw + 12) + tw && y >= 196 && y < 196 + th) { wall = i; look_save(); }
    for (int i = 0; i < GFX_MODES; i++) {
        int by;
        look_res_box(i, cw, &bx, &by, &w);
        if (x >= bx && x < bx + w && y >= by && y < by + 30 && gfx_can_set_mode(gfx_modes[i].w, gfx_modes[i].h)) res_want = i;      /* перемкне задача стільниці */
    }
}

#define TB_W 34                                     /* кнопка заголовка */
#define TB_H 26
static int btn_x(const struct win *w, int k) { return w->x + w->w - 6 - TB_W - (TB_W + 2) * k; }   /* 0 закрити, 1 розгорнути, 2 згорнути */
static int on_btn(const struct win *w, int k, int x, int y) { return x >= btn_x(w, k) && x < btn_x(w, k) + TB_W && y >= w->y + 4 && y < w->y + 4 + TB_H; }

/* Заокруглені кути: зберігаємо пікселі під ними, малюємо вікно прямокутним, а тоді повертаємо те, що за дугою */
static uint32_t under[4][ROUND * ROUND];
static int arc_cover(int i, int j, int r) {         /* покриття пікселя (i, j) від кута колом радіуса r: 0..256 */
    int a = 2 * (ROUND - i) - 1, b = 2 * (ROUND - j) - 1, d = (int)isqrt32((uint32_t)(a * a + b * b) << 10), c = (64 * r + 32 - d) * 4;
    return c < 0 ? 0 : c > 256 ? 256 : c;
}
static void corners(const struct win *w, int put, uint32_t border) {
    int x0, y0, x1, y1, W = gfx_w(); uint32_t *bb = gfx_surface(&x0, &y0, &x1, &y1);
    for (int k = 0; k < 4; k++) for (int j = 0; j < ROUND; j++) for (int i = 0; i < ROUND; i++) {
        int x = k & 1 ? w->x + w->w - 1 - i : w->x + i, y = k & 2 ? w->y + w->h - 1 - j : w->y + j;
        if (x < x0 || x >= x1 || y < y0 || y >= y1) continue;
        uint32_t *p = &bb[y * W + x], *u = &under[k][j * ROUND + i];
        if (!put) *u = *p; else *p = mix3(*u, mix3(border, *p, arc_cover(i, j, ROUND - 1)), arc_cover(i, j, ROUND));
    }
}

static void draw_window(int id, int focused) {
    ui_caret = focused && ((sched_now() / 50) & 1);
    struct win *w = &wins[id];
    uint32_t border = focused ? 0x8294AE : 0xB4BFCE, ink = focused ? UI_INK : 0x8A97A9;
    gfx_noclip();
    if (!w->maximized) corners(w, 0, 0);
    gfx_rect(w->x, w->y, w->w, w->h, border);
    gfx_rect(w->x + 1, w->y + 1, w->w - 2, TITLE_H - 1, focused ? 0xE9EEF6 : 0xF6F8FB);
    char t[VPATH_MAX + 48];
    t[0] = 0; scat(t, kind_name(w->kind));
    if (w->kind == K_NOTES) scat(scat(t, " — "), w->path);
    if (w->kind == K_PAINT) scat(scat(t, " — "), draw_title());
    if (w->kind == K_BROWSER && browser_title()) { t[0] = 0; scat(t, browser_title()); }
    ui_icon(w->kind, w->x + 10, w->y + 7, 20);
    ui_text_fit(w->x + 38, ui_mid(w->y, TITLE_H, 14), w->w - 170, t, 14, 1, ink);
    for (int k = 0; k < 3; k++) {                       /* кнопки: проста риска, квадрат і хрестик; тло - лише під мишею */
        int bx = btn_x(w, k), by = w->y + 4, mx_ = bx + TB_W / 2, my_ = by + TB_H / 2, h = hot == id * 4 + k;
        uint32_t c = h && !k ? C_WHITE : ink;
        if (h) ui_round(bx, by, TB_W, TB_H, 8, k ? 0xFFD3DCE9 : 0xFFEF4444);
        if (k == 0) for (int i = -4; i <= 4; i++) { gfx_rect(mx_ + i, my_ + i, 2, 1, c); gfx_rect(mx_ + i, my_ - i, 2, 1, c); }
        else if (k == 2) gfx_rect(mx_ - 5, my_, 11, 1, c);
        else if (!w->maximized) gfx_frame(mx_ - 5, my_ - 5, 10, 10, c);
        else { gfx_frame(mx_ - 3, my_ - 5, 8, 8, c); gfx_rect(mx_ - 5, my_ - 3, 8, 8, h ? 0xD3DCE9 : focused ? 0xE9EEF6 : 0xF6F8FB); gfx_frame(mx_ - 5, my_ - 3, 8, 8, c); }
    }
    int cx = w->x + 1, cy = w->y + TITLE_H, cw = w->w - 2, ch = w->h - TITLE_H - 1;
    gfx_clip(cx, cy, cw, ch);
    switch (w->kind) {
    case K_TERM:  gfx_rect(cx, cy, cw, ch, 0x000000); draw_terminal(w, cx, cy); break;
    case K_FILES: draw_files(w, cx, cy, cw, ch); break;
    case K_NOTES: draw_notes(w, cx, cy, cw, ch); break;
    case K_BROWSER: browser_draw(cx, cy, cw, ch); break;
    case K_NET:   netui_draw(cx, cy, cw, ch); break;
    case K_CALC:  calc_draw(cx, cy, cw, ch); break;
    case K_PAINT: draw_draw(cx, cy, cw, ch); break;
    case K_LOOK:  draw_look(cx, cy, cw, ch); break;
    case K_CLOCK: clockui_draw(cx, cy, cw, ch); break;
    case K_DISKS: diskui_draw(cx, cy, cw, ch); break;
    default:      draw_about(cx, cy, cw, ch); break;
    }
    gfx_noclip();
    if (!w->maximized) corners(w, 1, border);
}

/* ================= панель завдань і меню ================= */
#define HOT_START 1000
#define HOT_TASK  1001
static int task_w(void) {                           /* ширина кнопки вікна: усі мають вміститись */
    int n = 0, room = gfx_w() - NET_X - 10 - TASKS_X;
    for (int i = 0; i < MAXW; i++) n += wins[i].used;
    return n && room / n < 158 ? room / n : 158;
}
static int task_at(int x, int y) {                  /* вікно, на чиїй кнопці миша, або -1 */
    int bx = TASKS_X, bw = task_w();
    if (y < gfx_h() - TASK_H + 5 || y >= gfx_h() - 5) return -1;
    for (int i = 0; i < MAXW; i++) { if (!wins[i].used) continue; if (x >= bx && x < bx + bw - 6) return i; bx += bw; }
    return -1;
}
static void draw_taskbar(void) {
    int W = gfx_w(), H = gfx_h(), y0 = H - TASK_H, b = ui_mid(y0, TASK_H, 14), bx = TASKS_X, bw = task_w();
    gfx_noclip();
    gfx_rect(0, y0, W, TASK_H, C_TASK);
    ui_round(BTN_X, y0 + 5, START_W, TASK_H - 10, 10, menu.kind == M_START ? 0xFF2563EB : hot == HOT_START ? 0xFF334155 : 0xFF1E293B);
    ui_icon(IC_LOGO, BTN_X + 10, y0 + 12, 20);
    ui_text(BTN_X + 38, b, "Freedom OS", 14, 1, C_WHITE);
    for (int i = 0; i < MAXW; i++) {
        if (!wins[i].used) continue;
        int act = focus_id() == i;
        ui_round(bx, y0 + 5, bw - 6, TASK_H - 10, 10, act ? 0xFF3B4B66 : hot == HOT_TASK + i ? 0xFF2A3850 : 0xFF1A2438);
        if (act) ui_round(bx + (bw - 6) / 2 - 10, H - 8, 20, 3, 1, 0xFF60A5FA);
        ui_icon(wins[i].kind, bx + 8, y0 + 12, 20);
        if (bw > 70) ui_text_fit(bx + 36, b, bw - 50, kind_name(wins[i].kind), 14, 0, wins[i].minimized ? 0x8FA0B8 : 0xF1F5F9);
        bx += bw;
    }
    struct netif *na = net_active();                                            /* індикатор мережі; клік відкриває "Мережа" */
    ui_round(W - NET_X, y0 + TASK_H / 2 - 4, 8, 8, 4, na ? 0xFF4ADE80 : 0xFF64748B);
    ui_text(W - NET_X + 14, b, na ? (na == net_if(IF_WLAN) ? "Wi-Fi" : "LAN") : "офлайн", 14, 0, na ? 0xE2E8F0 : 0x8FA0B8);
    ui_text(W - 150, b, kb_is_ua() ? "УК" : "EN", 14, 1, 0xFDE68A);
    char t[12]; hms((uint32_t)(clock_local() % 86400), t);
    ui_text(W - 16 - ui_text_w("00:00:00", 14, 0), b, t, 14, 0, 0xF1F5F9);
}

static void menu_add(const char *text, int cmd, int icon, int off) {      /* text = 0 - риска */
    if (menu.n == MENU_MAX) return;
    menu.it[menu.n].text = text; menu.it[menu.n].cmd = cmd; menu.it[menu.n].icon = icon; menu.it[menu.n++].off = off;
}
static int item_h(int i) { return !menu.it[i].text ? 9 : menu.kind == M_START ? MENU_ITEM : 30; }
static void menu_begin(int kind, int win, int arg) { menu.kind = kind; menu.n = 0; menu.hover = -1; menu.win = win; menu.arg = arg; }
static void menu_place(int x, int y) {              /* розмір за вмістом; меню має лишитись на екрані */
    menu.w = menu.kind == M_START ? MENU_W : 120; menu.h = 12;
    for (int i = 0; i < menu.n; i++) { int w = menu.it[i].text ? ui_text_w(menu.it[i].text, 14, 0) + 58 : 0; if (w > menu.w) menu.w = w; menu.h += item_h(i); }
    if (x + menu.w > gfx_w()) x = gfx_w() - menu.w;
    if (y + menu.h > gfx_h() - TASK_H) y = menu.kind == M_START ? gfx_h() - TASK_H - menu.h - 6 : y - menu.h > 0 ? y - menu.h : 0;
    menu.x = x; menu.y = y;
}
static int menu_item_at(int x, int y) {
    if (!menu.kind || x < menu.x + 5 || x >= menu.x + menu.w - 5) return -1;
    for (int i = 0, t = menu.y + 6; i < menu.n; t += item_h(i++)) if (y >= t && y < t + item_h(i)) return menu.it[i].text && !menu.it[i].off ? i : -1;
    return -1;
}
static void draw_menu(void) {
    ui_card(menu.x, menu.y, menu.w, menu.h, 12, C_WHITE, 0xB4BFCE);
    for (int i = 0, y = menu.y + 6; i < menu.n; y += item_h(i++)) {
        int h = item_h(i), tx = menu.x + 16;
        if (!menu.it[i].text) { gfx_rect(menu.x + 12, y + 4, menu.w - 24, 1, UI_LINE); continue; }
        if (i == menu.hover) ui_round(menu.x + 6, y, menu.w - 12, h, 8, 0xFFE4EDFD);
        if (menu.it[i].icon >= 0) ui_icon(menu.it[i].icon, tx - 2, y + (h - (menu.kind == M_START ? 24 : 18)) / 2, menu.kind == M_START ? 24 : 18);
        ui_text(tx + (menu.kind == M_START ? 34 : 26), ui_mid(y, h, 14), menu.it[i].text, 14, 0, menu.it[i].off ? UI_FAINT : UI_INK);
    }
}
static void start_menu(void) {
    static const uint8_t order[] = { K_BROWSER, K_FILES, K_NOTES, K_CALC, K_PAINT, K_TERM };
    menu_begin(M_START, -1, 0);
    for (int i = 0; i < 6; i++) menu_add(kind_name(order[i]), C_OPEN + order[i], order[i], 0);
    menu_add(0, 0, -1, 0);
    menu_add(kind_name(K_NET), C_OPEN + K_NET, K_NET, 0); menu_add(kind_name(K_LOOK), C_OPEN + K_LOOK, K_LOOK, 0); menu_add(kind_name(K_CLOCK), C_OPEN + K_CLOCK, K_CLOCK, 0); menu_add(kind_name(K_DISKS), C_OPEN + K_DISKS, K_DISKS, 0); menu_add(kind_name(K_ABOUT), C_OPEN + K_ABOUT, K_ABOUT, 0);
    menu_add(0, 0, -1, 0);
    menu_add("Перезавантажити", C_REBOOT, IC_POWER, 0);
    menu_place(BTN_X, gfx_h());
}

struct rect { int x, y, w, h; };
static void draw_cursor(int x, int y, int kind) {
    int hx, hy; const struct bitmap *b = ui_cursor(kind, &hx, &hy);
    gfx_noclip();
    if (b) ui_blit(x - hx, y - hy, b);
    else { gfx_rect(x - 1, y - 1, 7, 7, 0x000000); gfx_rect(x, y, 5, 5, C_WHITE); }      /* вказівник не намалювався: забракло пам'яті */
}
static struct rect cursor_box(int x, int y, int kind) {
    int hx, hy; const struct bitmap *b = ui_cursor(kind, &hx, &hy);
    struct rect r = { x - 1, y - 1, 7, 7 };
    if (b) { r.x = x - hx; r.y = y - hy; r.w = b->w; r.h = b->h; }
    return r;
}

/* ================= часткове перемальовування ================= */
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
static void damage_menu(void) { if (menu.kind) damage(menu.x, menu.y, menu.w, menu.h); }
static void damage_win(int id) {
    const struct win *w = &wins[id];
    if (w->used && !w->minimized) damage(w->x, w->y, w->w, w->h);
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
            if (w->minimized || r->x < w->x || r->y < w->y || r->x + r->w > w->x + w->w || r->y + r->h > w->y + w->h) continue;
            int sx = r->x < w->x + ROUND || r->x + r->w > w->x + w->w - ROUND, sy = r->y < w->y + ROUND || r->y + r->h > w->y + w->h - ROUND;
            if (w->maximized || !sx || !sy) break;       /* за заокругленим кутом видно те, що нижче */
        }
    gfx_bounds(r->x, r->y, r->w, r->h);
    if (from < 0) { draw_desktop(); from = 0; }
    for (int k = from; k < nz; k++) {
        const struct win *w = &wins[zo[k]];
        struct rect b = { w->x, w->y, w->w, w->h };
        if (!w->minimized && overlap(r, &b)) draw_window(zo[k], zo[k] == fid);
    }
    if (r->y + r->h > gfx_h() - TASK_H) draw_taskbar();
    if (menu.kind) draw_menu();
    gfx_bounds(0, 0, gfx_w(), gfx_h());
}

/* Курсор лежить у задньому буфері поверх сцени, а пікселі під ним - у cur_under. Рух миші лише повертає їх
 * на місце і малює курсор деінде: сцена не перемальовується, на екран копіюються дві маленькі ділянки. */
static uint32_t cur_under[CUR_MAX * CUR_MAX];
static struct rect cur_box;                          /* w = 0 - курсора в буфері немає */
static int cur_px, cur_py, cur_kind = CUR_ARROW;

static void present(const struct rect *r) { gfx_present_rect(r->x, r->y, r->w, r->h); }

static void repaint(int x, int y, int kind) {        /* змінені ділянки + курсор у точці (x, y) */
    int moved = !cur_box.w || x != cur_px || y != cur_py || kind != cur_kind;
    if (!ndmg && !moved) return;
    struct rect old = cur_box, box = cursor_box(x, y, kind);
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

/* ================= зміна роздільної здатності ================= */
static void screen_changed(void) {                   /* все, що залежить від розміру екрана */
    int W = gfx_w(), H = gfx_h();
    kfree(wall_px); wall_px = 0; wall_done = -1;     /* тло намалюється заново */
    cur_box.w = 0; ndmg = 0; menu.kind = M_NONE;
    drag = cap = rs_win = hot = -1;
    uint32_t f = irq_save();
    if (mx >= W) mx = W - 1;
    if (my >= H) my = H - 1;
    irq_restore(f);
    for (int i = 0; i < MAXW; i++) {
        struct win *w = &wins[i];
        if (!w->used) continue;
        if (w->maximized) { fit_rect(&w->rx, &w->ry, &w->rw, &w->rh); w->x = 0; w->y = 0; w->w = W; w->h = H - TASK_H; }
        else fit_rect(&w->x, &w->y, &w->w, &w->h);
    }
    damage_all();
}
static void apply_resolution(int i) {
    res_err = gfx_set_mode(gfx_modes[i].w, gfx_modes[i].h) != GFX_OK;
    if (res_err) return;
    res_pref = i;
    look_save();
    screen_changed();
}

/* ================= події ================= */
static int inside(int px, int py, int x, int y, int w, int h) { return px >= x && px < x + w && py >= y && py < y + h; }

static void notes_save(struct win *w) {
    struct vstat st;
    w->msg[0] = 0; w->msg_err = 1;
    if (!vfs_stat(w->path, &st) && st.size >= sizeof w->text) {      /* у вікно вмістився лише початок: запис обрізав би файл */
        scat(w->msg, "Файл завеликий для Блокнота");
        return;
    }
    int r = vfs_save(w->path, w->text, (uint32_t)w->len, 0);
    ks_cpy(w->msg, r == 0 ? "Збережено" : err_uk(r), sizeof w->msg); w->msg_err = r != 0;
    if (r == 0) sys_autosync();                          /* одразу на диск, не чекаючи шелла */
}

static void clip_set(const char *s, int n);
static void notes_key(struct win *w, uint8_t b) {
    if (b == GK_SAVE) { notes_save(w); return; }
    if (b == GK_COPY) { clip_set(w->text, w->len); w->msg[0] = 0; w->msg_err = 0; scat(w->msg, "Скопійовано"); return; }
    if (b == GK_PASTE) { for (const char *c = ui_clip; *c; c++) if ((uint8_t)*c >= 32 || *c == '\n') notes_key(w, (uint8_t)*c); return; }
    w->msg[0] = 0;
    if (b == 0x08) {                                     /* Backspace: видалити цілий символ UTF-8 */
        if (w->len > 0) { do { w->len--; } while (w->len > 0 && ((uint8_t)w->text[w->len] & 0xC0) == 0x80); }
    } else if ((b == '\n' || b >= 32) && b != 127 && w->len < 4095) {
        w->text[w->len++] = (char)b;
    }
    w->text[w->len] = 0;
}

static void fmsg(struct win *w, const char *text, int err) {
    ks_cpy(w->msg, text, sizeof w->msg); w->msg_err = err;
}

static void files_go(struct win *w, const char *path) { ks_cpy(w->path, path, VPATH_MAX); w->sel = -1; w->click_item = -1; w->fmode = 0; w->msg[0] = 0; w->scroll = 0; files_read(w); }
static void files_confirm(struct win *w) {                /* Enter / "Гаразд" */
    static char p[VPATH_MAX];
    if (w->fmode == 1 || w->fmode == 2) {
        if (w->flen == 0) { fmsg(w, "Введіть ім'я", 1); return; }
        ks_cpy(p, w->path, sizeof p);
        if (p[1]) ks_cat(p, "/", sizeof p);
        ks_cat(p, w->finput, sizeof p);
        int r = vfs_create(p, w->fmode == 1 ? FS_FILE : FS_DIR);
        if (r < 0) { fmsg(w, err_uk(r), 1); w->fmode = 0; return; }
        fmsg(w, w->fmode == 1 ? "Файл створено" : "Папку створено", 0);
        w->fmode = 0;
        files_read(w);
        struct fitem f;
        for (int k = 0; files_at(w, k, &f); k++) if (ks_eq(f.real, w->finput)) { w->sel = k; if (k < w->scroll || k > w->scroll + 8) w->scroll = k - 4; }      /* виділити щойно створене */
    } else if (w->fmode == 3) {
        int r = vfs_remove(w->target, 1, sys_shell_cwd());
        w->fmode = 0; w->sel = -1;
        if (r < 0) fmsg(w, r == FS_EBUSY ? "Папка використовується" : err_uk(r), 1); else fmsg(w, "Видалено", 0);
        files_read(w);
    }
}
static void files_copy(struct win *w, int k) { if (files_path(w, k, fclip)) fmsg(w, "Скопійовано. Відкрийте потрібну папку і вставте", 0); }
static void files_paste(struct win *w) {
    if (!fclip[0] || job.state == 1) return;
    if (vfs_ro(w->path)) { fmsg(w, err_uk(FS_EROFS), 1); return; }
    w->msg[0] = 0;
    job_start(fclip, w->path);
}

static void files_key(struct win *w, uint8_t b) {
    if (b == 27 && job.state == 1) { job.stop = 1; return; }
    if (w->fmode == 0) {
        if (b == GK_COPY) files_copy(w, w->sel); else if (b == GK_PASTE) files_paste(w);
        return;
    }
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

static void files_open(struct win *w, int k) {            /* папку - тут, файл - у відповідній програмі */
    static char p[VPATH_MAX]; struct fitem f;
    if (!files_at(w, k, &f) || !files_path(w, k, p)) return;
    if (f.odd) { fmsg(w, err_uk(FS_ENOTSUP), 1); return; }
    if (f.dir) files_go(w, p); else { w->click_item = -1; win_open(is_picture(f.name) ? K_PAINT : K_NOTES, p); }
}
static void files_duplicate(struct win *w, int k) {
    static char from[VPATH_MAX], to[VPATH_MAX]; char num[12]; struct fitem f; struct vstat st;
    if (!files_at(w, k, &f) || f.dir || !files_path(w, k, from) || job.state == 1) return;
    int dot = 0, base = (int)(vfs_base(from) - from);
    for (int i = base + 1; from[i]; i++) if (from[i] == '.') dot = i;
    for (uint32_t q = 2; q < 100; q++) {                    /* звіт.txt -> звіт-2.txt */
        ks_cpy(to, from, sizeof to);
        if (dot) to[dot] = 0;
        num[0] = 0; ks_catu(num, q, sizeof num); ks_cat(to, "-", sizeof to); ks_cat(to, num, sizeof to); if (dot) ks_cat(to, from + dot, sizeof to);
        if (vfs_stat(to, &st) == FS_ENOENT) break;
    }
    w->msg[0] = 0;
    job_start(from, to);
}
static void files_start_input(struct win *w, int mode) {
    if (vfs_ro(w->path)) { fmsg(w, err_uk(FS_EROFS), 1); return; }
    w->fmode = mode; w->flen = 0; w->fskip = 0; w->finput[0] = 0; w->msg[0] = 0;
}

static void files_start_delete(struct win *w) {
    struct fitem f;
    if (!files_at(w, w->sel, &f)) { fmsg(w, "Спершу виберіть файл чи папку", 1); return; }
    if (f.ro || vfs_ro(w->path)) { fmsg(w, err_uk(FS_EROFS), 1); return; }
    if (files_path(w, w->sel, w->target)) { w->fmode = 3; w->msg[0] = 0; }
}

static void content_click(int id, int x, int y) {
    struct win *w = &wins[id];
    int cx = w->x + 1, cy = w->y + TITLE_H, cw = w->w - 2;
    if (w->kind == K_FILES) {
        int n = files_n(w);
        if (inside(x, y, cx + 10, cy + 8, 90, 30)) {                      /* вгору */
            static char up[VPATH_MAX];
            ks_cpy(up, w->path, sizeof up); vfs_parent(up);
            files_go(w, ks_eq(up, "/mnt") && vfs_mount(0) ? "/" : up);     /* розділи видно прямо в корені */
            return;
        }
        if (inside(x, y, cx + 108, cy + 8, 104, 30)) { files_start_input(w, 1); return; }
        if (inside(x, y, cx + 220, cy + 8, 104, 30)) { files_start_input(w, 2); return; }
        if (inside(x, y, cx + 332, cy + 8, 96, 30)) { files_start_delete(w); return; }
        if (w->fmode && inside(x, y, cx + cw - 188, cy + 46, 82, 28)) { files_confirm(w); return; }
        if (w->fmode && inside(x, y, cx + cw - 100, cy + 46, 90, 28)) { w->fmode = 0; return; }
        if (y < cy + LIST_Y || x >= cx + cw) return;
        int k = (y - (cy + LIST_Y)) / ROW + w->scroll;
        if (k >= n) { w->sel = -1; return; }
        uint32_t now = sched_now();
        if (w->click_item == k && now - w->click_tick < 40) files_open(w, k);      /* подвійний клік */
        else { w->sel = k; w->click_item = k; w->click_tick = now; }
    } else if (w->kind == K_NOTES) {
        if (inside(x, y, cx + 10, cy + 8, 100, 30)) notes_save(w);
    } else if (w->kind == K_BROWSER) browser_press(x - cx, y - cy);
    else if (w->kind == K_NET) netui_press(x - cx, y - cy);
    else if (w->kind == K_CALC) calc_press(x - cx, y - cy);
    else if (w->kind == K_PAINT) { cap = id; draw_press(x - cx, y - cy); }
    else if (w->kind == K_LOOK) look_click(x - cx, y - cy, cw);
    else if (w->kind == K_CLOCK) clockui_press(x - cx, y - cy);
    else if (w->kind == K_DISKS) { const char *p = diskui_press(x - cx, y - cy); if (p) win_open(K_FILES, p); }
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

static int top_at(int x, int y) {                    /* вікно під точкою або -1 */
    if (y >= gfx_h() - TASK_H) return -1;
    for (int k = nz - 1; k >= 0; k--) { const struct win *w = &wins[zo[k]]; if (!w->minimized && inside(x, y, w->x, w->y, w->w, w->h)) return zo[k]; }
    return -1;
}
static int hover_kind(int x, int y) {                /* який вказівник показати над точкою (x, y) */
    int id = menu.kind ? -1 : top_at(x, y);
    if (id < 0) return CUR_ARROW;
    struct win *w = &wins[id];
    for (int b = 0; b < 3; b++) if (on_btn(w, b, x, y)) return CUR_ARROW;
    int e = kind_from_edges(hit_edges(w, x, y)), cx = x - w->x - 1, cy = y - w->y - TITLE_H;
    if (e != CUR_ARROW || cy < 0) return e;
    if (w->kind == K_PAINT && draw_on_sheet(cx, cy)) return CUR_CROSS;
    if (w->kind == K_NOTES && cy > 47) return CUR_TEXT;
    if (w->kind == K_BROWSER && id == focus_id()) return browser_cursor() == 1 ? CUR_HAND : browser_cursor() == 2 ? CUR_TEXT : CUR_ARROW;
    return CUR_ARROW;
}
static int hot_at(int x, int y) {                    /* що підсвітити: кнопка заголовка (вікно * 4 + кнопка), панель завдань або -1 */
    if (menu.kind) return -1;
    if (y >= gfx_h() - TASK_H) { int t = task_at(x, y); return inside(x, y, BTN_X, gfx_h() - TASK_H, START_W, TASK_H) ? HOT_START : t >= 0 ? HOT_TASK + t : -1; }
    int id = top_at(x, y);
    if (id >= 0) for (int b = 0; b < 3; b++) if (on_btn(&wins[id], b, x, y)) return id * 4 + b;
    return -1;
}
static void damage_hot(int h) {
    if (h >= HOT_START) damage_taskbar();
    else if (h >= 0 && wins[h / 4].used && !wins[h / 4].minimized) damage(btn_x(&wins[h / 4], h % 4), wins[h / 4].y + 4, TB_W, TB_H);
}

/* ---- команди меню ---- */
static void clip_set(const char *s, int n) { int k = 0; for (; k < n && k < (int)sizeof ui_clip - 1; k++) ui_clip[k] = s[k]; ui_clip[k] = 0; }
static void menu_command(int cmd) {
    struct win *w = menu.win >= 0 && wins[menu.win].used ? &wins[menu.win] : 0;
    if (cmd >= C_OPEN && cmd <= C_LAST) { win_open(cmd - C_OPEN, 0); return; }
    if (cmd == C_REBOOT) { sys_reboot(); return; }           /* зберігає файли на диск і перезавантажує */
    if (!w) return;
    if (cmd >= C_DRAW) { draw_action(cmd - C_DRAW); return; }
    switch (cmd) {
    case C_MIN: if (w->minimized) { w->minimized = 0; raise_win(menu.win); } else w->minimized = 1; break;
    case C_MAX: w->minimized = 0; raise_win(menu.win); win_toggle_max(w); break;
    case C_CLOSE: win_close(menu.win); break;
    case C_FOPEN: files_open(w, menu.arg); break;
    case C_FDUP: files_duplicate(w, menu.arg); break;
    case C_FDEL: files_start_delete(w); break;
    case C_FCOPY: files_copy(w, menu.arg); break;
    case C_FPASTE: files_paste(w); break;
    case C_FNEW: files_start_input(w, 1); break;
    case C_DNEW: files_start_input(w, 2); break;
    case C_COPY: clip_set(w->text, w->len); w->msg[0] = 0; w->msg_err = 0; scat(w->msg, "Скопійовано"); break;
    case C_PASTE: for (const char *c = ui_clip; *c; c++) notes_key(w, (uint8_t)*c); break;
    case C_WIPE: w->len = 0; w->text[0] = 0; w->msg[0] = 0; break;
    case C_SAVE: notes_save(w); break;
    case C_CCOPY: calc_copy(); break;
    case C_CPASTE: calc_insert(); break;
    case C_CRESET: calc_input(27); break;
    default: browser_action(cmd - C_BBACK, menu_link); break;
    }
}
/* Контекстне меню: залежить від того, що під мишею */
static void context_menu(int x, int y) {
    int id = -1, title = 0;
    if (y >= gfx_h() - TASK_H) { if ((id = task_at(x, y)) < 0) return; title = 1; }
    else if ((id = top_at(x, y)) >= 0) { raise_win(id); title = y < wins[id].y + TITLE_H; }
    menu_begin(M_CTX, id, 0);
    if (id < 0) {
        static const uint8_t order[] = { K_BROWSER, K_FILES, K_NOTES, K_CALC, K_PAINT, K_TERM };
        for (int i = 0; i < 6; i++) menu_add(kind_name(order[i]), C_OPEN + order[i], order[i], 0);
        menu_add(0, 0, -1, 0);
        menu_add("Вигляд: шрифт, шпалери, екран", C_OPEN + K_LOOK, K_LOOK, 0); menu_add(kind_name(K_CLOCK), C_OPEN + K_CLOCK, K_CLOCK, 0); menu_add(kind_name(K_ABOUT), C_OPEN + K_ABOUT, K_ABOUT, 0);
        menu_place(x, y);
        return;
    }
    struct win *w = &wins[id]; int cx = x - w->x - 1, cy = y - w->y - TITLE_H, more = 1;
    if (title) more = 0;
    else switch (w->kind) {
    case K_FILES: {
        int k = cy >= LIST_Y ? (cy - LIST_Y) / ROW + w->scroll : -1, prot = vfs_ro(w->path); struct fitem f;
        if (k >= 0 && files_at(w, k, &f)) {
            w->sel = menu.arg = k;
            menu_add("Відкрити", C_FOPEN, f.vol ? IC_DRIVE : f.dir ? IC_FOLDER : is_picture(f.name) ? IC_PAINT : IC_NOTES, f.odd);
            menu_add("Копіювати", C_FCOPY, -1, f.odd); menu_add("Створити копію", C_FDUP, -1, prot || f.dir || f.odd || job.state == 1); menu_add("Видалити", C_FDEL, -1, prot || f.ro);
            menu_add(0, 0, -1, 0);
        } else w->sel = -1;
        menu_add("Вставити", C_FPASTE, -1, prot || !fclip[0] || job.state == 1); menu_add("Новий файл", C_FNEW, IC_FILE, prot); menu_add("Нова папка", C_DNEW, IC_FOLDER, prot);
        break;
    }
    case K_NOTES: menu_add("Зберегти", C_SAVE, -1, 0); menu_add("Копіювати все", C_COPY, -1, !w->len); menu_add("Вставити", C_PASTE, -1, !ui_clip[0]); menu_add("Очистити", C_WIPE, -1, !w->len); break;
    case K_CALC: menu_add("Копіювати результат", C_CCOPY, -1, 0); menu_add("Вставити число", C_CPASTE, -1, !ui_clip[0]); menu_add("Скинути", C_CRESET, -1, 0); break;
    case K_PAINT: menu_add("Скасувати", C_DRAW + DM_UNDO, -1, 0); menu_add("Очистити аркуш", C_DRAW + DM_CLEAR, -1, 0); menu_add("Новий малюнок", C_DRAW + DM_NEW, IC_IMAGE, 0); menu_add("Зберегти", C_DRAW + DM_SAVE, -1, 0); break;
    case K_BROWSER:
        if (browser_link_at(cx, cy, menu_link, sizeof menu_link)) { menu_add("Відкрити посилання", C_BLINK, -1, 0); menu_add("Копіювати посилання", C_BLINKCOPY, -1, 0); menu_add(0, 0, -1, 0); }
        menu_add("Назад", C_BBACK, -1, 0); menu_add("Оновити", C_BRELOAD, -1, 0); menu_add("Додому", C_BHOME, -1, 0); menu_add(0, 0, -1, 0);
        menu_add("Копіювати адресу", C_BURL, -1, 0); menu_add("Вставити й перейти", C_BPASTE, -1, !ui_clip[0]);
        break;
    default: more = 0; break;
    }
    if (more) menu_add(0, 0, -1, 0);
    else { menu_add(w->minimized ? "Показати" : "Згорнути", C_MIN, -1, 0); menu_add(w->maximized ? "Відновити розмір" : "Розгорнути", C_MAX, -1, 0); }
    menu_add("Закрити", C_CLOSE, -1, 0);
    menu_place(x, y);
}

static void mouse_down(int x, int y) {
    int W = gfx_w(), H = gfx_h();
    if (menu.kind) {
        int start = menu.kind == M_START, k = menu_item_at(x, y);
        if (inside(x, y, menu.x, menu.y, menu.w, menu.h)) {      /* повз пункт - меню лишається */
            if (k >= 0) { menu.kind = M_NONE; menu_command(menu.it[k].cmd); }
            return;
        }
        menu.kind = M_NONE;
        if (!start || inside(x, y, BTN_X, H - TASK_H, START_W, TASK_H)) return;      /* клік поза меню лише закриває його */
    }
    if (y >= H - TASK_H) {
        if (x >= BTN_X && x < BTN_X + START_W) { start_menu(); return; }
        if (x >= W - NET_X - 8 && x < W - 166) { win_open(K_NET, 0); return; }
        if (x >= W - 100) { win_open(K_CLOCK, 0); return; }          /* клік по годиннику */
        int i = task_at(x, y);
        if (i < 0) return;
        if (wins[i].minimized) { wins[i].minimized = 0; raise_win(i); }
        else if (focus_id() == i) wins[i].minimized = 1;              /* клік по активному - згорнути */
        else raise_win(i);
        return;
    }
    for (int k = nz - 1; k >= 0; k--) {
        int id = zo[k];
        struct win *w = &wins[id];
        if (w->minimized || !inside(x, y, w->x, w->y, w->w, w->h)) continue;
        raise_win(id);
        if (on_btn(w, 0, x, y)) { win_close(id); return; }
        if (on_btn(w, 1, x, y)) { win_toggle_max(w); return; }
        if (on_btn(w, 2, x, y)) { w->minimized = 1; return; }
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

static void gui_task(void *arg) {
    (void)arg;
    int pmx = -1, pmy = -1, pb = 0, last_ua = -1;
    uint32_t last_time = 0, last_clock = clock_generation(), last_sec = 0xFFFFFFFFu, last_blink = 0xFFFFFFFFu, last_fs = files_gen(), last_pct = 0;
    gui_tid = task_current();
    ui_init();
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
            if (cap >= 0 && wins[cap].kind == K_PAINT) {     /* малюємо: перемалювати лише зачеплене */
                int r[4], ox = wins[cap].x + 1, oy = wins[cap].y + TITLE_H;
                if (draw_move(x - ox, y - oy, b & 1, r)) damage(ox + r[0], oy + r[1], r[2], r[3]);
            }
            int fw = focus_id();
            if (fw >= 0 && wins[fw].kind == K_CALC && calc_move(x - wins[fw].x - 1, y - wins[fw].y - TITLE_H)) damage_win(fw);
            if (drag < 0 && rs_win < 0 && !menu.kind) browser_mouse(x, y, b & 1);
            pmx = x; pmy = y;
        }
        if (mwheel) {
            uint32_t f = irq_save();
            int dz = mwheel; mwheel = 0;
            irq_restore(f);
            int bw = focus_id();
            if (bw >= 0 && wins[bw].kind == K_BROWSER) { browser_wheel(dz); damage_win(bw); }
            if (bw >= 0 && wins[bw].kind == K_FILES) { wins[bw].scroll += dz * 2; damage_win(bw); }
            if (bw >= 0 && wins[bw].kind == K_DISKS) { diskui_wheel(dz); damage_win(bw); }
        }
        int pressed = press;
        if (pressed) { press = 0; mouse_down(press_x, press_y); damage_all(); }    /* клік міг змінити що завгодно */
        if (res_want >= 0) { apply_resolution(res_want); res_want = -1; x = mx; y = my; }
        if (!(b & 1) && ((pb & 1) || pressed)) { drag = -1; rs_win = -1; if (cap >= 0) draw_release(); cap = -1; browser_mouse(x, y, 0); }
        if (rpress) { rpress = 0; damage_menu(); if (drag < 0 && rs_win < 0 && cap < 0) { menu.kind = M_NONE; context_menu(rpress_x, rpress_y); } damage_all(); }
        pb = b;
        int k;
        while ((k = gk_pop()) >= 0) {
            int fid = focus_id();
            if (menu.kind && k == 27) { damage_all(); menu.kind = M_NONE; continue; }
            if (fid < 0) continue;
            if (wins[fid].kind == K_NOTES) notes_key(&wins[fid], (uint8_t)k);
            else if (wins[fid].kind == K_FILES) files_key(&wins[fid], (uint8_t)k);
            else if (wins[fid].kind == K_BROWSER) browser_key((uint8_t)k);
            else if (wins[fid].kind == K_NET) netui_key((uint8_t)k);
            else if (wins[fid].kind == K_DISKS) diskui_key((uint8_t)k);
            else if (wins[fid].kind == K_CALC) calc_input((uint8_t)k);
            else if (wins[fid].kind == K_PAINT) draw_input((uint8_t)k);
            damage_win(fid);
        }
        int mh = menu_item_at(x, y), nh_ = hot_at(x, y);
        if (menu.kind && mh != menu.hover) { menu.hover = mh; damage_menu(); }
        if (nh_ != hot) { damage_hot(hot); hot = nh_; damage_hot(hot); }
        uint32_t rows = con_take_dirty();
        if (job.state == 2) {                            /* копіювання скінчилось: повідомити у вікні призначення */
            job.state = 0;
            for (int i = 0; i < MAXW; i++) if (wins[i].used && wins[i].kind == K_FILES) fmsg(&wins[i], job.result < 0 ? err_uk(job.result) : "Скопійовано", job.result < 0);
            damage_kind(K_FILES);
            sys_autosync();
        }
        uint32_t fsg = files_gen(), pct = job.state == 1 ? 1000u + (uint32_t)job.pct : 0;
        if (pct != last_pct) { last_pct = pct; damage_kind(K_FILES); }
        if (fsg != last_fs) {                            /* файли міг змінити й термінал */
            last_fs = fsg;
            for (int i = 0; i < MAXW; i++) if (wins[i].used && wins[i].kind == K_FILES && wins[i].lgen != fsg) files_read(&wins[i]);
            damage_kind(K_FILES); damage_kind(K_DISKS);
        }
        if (browser_tick()) damage_kind(K_BROWSER);
        if (netui_tick()) { damage_kind(K_NET); damage_taskbar(); }
        if (kb_is_ua() != last_ua) { last_ua = kb_is_ua(); damage_taskbar(); }
        uint32_t sec = sched_now() / 100, blink = sched_now() / 50;
        if (sec != last_sec) {
            last_sec = sec;
            sys_autosync();                              /* раз на секунду: зміни від програм і термінала теж на диск */
            damage_taskbar(); damage_kind(K_ABOUT);
        }
        uint32_t cs = clock_now_unix();              /* секунди годинника не збігаються з секундами таймера */
        if (clock_generation() != last_clock || cs != last_time) { last_clock = clock_generation(); last_time = cs; damage_taskbar(); damage_kind(K_CLOCK); }
        if (blink != last_blink) {                       /* блимають текстові курсори; "Мережа" заодно оновлює адреси */
            int px, py;
            last_blink = blink;
            con_cursor(&px, &py);
            rows |= 1u << py;
            damage_kind(K_NOTES); damage_kind(K_NET);
            if (diskui_typing()) damage_kind(K_DISKS);
            damage_strip(K_FILES, 44, LIST_Y - 48); damage_strip(K_BROWSER, 0, BROWSER_BAR_H);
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
    nz = 0; menu.kind = M_NONE; drag = cap = hot = -1; gui_quit = 0; gk_h = gk_t = 0;
    res_want = -1; res_err = 0;
    look_load();
    if (res_pref >= 0) gfx_set_mode(gfx_modes[res_pref].w, gfx_modes[res_pref].h);      /* не вийшло - лишається типовий */
    kfree(wall_px); wall_px = 0; wall_done = -1;
    mx = gfx_w() / 2; my = gfx_h() / 2; mbtn = 0; mwheel = 0; press = rpress = 0; mouse_cycle = 0;
    mouse_init();
    rs_win = -1; gui_tid = -1;
    gui_active = 1;
    win_open(K_TERM, 0);
    ndmg = 0; cur_box.w = 0; damage_all();
    if (task_create_big("gui", gui_task, 0, GUI_STACK) < 0) {
        gui_active = 0;
        gfx_exit();
        return GUI_ETASK;
    }
    return GUI_OK;
}
