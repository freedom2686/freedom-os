/* Тест стільниці: часткове перемальовування має давати той самий екран, що й повне.
 * gui.c включено цілком, щоб бачити його внутрішній стан; ядро, мережа і браузер замінені заглушками.
 * gui_task крутиться сама, а task_sleep() наприкінці кожного її кроку перевіряє екран і подає наступні події. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../gui.c"
#include "../layout.h"
#include "../svg.h"

#define SW gfx_w()                                     /* режим може змінюватись під час тесту */
#define SH gfx_h()
#define SPIX (SW * SH)
#define STEPS 6000
static uint32_t screen[GFX_MAX_W * GFX_MAX_H], copy[GFX_MAX_W * GFX_MAX_H];
static int switches;
static uint8_t heap_mem[32 << 20];

/* ---- заглушки ядра ---- */
int gui_active = 0;
uint32_t sys_ram_kb = 65536;
static struct cell cells[CON_H][CON_W];
static uint32_t rows_dirty, now_ticks;
static int con_x, con_y = 1, ua, net_on, net_dirty, br_state, br_dirty;
static struct netif *lan = (struct netif *)&lan;       /* лише як ознака "мережа є" */

void sys_reboot(void) { }
const char *sys_shell_cwd(void) { return "/"; }
void sys_autosync(void) { }
void sys_mouse_enable(void) { }
const struct cell *con_cell(int x, int y) { return &cells[y][x]; }
void con_cursor(int *x, int *y) { *x = con_x; *y = con_y; }
uint32_t con_take_dirty(void) { uint32_t r = rows_dirty; rows_dirty = 0; return r; }
int  kb_is_ua(void) { return ua; }
uint32_t sched_now(void) { return now_ticks; }
void sched_wake(int id, int urgent) { (void)id; (void)urgent; }
int  task_current(void) { return 1; }
static void (*copying)(void *);                        /* копіювання файлів: "фонова" задача виконається за кілька кроків */
int  task_create_big(const char *n, void (*fn)(void *), void *arg, uint32_t size) { (void)arg; (void)size; if (!strcmp(n, "copy")) copying = fn; return 1; }
struct bitmap *anim_at(const struct anim *a, uint32_t t) { (void)a; (void)t; return 0; }      /* сторінок тут немає */
struct bitmap *svg_draw(const uint8_t *d, uint32_t n, int w, int h) {       /* замість значків - напівпрозорий візерунок */
    struct bitmap *b = bm_new(w, h);
    for (int i = 0; b && i < w * h; i++) b->px[i] = (uint32_t)((i * 7 + (int)n) % 256) << 24 | (d[5] * 0x30507u ^ (uint32_t)i * 0x111);
    return b;
}
const struct task *task_get(int id) { (void)id; return 0; }
int  persist_ready(void) { return 0; }

/* ---- диск у пам'яті: справжні disk.c, vfs.c і fat.c працюють із ним ---- */
#define HD (40u * 2048)
static uint8_t hd[HD * 512];
int  ata_init(void) { return 1; }
uint64_t ata_sectors(int d) { return d ? 0 : HD; }
const char *ata_model(int d) { (void)d; return "Test disk"; }
int  ata_dma(int d) { (void)d; return 1; }
int  ata_read(int d, uint64_t lba, uint32_t n, void *b) { if (d || lba + n > HD) return -1; memcpy(b, hd + lba * 512, n * 512u); return 0; }
int  ata_write(int d, uint64_t lba, uint32_t n, const void *b) { if (d || lba + n > HD) return -1; memcpy(hd + lba * 512, b, n * 512u); return 0; }
int  ata_flush(int d) { (void)d; return 0; }
int  storage_use(const struct blk *b) { (void)b; return 0; }
void storage_release(void) { }
int  storage_where(struct blk *b) { (void)b; return 0; }
int  storage_magic(const struct blk *b) { (void)b; return 0; }
static uint32_t rtc_value = 1798588800;                     /* 2026-12-30 */
uint32_t rtc_now_unix(void) { return rtc_value; }
void rtc_set_unix(uint32_t t) { rtc_value = t; }
int  net_resolve(const char *h, uint32_t *ip, volatile int *a) { (void)h; (void)a; *ip = 1; return 0; }
int  net_udp_query(uint32_t ip, uint16_t port, const void *q, uint32_t n, void *r, uint32_t max, uint32_t t) { (void)ip; (void)port; (void)q; (void)n; (void)r; (void)max; (void)t; return NET_ETIMEOUT; }
uintptr_t paging_cr3(void) { return 1; }
int  paging_map(uintptr_t v, uintptr_t p, uint32_t f) { (void)v; (void)p; (void)f; return 0; }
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
int  browser_cursor(void) { return br_state % 3; }
int  browser_link_at(int x, int y, char *o, uint32_t max) { (void)y; (void)max; strcpy(o, "http://a/"); return x & 1; }
void browser_action(int a, const char *link) { (void)link; br_state += a; }
const char *browser_title(void) { return br_state & 4 ? "Сторінка" : 0; }
void netui_open(void) { }
void netui_draw(int x, int y, int w, int h) { gfx_rect(x, y, w, h, net_on ? 0xF4F4F4 : 0xE0E0E0); }
void netui_press(int x, int y) { (void)x; (void)y; }
void netui_key(uint8_t b) { (void)b; }
int  netui_tick(void) { int d = net_dirty; net_dirty = 0; return d; }

/* ---- імітація відеокарти QEMU: PCI 1234:1111 і регістри Bochs VBE ---- */
static uint32_t pci_addr;
static uint16_t vbe_idx, vbe[16] = { 0xB0C5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 256 };      /* 256 * 64 КБ = 16 МБ */
void outl(uint16_t p, uint32_t v) { if (p == 0xCF8) pci_addr = v; }
uint32_t inl(uint16_t p) {
    (void)p;
    if (((pci_addr >> 11) & 31) != 2 || ((pci_addr >> 8) & 7)) return 0xFFFFFFFFu;
    return (pci_addr & 0xFC) == 0 ? 0x11111234u : (pci_addr & 0xFC) == 0x10 ? (uint32_t)(uintptr_t)screen : 0;
}
void outw(uint16_t p, uint16_t v) { if (p == 0x1CE) vbe_idx = v; else if (vbe_idx && vbe_idx < 10) vbe[vbe_idx] = v; }
uint16_t inw(uint16_t p) { (void)p; return vbe[vbe_idx & 15]; }

/* ---- перевірки ---- */
static int step, fails, copies;
static void fail(const char *what) {
    printf("FAIL: step %d: %s\n", step, what);
    if (++fails > 5) exit(1);
}

static void check_full(void) {                          /* екран має збігатися з намальованим з нуля */
    memcpy(copy, screen, (size_t)SPIX * 4);
    damage_all();
    repaint(cur_px, cur_py, cur_kind);
    for (int i = 0; i < SPIX; i++)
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
    switch (rnd(14)) {
    case 0: case 1: case 2: mouse(rnd(81) - 40, rnd(81) - 40, btn); break;
    case 3: mouse(rnd(SW) - mx, rnd(SH) - my, btn); break;                       /* далекий стрибок, зокрема за край */
    case 4: btn ^= 1; mouse(0, 0, btn); break;
    case 5:                                                                       /* прицільно: меню, кнопки, краї вікон */
        if (rnd(3) == 0) mouse(20 - mx, SH - 10 - my, btn);
        else if (menu.kind) { mouse(menu.x + 30 - mx, menu.y + 10 + rnd(menu.n * 30) - my, btn); if (menu.hover >= 0 && menu.it[menu.hover].cmd == C_REBOOT) return; }
        else if (nz) {
            const struct win *w = &wins[zo[rnd(nz)]];
            int px[] = { btn_x(w, rnd(3)) + 8, w->x + 1, w->x + w->w - 2, w->x + 60 }, i = rnd(4);
            mouse(px[i] - mx, (i == 0 || i == 3 ? w->y + 10 : w->y + w->h - 2) - my, btn);
        }
        btn ^= rnd(3) ? 1 : 2; mouse(0, 0, btn);
        break;
    case 12: case 13:                                                             /* намалювати щось у малювальнику, понатискати калькулятор */
        for (int i = 0; i < nz; i++) if (wins[zo[i]].kind == K_PAINT || wins[zo[i]].kind == K_CALC || wins[zo[i]].kind == K_LOOK || wins[zo[i]].kind == K_CLOCK || wins[zo[i]].kind == K_DISKS || wins[zo[i]].kind == K_FILES) {
            const struct win *w = &wins[zo[i]];
            mouse(w->x + rnd(w->w) - mx, w->y + 40 + rnd(rnd(2) ? 90 : w->h - 40) - my, 0); mouse(0, 0, 1); if (rnd(2)) return;
            for (int k = rnd(4); k; k--) mouse(rnd(301) - 150, rnd(201) - 100, 1);
            btn = 1;
            break;
        }
        break;
    case 6: gui_key_push((uint8_t)(rnd(4) ? 'a' + rnd(26) : "\n\b\x13\x1b\x0e\x16\x1a+7*="[rnd(11)])); break;
    case 7: {                                                                     /* вивід у консоль */
        int x = rnd(CON_W), y = rnd(CON_H);
        cells[y][x].cp = (uint16_t)('A' + rnd(26)); cells[y][x].attr = (uint8_t)rnd(256);
        rows_dirty |= 1u << y | 1u << con_y;
        con_x = rnd(CON_W); con_y = 1 + rnd(CON_H - 1);
        rows_dirty |= 1u << con_y;
        break;
    }
    case 8: now_ticks += (uint32_t)rnd(120); if (!rnd(4)) clock_poll(); if (!rnd(40)) { win_open(K_CLOCK, 0); damage_all(); } break;
    case 9: {
        static const char *const p[] = { "/a.txt", "/home/b.txt", "/mnt/hda1/c.txt", "/mnt/hda1/тека/d.txt" };
        vfs_save(p[rnd(4)], "text", (uint32_t)rnd(4), rnd(2));
        if (!rnd(8)) win_open(K_FILES, rnd(2) ? "/mnt/hda1" : "/"), damage_all();
        if (!rnd(20)) win_open(K_DISKS, 0), damage_all();
        for (int i = 0; i < nz; i++) if (wins[zo[i]].kind == K_FILES && !rnd(3)) { files_copy(&wins[zo[i]], rnd(8)); if (rnd(2)) files_paste(&wins[zo[i]]); damage_all(); }
        break;
    }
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
        for (int i = 0; i < SPIX; i++) { if (screen[i] != POISON) n++; else screen[i] = copy[i]; }
        if (n == 0 || n > 2 * CUR_MAX * CUR_MAX) { printf("  %d pixels\n", n); fail("mouse move must redraw only the cursor"); }
        check_full();
    }
    memcpy(copy, screen, (size_t)SPIX * 4);
    for (int i = 0; i < SPIX; i++) screen[i] = POISON;
    mouse(-3, 5, 0);
}

/* Кожен режим по черзі: клік по кнопці у "Вигляді", далі перевірка розмірів і вікон */
static void check_modes(void) {
    static int i = 0, id;
    if (i == 0) { win_open(K_PAINT, 0); win_open(K_BROWSER, 0); win_toggle_max(&wins[win_open(K_FILES, 0)]); }
    else {
        const struct gfx_mode *m = &gfx_modes[i - 1];
        if (gfx_w() != m->w || gfx_h() != m->h || vbe[1] != m->w || vbe[2] != m->h) fail("mode was not switched");
        const struct fs_node *n = fs_get(fs_resolve(0, LOOK_FILE));
        if (!n || n->size != 4 || n->data[2] != '0' + i - 1) fail("mode was not saved");
        for (int k = 0; k < MAXW; k++) {
            const struct win *w = &wins[k];
            if (w->used && (w->x < 0 || w->y < 0 || w->x + w->w > SW || w->y + w->h > SH - TASK_H)) fail("window is off screen");
        }
        check_full();
        switches++;
    }
    if (i < GFX_MODES) {
        int bx, by, bw;
        id = win_open(K_LOOK, 0);
        const struct win *w = &wins[id];
        look_res_box(i, w->w - 2, &bx, &by, &bw);
        mouse(w->x + 1 + bx + bw / 2 - mx, w->y + TITLE_H + by + 15 - my, 0);
        mouse(0, 0, 1); mouse(0, 0, 0);
    }
    i++;
}

void task_sleep(uint32_t ticks) {                       /* кінець кроку gui_task */
    (void)ticks;
    if (step < 20) check_mouse_cost();
    else if (step < 21 + GFX_MODES) {
        if (step == 20) for (int i = 0; i < SPIX; i++) if (screen[i] == POISON) screen[i] = copy[i];
        check_modes();
    } else {
        check_full();
        if (copying && !rnd(6)) { void (*f)(void *) = copying; copying = 0; f(0); copies++; }
        for (int n = 1 + rnd(3); n; n--) random_event();
    }
    if (++step == STEPS) gui_quit = 1;
}

int main(void) {
    struct fbinfo fb = { (uintptr_t)screen, 1024 * 4, 1024, 768, 32, 1 };        /* як від GRUB */
    vbe[1] = 1024; vbe[2] = 768;
    srand(1);
    heap_init(heap_mem, sizeof heap_mem);
    fs_init();
    fs_create(0, "/home", FS_DIR); fs_create(0, "/home/user", FS_DIR); fs_create(0, "/bin", FS_DIR); clock_init();
    disk_init();
    if (disk_table(disk_get(0), PT_GPT) || disk_add(disk_get(0), PK_FAT32, 0, 24, "Data") != 1 || disk_mkfs(disk_get(0), 1, PK_FAT32, "TEST") || vfs_create("/mnt/hda1/тека", FS_DIR)) { printf("FAIL: disk\n"); return 1; }
    if (gui_start(&fb) != GUI_OK) { printf("FAIL: gui_start\n"); return 1; }
    gui_task(0);
    if (fails) return 1;
    if (switches != GFX_MODES) { printf("FAIL: only %d modes checked\n", switches); return 1; }
    printf("test_gui: %d steps OK, %d modes, %d copies\n", step, switches, copies);
    return 0;
}
