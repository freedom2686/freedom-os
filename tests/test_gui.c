/* Тест стільниці: часткове перемальовування має давати той самий екран, що й повне.
 * gui.c включено цілком, щоб бачити його внутрішній стан; ядро, мережа і браузер замінені заглушками.
 * gui_task крутиться сама, а task_sleep() наприкінці кожного її кроку перевіряє екран і подає наступні події. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../gui.c"

#define SW 1024
#define SH 768
#define STEPS 2500
static uint32_t screen[SW * SH], copy[SW * SH];
static uint8_t heap_mem[16 << 20];

/* ---- заглушки ядра ---- */
int gui_active = 0;
uint32_t sys_ram_kb = 65536;
static struct cell cells[CON_H][CON_W];
static uint32_t rows_dirty, now_ticks;
static int con_x, con_y = 1, ua, net_on, net_dirty, br_state, br_dirty;
static struct netif *lan = (struct netif *)&lan;       /* лише як ознака "мережа є" */

void sys_reboot(void) { }
int  sys_shell_cwd(void) { return 0; }
void sys_autosync(void) { }
void sys_mouse_enable(void) { }
const struct cell *con_cell(int x, int y) { return &cells[y][x]; }
void con_cursor(int *x, int *y) { *x = con_x; *y = con_y; }
uint32_t con_take_dirty(void) { uint32_t r = rows_dirty; rows_dirty = 0; return r; }
int  kb_is_ua(void) { return ua; }
uint32_t sched_now(void) { return now_ticks; }
void sched_wake(int id, int urgent) { (void)id; (void)urgent; }
int  task_current(void) { return 1; }
int  task_create(const char *n, void (*fn)(void *), void *arg) { (void)n; (void)fn; (void)arg; return 1; }
const struct task *task_get(int id) { (void)id; return 0; }
uint32_t ata_sectors(void) { return 0; }
const char *ata_model(void) { return ""; }
int  persist_ready(void) { return 0; }
uint32_t paging_cr3(void) { return 1; }
int  paging_map(uint32_t v, uint32_t p, uint32_t f) { (void)v; (void)p; (void)f; return 0; }
struct netif *net_active(void) { return net_on ? lan : 0; }
struct netif *net_if(int i) { (void)i; return 0; }

/* ---- заглушки вікон браузера і мережі: малюють свій стан ---- */
int  browser_open(void) { return 0; }
void browser_draw(int x, int y, int w, int h) {
    gfx_rect(x, y, w, h, 0xFFFFFF);
    gfx_rect(x, y, w, BROWSER_BAR_H, (now_ticks / 50) & 1 ? 0xDDDDDD : 0xCCCCCC);      /* блимає лише панель */
    gfx_rect(x + 40, y + 60, 100, 40, 0x010203u * (uint32_t)(br_state & 63));
}
void browser_press(int x, int y) { (void)x; (void)y; br_state++; }
int  browser_move(int x, int y, int down) {
    int s = inside(x, y, 40, 60, 100, 40) + 2 * down, old = br_state;
    br_state = (br_state & ~3) | s;
    return br_state != old;
}
void browser_key(uint8_t b) { br_state += b; }
void browser_wheel(int dz) { br_state += 4 * dz; }
int  browser_tick(void) { int d = br_dirty; br_dirty = 0; return d; }
const char *browser_title(void) { return br_state & 4 ? "Сторінка" : 0; }
void netui_open(void) { }
void netui_draw(int x, int y, int w, int h) { gfx_rect(x, y, w, h, net_on ? 0xF4F4F4 : 0xE0E0E0); }
void netui_press(int x, int y) { (void)x; (void)y; }
void netui_key(uint8_t b) { (void)b; }
int  netui_tick(void) { int d = net_dirty; net_dirty = 0; return d; }

/* ---- перевірки ---- */
static int step, fails;
static void fail(const char *what) {
    printf("FAIL: step %d: %s\n", step, what);
    if (++fails > 5) exit(1);
}

static void check_full(void) {                          /* екран має збігатися з намальованим з нуля */
    memcpy(copy, screen, sizeof screen);
    damage_all();
    repaint(cur_px, cur_py, cur_kind);
    for (int i = 0; i < SW * SH; i++)
        if (copy[i] != screen[i]) {
            printf("  pixel %d,%d: %06X, expected %06X\n", i % SW, i / SW, (unsigned)copy[i], (unsigned)screen[i]);
            fail("partial repaint differs from the full one");
            return;
        }
}

static void mouse(int dx, int dy, int btn) {            /* пакет PS/2; рух до 255 за раз */
    while (1) {
        int sx = dx > 200 ? 200 : dx < -200 ? -200 : dx, sy = dy > 200 ? 200 : dy < -200 ? -200 : dy;
        mouse_byte((uint8_t)(0x08 | btn | (sx < 0 ? 0x10 : 0) | (sy > 0 ? 0x20 : 0)));
        mouse_byte((uint8_t)sx); mouse_byte((uint8_t)-sy);
        dx -= sx; dy -= sy;
        if (!dx && !dy) return;
    }
}
static int rnd(int n) { return rand() % n; }

static void random_event(void) {
    static int btn = 0;
    switch (rnd(12)) {
    case 0: case 1: case 2: mouse(rnd(81) - 40, rnd(81) - 40, btn); break;
    case 3: mouse(rnd(SW) - mx, rnd(SH) - my, btn); break;                       /* далекий стрибок, зокрема за край */
    case 4: btn ^= 1; mouse(0, 0, btn); break;
    case 5:                                                                       /* прицільно: меню, кнопки, краї вікон */
        if (rnd(3) == 0) mouse(20 - mx, SH - 10 - my, btn);
        else if (menu_open) mouse(60 - mx, SH - TASK_H - MENU_H + 10 + rnd(MENU_N - 1) * MENU_ITEM - my, btn);
        else if (nz) {
            const struct win *w = &wins[zo[rnd(nz)]];
            int px[] = { btn_x(w, rnd(3)) + 8, w->x + 1, w->x + w->w - 2, w->x + 60 }, i = rnd(4);
            mouse(px[i] - mx, (i == 0 || i == 3 ? w->y + 10 : w->y + w->h - 2) - my, btn);
        }
        btn ^= 1; mouse(0, 0, btn);
        break;
    case 6: gui_key_push((uint8_t)(rnd(10) ? 'a' + rnd(26) : "\n\b\x13\x1b"[rnd(4)])); break;
    case 7: {                                                                     /* вивід у консоль */
        int x = rnd(CON_W), y = rnd(CON_H);
        cells[y][x].cp = (uint16_t)('A' + rnd(26)); cells[y][x].attr = (uint8_t)rnd(256);
        rows_dirty |= 1u << y | 1u << con_y;
        con_x = rnd(CON_W); con_y = 1 + rnd(CON_H - 1);
        rows_dirty |= 1u << con_y;
        break;
    }
    case 8: now_ticks += (uint32_t)rnd(120); break;
    case 9: fs_write_path(0, rnd(2) ? "/a.txt" : "/home/b.txt", "text", (uint32_t)rnd(4), rnd(2)); break;
    case 10: ua ^= 1; break;
    case 11:
        if (rnd(2)) { net_on ^= 1; net_dirty = 1; } else { br_state += 4; br_dirty = 1; }
        break;
    }
}

/* Рух миші над порожнім місцем не має чіпати решту екрана */
#define POISON 0xDEADBEEFu
static void check_mouse_cost(void) {
    static int phase = 0;
    if (phase++ == 0) { mouse(SW - 40 - mx, 40 - my, 0); return; }
    if (phase > 2) {
        int n = 0;
        for (int i = 0; i < SW * SH; i++) { if (screen[i] != POISON) n++; else screen[i] = copy[i]; }
        if (n == 0 || n > 2 * 17 * 17) { printf("  %d pixels\n", n); fail("mouse move must redraw only the cursor"); }
        check_full();
    }
    memcpy(copy, screen, sizeof screen);
    for (int i = 0; i < SW * SH; i++) screen[i] = POISON;
    mouse(-3, 5, 0);
}

void task_sleep(uint32_t ticks) {                       /* кінець кроку gui_task */
    (void)ticks;
    if (step < 20) check_mouse_cost();
    else {
        if (step == 20) { for (int i = 0; i < SW * SH; i++) if (screen[i] == POISON) screen[i] = copy[i]; }
        check_full();
        for (int n = 1 + rnd(3); n; n--) random_event();
    }
    if (++step == STEPS) gui_quit = 1;
}

int main(void) {
    struct fbinfo fb = { (uint32_t)(uintptr_t)screen, SW * 4, SW, SH, 32, 1 };
    if ((uintptr_t)screen >> 32) { printf("test_gui: build with -no-pie (gfx.c keeps 32-bit addresses)\n"); return 1; }
    srand(1);
    heap_init(heap_mem, sizeof heap_mem);
    fs_init();
    fs_create(0, "/home", FS_DIR); fs_create(0, "/home/user", FS_DIR); fs_create(0, "/bin", FS_DIR);
    if (gui_start(&fb) != GUI_OK) { printf("FAIL: gui_start\n"); return 1; }
    gui_task(0);
    if (fails) return 1;
    printf("test_gui: %d steps OK\n", step);
    return 0;
}
