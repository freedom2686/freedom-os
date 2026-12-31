/* Freedom OS 1.8: розділи MBR і GPT, FAT32, NTFS; 1.7: нова стільниця, калькулятор, Freedom Draw; 1.6: згладжені шрифти, SVG, WebP, cookies; 1.5: CSS, картинки і JavaScript у браузері; 1.4: HTTPS (TLS 1.2, X.509); 1.3: мережа (Ethernet, TCP/IP, прототип Wi-Fi) і браузер; 1.2: файли в GUI, захист /bin; 1.1: зміна розміру вікон; 1.0: стільниця (вікна, миша), кирилиця (UTF-8) і українська розкладка.
 * Увага: текстовий режим VGA знає лише CP437, тому весь вивід англійською. */
#include <stdint.h>
#include <stddef.h>
#include "clock.h"
#include "disk.h"
#include "mem.h"
#include "sched.h"
#include "fs.h"
#include "ata.h"
#include "persist.h"
#include "console.h"
#include "gfx.h"
#include "gui.h"
#include "pci.h"
#include "net.h"
#include "wifi.h"
#include "http.h"
#include "html.h"
#include "browser.h"
#include "klib.h"

#define VGA_W 80
#define VGA_H 25
#define TIMER_HZ 100

static volatile uint16_t *const VGA = (volatile uint16_t *)0xB8000;
static size_t row = 1, col = 0;   /* рядок 0 - статус-бар */
static uint8_t color = 0x0F;

/* ---------- порти ---------- */
static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}
static inline uint8_t inb(uint16_t port) {
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

/* ---------- рядки ---------- */
static size_t kstrlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static int kstrcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static int kstartswith(const char *s, const char *p) {
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}

/* ---------- екран: тіньовий буфер консолі 80x25 ----------
 * Усе, що друкує ядро, потрапляє в shadow[][]. У текстовому режимі воно дзеркалиться у VGA-пам'ять
 * (де є лише латиниця), у графічному - малюється вікном "Термінал" (там працює й кирилиця).
 * Вхідні байти розбираються як UTF-8. */
static struct cell shadow[VGA_H][VGA_W];
static uint32_t con_dirty = (1u << VGA_H) - 1;  /* біт на рядок; пишуть і задачі, і переривання, тому лише атомарно */
int gui_active = 0;                             /* 1 - увімкнено графічну стільницю */
static uint32_t u8cp = 0;
static int u8need = 0;

static void con_mark(uint32_t rows) { __atomic_fetch_or(&con_dirty, rows, __ATOMIC_RELAXED); }

static void update_cursor(void) {
    if (gui_active) return;
    uint16_t pos = (uint16_t)(row * VGA_W + col);
    outb(0x3D4, 14); outb(0x3D5, (uint8_t)(pos >> 8));
    outb(0x3D4, 15); outb(0x3D5, (uint8_t)(pos & 0xFF));
}
static void vga_put(int x, int y, uint32_t cp, uint8_t attr) {
    VGA[y * VGA_W + x] = ((uint16_t)attr << 8) | (uint8_t)(cp < 0x80 ? cp : cp == 0x2022 ? 7 : cp == 0x2014 ? '-' : '?');   /* 7 - крапка списку в CP437 */
}
void con_set(int x, int y, uint32_t cp, uint8_t attr) {
    if (x < 0 || x >= VGA_W || y < 0 || y >= VGA_H) return;
    shadow[y][x].cp = (uint16_t)cp; shadow[y][x].attr = attr;
    con_mark(1u << y);
    if (!gui_active) vga_put(x, y, cp, attr);
}
const struct cell *con_cell(int x, int y) { return &shadow[y][x]; }
void con_cursor(int *x, int *y) { *x = (int)col; *y = (int)row; }
uint32_t con_take_dirty(void) { return __atomic_exchange_n(&con_dirty, 0, __ATOMIC_RELAXED); }
void con_repaint_text(void) {
    for (int y = 0; y < VGA_H; y++)
        for (int x = 0; x < VGA_W; x++) vga_put(x, y, shadow[y][x].cp ? shadow[y][x].cp : ' ', shadow[y][x].attr);
    update_cursor();
}
static void scroll(void) {
    for (size_t y = 2; y < VGA_H; y++)
        for (size_t x = 0; x < VGA_W; x++) {
            shadow[y - 1][x].cp = shadow[y][x].cp;
            shadow[y - 1][x].attr = shadow[y][x].attr;
        }
    for (size_t x = 0; x < VGA_W; x++) { shadow[VGA_H - 1][x].cp = ' '; shadow[VGA_H - 1][x].attr = color; }
    row = VGA_H - 1;
    con_mark((1u << VGA_H) - 1);
    if (!gui_active)
        for (int y = 1; y < VGA_H; y++)
            for (int x = 0; x < VGA_W; x++) vga_put(x, y, shadow[y][x].cp, shadow[y][x].attr);
}
static void putc_unlocked(char ch) {
    uint8_t b = (uint8_t)ch;
    uint32_t cp;
    if (u8need > 0) {                            /* продовження багатобайтового символу */
        if ((b & 0xC0) == 0x80) {
            u8cp = (u8cp << 6) | (b & 0x3F);
            if (--u8need > 0) return;
            cp = u8cp;
        } else { u8need = 0; cp = b < 0x80 ? b : '?'; }
    } else if (b < 0x80) cp = b;
    else if ((b & 0xE0) == 0xC0) { u8cp = b & 0x1F; u8need = 1; return; }
    else if ((b & 0xF0) == 0xE0) { u8cp = b & 0x0F; u8need = 2; return; }
    else if ((b & 0xF8) == 0xF0) { u8cp = b & 0x07; u8need = 3; return; }
    else cp = '?';
    con_mark(1u << row);                         /* рядок, з якого йде курсор */
    if (cp == '\n') { col = 0; row++; }
    else if (cp == '\b') {
        if (col > 0) { col--; con_set((int)col, (int)row, ' ', color); }
    } else {
        con_set((int)col, (int)row, cp > 0xFFFF ? '?' : cp, color);
        if (++col >= VGA_W) { col = 0; row++; }
    }
    if (row >= VGA_H) scroll();
    update_cursor();
    con_mark(1u << row);
}
static void putc(char c) { uint32_t f = irq_save(); putc_unlocked(c); irq_restore(f); }
static void puts(const char *s) {            /* рядок виводиться атомарно */
    uint32_t f = irq_save();
    while (*s) putc_unlocked(*s++);
    irq_restore(f);
}
static void put_dec(uint32_t v) {
    char b[11]; int i = 10; b[i] = 0;
    if (!v) { putc('0'); return; }
    while (v) { b[--i] = '0' + v % 10; v /= 10; }
    puts(b + i);
}
static void put_hex(uint64_t v) {            /* 8 цифр, а якщо число не вміщається - 16 */
    char b[19] = "0x";
    int n = v >> 32 ? 16 : 8;
    for (int i = 0; i < n; i++) b[2 + i] = "0123456789ABCDEF"[(v >> (4 * (n - 1 - i))) & 0xF];
    b[2 + n] = 0;
    puts(b);
}
static void clear(void) {
    for (int y = 1; y < VGA_H; y++)
        for (int x = 0; x < VGA_W; x++) con_set(x, y, ' ', color);
    row = 1; col = 0;
    update_cursor();
}

/* ---------- GDT: плоска модель пам'яті ---------- */
struct gdt_entry {
    uint16_t limit_low, base_low;
    uint8_t base_mid, access, gran, base_high;
} __attribute__((packed));
struct dt_ptr { uint16_t limit; uint64_t base; } __attribute__((packed));

struct tss_entry {                          /* TSS: rsp0 (стек ядра для ring 3) та ist1 (окремий стек подвійної помилки) */
    uint32_t reserved0;
    uint64_t rsp0, rsp1, rsp2, reserved1;
    uint64_t ist1, ist[6], reserved2;
    uint16_t reserved3, iomap;
} __attribute__((packed));
static struct tss_entry tss;
void tss_set_rsp0(uintptr_t rsp0) { tss.rsp0 = rsp0; }

static struct gdt_entry gdt[7];                /* дескриптор TSS у long mode займає два записи */
static uint8_t df_stack[8192] __attribute__((aligned(16)));

static void gdt_set(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
    gdt[i].base_low = base & 0xFFFF;
    gdt[i].base_mid = (base >> 16) & 0xFF;
    gdt[i].base_high = (base >> 24) & 0xFF;
    gdt[i].limit_low = limit & 0xFFFF;
    gdt[i].gran = ((limit >> 16) & 0x0F) | (gran & 0xF0);
    gdt[i].access = access;
}
static void gdt_init(void) {
    uint64_t t = (uintptr_t)&tss;
    gdt_set(0, 0, 0, 0, 0);
    gdt_set(1, 0, 0xFFFFFFFF, 0x9A, 0xAF);   /* код, ring 0 (0xA0: 64-бітний сегмент) */
    gdt_set(2, 0, 0xFFFFFFFF, 0x92, 0xCF);   /* дані, ring 0 */
    gdt_set(3, 0, 0xFFFFFFFF, 0xFA, 0xAF);   /* код, ring 3 (селектор 0x1B) */
    gdt_set(4, 0, 0xFFFFFFFF, 0xF2, 0xCF);   /* дані, ring 3 (селектор 0x23) */
    tss.ist1 = (uintptr_t)(df_stack + sizeof(df_stack));
    tss.iomap = sizeof(tss);                 /* без I/O-бітмапа: порти для ring 3 закриті */
    gdt_set(5, (uint32_t)t, sizeof(tss) - 1, 0x89, 0x00);   /* TSS */
    gdt[6].limit_low = (uint16_t)(t >> 32);                 /* друга половина: біти 32..63 адреси */
    gdt[6].base_low = (uint16_t)(t >> 48);
    struct dt_ptr p = { sizeof(gdt) - 1, (uintptr_t)gdt };
    __asm__ volatile(
        "lgdt %0\n"
        "pushq $0x08\n"                      /* CS у long mode змінює лише далекий перехід */
        "lea 1f(%%rip), %%rax\n"
        "pushq %%rax\n"
        "lretq\n"
        "1:\n"
        "mov $0x10, %%eax\n"
        "mov %%eax, %%ds\n mov %%eax, %%es\n mov %%eax, %%fs\n"
        "mov %%eax, %%gs\n mov %%eax, %%ss\n" : : "m"(p) : "rax", "memory");
    __asm__ volatile("ltr %%ax" : : "a"((uint16_t)0x28));      /* завантажити TSS */
}

/* ---------- IDT + PIC ---------- */
struct idt_entry {
    uint16_t off_lo, sel;
    uint8_t ist, flags;
    uint16_t off_mid;
    uint32_t off_hi, zero;
} __attribute__((packed));

static struct idt_entry idt[256];
extern uint64_t isr_table[48];
extern void isr128(void);

static void idt_set(int i, uint64_t h, uint8_t flags, uint8_t ist) {
    idt[i].off_lo = h & 0xFFFF;
    idt[i].sel = 0x08;
    idt[i].ist = ist;
    idt[i].flags = flags;
    idt[i].off_mid = (h >> 16) & 0xFFFF;
    idt[i].off_hi = (uint32_t)(h >> 32);
    idt[i].zero = 0;
}
static void idt_init(void) {
    for (int i = 0; i < 48; i++)
        idt_set(i, isr_table[i], 0x8E, i == 8);        /* присутній, ring 0, interrupt gate; подвійна помилка - на стеку ist1 */
    idt_set(128, (uintptr_t)isr128, 0xEE, 0);          /* DPL=3: int 0x80 можна викликати з ring 3 */
    struct dt_ptr p = { sizeof(idt) - 1, (uintptr_t)idt };
    __asm__ volatile("lidt %0" : : "m"(p));
}

static void pic_init(void) {
    outb(0x20, 0x11); outb(0xA0, 0x11);    /* ініціалізація */
    outb(0x21, 0x20); outb(0xA1, 0x28);    /* IRQ -> вектори 32..47 */
    outb(0x21, 0x04); outb(0xA1, 0x02);    /* каскад */
    outb(0x21, 0x01); outb(0xA1, 0x01);    /* режим 8086 */
    outb(0x21, 0xFC);                      /* дозволено лише IRQ0 (таймер) і IRQ1 (клавіатура) */
    outb(0xA1, 0xFF);
}

/* ---------- таймер (PIT) ---------- */
static volatile uint32_t ticks = 0;

static void pit_init(void) {
    uint32_t div = 1193182 / TIMER_HZ;
    outb(0x43, 0x36);
    outb(0x40, div & 0xFF);
    outb(0x40, (div >> 8) & 0xFF);
}

/* ---------- клавіатура (IRQ1) + кільцевий буфер ---------- */
static const char map_n[58] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n', 0,
    'a','s','d','f','g','h','j','k','l',';','\'','`', 0,'\\',
    'z','x','c','v','b','n','m',',','.','/', 0,'*', 0,' '
};
static const char map_s[58] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n', 0,
    'A','S','D','F','G','H','J','K','L',':','"','~', 0,'|',
    'Z','X','C','V','B','N','M','<','>','?', 0,'*', 0,' '
};
#define KB_SZ 256
static volatile char kb_buf[KB_SZ];
static volatile uint32_t kb_head = 0, kb_tail = 0;

static volatile int fg_interrupt = 0;       /* натиснуто Ctrl+C */
static volatile int *volatile net_abort_flag = 0;   /* завантаження, яке теж треба скасувати */
static int kb_ua = 0;                       /* 1 - українська розкладка (працює у графічному режимі) */
int kb_is_ua(void) { return kb_ua; }

/* Українська розкладка (ЙЦУКЕН): кодова точка за скан-кодом клавіші в стандартній US-розкладці */
static const uint16_t ua_map[58] = {
    [0x10] = 0x439, [0x11] = 0x446, [0x12] = 0x443, [0x13] = 0x43A, [0x14] = 0x435, [0x15] = 0x43D,
    [0x16] = 0x433, [0x17] = 0x448, [0x18] = 0x449, [0x19] = 0x437, [0x1A] = 0x445, [0x1B] = 0x457,
    [0x1E] = 0x444, [0x1F] = 0x456, [0x20] = 0x432, [0x21] = 0x430, [0x22] = 0x43F, [0x23] = 0x440,
    [0x24] = 0x43E, [0x25] = 0x43B, [0x26] = 0x434, [0x27] = 0x436, [0x28] = 0x454, [0x2B] = 0x491,
    [0x2C] = 0x44F, [0x2D] = 0x447, [0x2E] = 0x441, [0x2F] = 0x43C, [0x30] = 0x438, [0x31] = 0x442,
    [0x32] = 0x44C, [0x33] = 0x431, [0x34] = 0x44E,
};
static uint32_t ua_upper(uint32_t cp) {
    if (cp >= 0x430 && cp <= 0x44F) return cp - 0x20;
    if (cp == 0x454 || cp == 0x456 || cp == 0x457) return cp - 0x50;
    if (cp == 0x491) return 0x490;
    return cp;
}

static void kb_push(char c) {
    sched_shell_idle = 0;
    if (sched_deliver_key(c)) return;      /* процес, що чекає на клавішу, отримує її першим */
    uint32_t next = (kb_head + 1) % KB_SZ;
    if (next != kb_tail) { kb_buf[kb_head] = c; kb_head = next; }
}

static void keyboard_byte(uint8_t sc) {
    static int shift = 0, ctrl = 0, alt = 0, ext = 0;
    if (sc == 0xE0) { ext = 1; return; }                    /* префікс "розширених" клавіш (стрілки тощо) */
    int e = ext; ext = 0;
    if (e && (sc & 0x7F) == 0x2A) return;                   /* несправжній Shift навколо стрілок */
    if ((e || sc == 0x3F) && !(sc & 0x80)) {
        uint8_t k = 0;
        switch (sc) {
        case 0x48: k = GK_UP; break;    case 0x50: k = GK_DOWN; break;
        case 0x49: k = GK_PGUP; break;  case 0x51: k = GK_PGDN; break;
        case 0x47: k = GK_HOME; break;  case 0x4F: k = GK_END; break;
        case 0x3F: k = GK_F5; break;
        }
        if (k) { if (gui_active && !gui_focus_terminal()) gui_key_push(k); return; }
    }
    if (sc == 0x38) { alt = 1; if (shift && gui_active) kb_ua ^= 1; return; }       /* Alt+Shift: розкладка */
    if (sc == 0xB8) { alt = 0; return; }
    if (sc == 0x2A || sc == 0x36) { shift = 1; if (alt && gui_active) kb_ua ^= 1; return; }
    if (sc == 0xAA || sc == 0xB6) { shift = 0; return; }
    if (sc == 0x1D) { ctrl = 1; return; }
    if (sc == 0x9D) { ctrl = 0; return; }
    if (sc & 0x80 || sc >= 58) return;
    char c = shift ? map_s[sc] : map_n[sc];
    if (!c) return;
    int to_gui = gui_active && !gui_focus_terminal();
    if (ctrl && to_gui) {                                   /* копіювати, вставити, скасувати, зберегти - вікнам; решта комбінацій нічого не друкує */
        char l = c | 32;
        uint8_t k = l == 'c' ? GK_COPY : l == 'v' ? GK_PASTE : l == 'z' ? GK_UNDO : l == 's' ? GK_SAVE : 0;
        if (k) gui_key_push(k);
        return;
    }
    if (ctrl && (c == 'c' || c == 'C')) { fg_interrupt = 1; if (net_abort_flag) *net_abort_flag = 1; return; }
    if (ctrl && (c == 's' || c == 'S')) return;
    uint32_t cp = (uint8_t)c;
    if (kb_ua && gui_active) {
        if (sc == 0x29) cp = shift ? '~' : '\'';
        else if (sc == 0x35) cp = shift ? ',' : '.';
        else if (ua_map[sc]) { cp = ua_map[sc]; if (shift) cp = ua_upper(cp); }
    }
    uint8_t bytes[2]; int n = 0;
    if (cp < 0x80) bytes[n++] = (uint8_t)cp;
    else { bytes[n++] = (uint8_t)(0xC0 | (cp >> 6)); bytes[n++] = (uint8_t)(0x80 | (cp & 0x3F)); }
    for (int k = 0; k < n; k++) { if (to_gui) gui_key_push(bytes[k]); else kb_push((char)bytes[k]); }
}

/* Клавіатура і миша ділять один контролер i8042 (порт 0x60). Читаємо ВСЕ, що в ньому є, і за прапором
 * AUX (біт 5 регістра стану) визначаємо, чий це байт. Інакше байт миші міг би потрапити в обробник
 * клавіатури як "скан-код" і натискання клавіші загубилось би. */
void mouse_byte(uint8_t b);                      /* gui.c */
static void i8042_service(void) {
    for (int i = 0; i < 32; i++) {
        uint8_t st = inb(0x64);
        if (!(st & 1)) break;                    /* у вихідному буфері нічого немає */
        uint8_t b = inb(0x60);
        if (st & 0x20) mouse_byte(b); else keyboard_byte(b);
    }
}

/* Увімкнення миші. ВАЖЛИВО: конфігурацію контролера задаємо явно, а не "читаємо-змінюємо-пишемо": у буфері
 * міг лежати байт клавіатури (наприклад, відпускання Enter після команди gui), і ми записали б його як
 * конфігурацію - це вимикало клавіатуру. Усе робимо з вимкненими перериваннями, чужі байти обробляємо. */
static int i8042_wait_input(void) {
    for (int i = 0; i < 200000; i++) if (!(inb(0x64) & 2)) return 0;
    return -1;
}
static int mouse_read(void) {                    /* байт відповіді миші або -1 */
    for (int i = 0; i < 200000; i++) {
        uint8_t st = inb(0x64);
        if (!(st & 1)) continue;
        uint8_t b = inb(0x60);
        if (st & 0x20) return b;
        keyboard_byte(b);
    }
    return -1;
}
static int mouse_command(uint8_t cmd) {
    if (i8042_wait_input()) return -1;
    outb(0x64, 0xD4);                            /* наступний байт - мишці */
    if (i8042_wait_input()) return -1;
    outb(0x60, cmd);
    for (int i = 0; i < 200000; i++) {
        uint8_t st = inb(0x64);
        if (!(st & 1)) continue;
        uint8_t b = inb(0x60);
        if (st & 0x20) { if (b == 0xFA) return 0; }   /* ACK від миші */
        else keyboard_byte(b);                        /* байт клавіатури: не губимо */
    }
    return -1;
}
void sys_mouse_enable(void) {
    uint32_t f = irq_save();
    for (int i = 0; i < 32 && (inb(0x64) & 1); i++) {     /* спершу обробити те, що вже лежить у буфері */
        uint8_t st = inb(0x64), b = inb(0x60);
        if (!(st & 0x20)) keyboard_byte(b);
    }
    if (!i8042_wait_input()) outb(0x64, 0xA8);            /* увімкнути порт миші */
    if (!i8042_wait_input()) outb(0x64, 0x60);            /* записати конфігурацію: 0x47 = IRQ1 + IRQ12, трансляція set 1 */
    if (!i8042_wait_input()) outb(0x60, 0x47);
    mouse_command(0xF6);                                  /* параметри за замовчуванням */
    static const uint8_t knock[] = { 0xF3, 200, 0xF3, 100, 0xF3, 80, 0xF2 };      /* IntelliMouse: ця послідовність вмикає коліщатко */
    int ok = 1;
    for (unsigned i = 0; i < sizeof knock; i++) if (mouse_command(knock[i])) ok = 0;
    mouse_set_wheel(ok && mouse_read() == 3);
    mouse_command(0xF4);                                  /* почати передачу пакетів */
    outb(0x21, (uint8_t)(inb(0x21) & ~0x04));             /* IRQ2 (каскад) і IRQ12 розмаскувати */
    outb(0xA1, (uint8_t)(inb(0xA1) & ~0x10));
    irq_restore(f);
}

static char getchar(void) {
    for (;;) {
        __asm__ volatile("cli");
        if (kb_head != kb_tail) {
            char c = kb_buf[kb_tail];
            kb_tail = (kb_tail + 1) % KB_SZ;
            sched_shell_idle = 0;
            __asm__ volatile("sti");
            return c;
        }
        sched_shell_idle = 1;              /* скине kb_push */
        __asm__ volatile("sti; hlt");      /* спимо до наступного переривання */
    }
}

/* ---------- спільний обробник переривань ---------- */
static const char *exc_names[20] = {
    "Divide by zero", "Debug", "NMI", "Breakpoint", "Overflow", "Bound range",
    "Invalid opcode", "No FPU", "Double fault", "Coprocessor overrun", "Invalid TSS",
    "Segment not present", "Stack fault", "General protection fault", "Page fault",
    "Reserved", "FPU error", "Alignment check", "Machine check", "SIMD error"
};

static int user_ok(uint64_t p, uint64_t n) {           /* ділянка цілком у вікні користувача і доступна ring 3 */
    return p >= USER_BASE && p + n <= USER_END && p + n >= p && paging_check_user(sched_cur_cr3(), p, n);
}
static int user_str(uint64_t p, char *out, int max) {  /* безпечно скопіювати рядок із пам'яті користувача */
    for (int i = 0; i < max - 1; i++) {
        if (!user_ok(p + (uint64_t)i, 1)) return -1;
        char c = *(const char *)(p + (uint64_t)i);
        out[i] = c;
        if (!c) return i;
    }
    return -1;
}
struct udirent { char name[28]; uint32_t size, type; };

/* Системні виклики (int 0x80): RAX = номер, RDI/RSI/RDX = аргументи, результат у RAX */
static uintptr_t syscall_handler(struct regs *r) {
    uintptr_t rsp = (uintptr_t)r;
    switch (r->rax) {
    case 1: {                                          /* write(buf, len) */
        uint64_t p = r->rdi, n = r->rsi;
        if (n > 256 || !user_ok(p, n)) { r->rax = (uint64_t)-1; break; }
        for (uint64_t i = 0; i < n; i++) putc_unlocked(((const char *)p)[i]);
        r->rax = n;
        break;
    }
    case 2: return sched_exit_current(rsp);            /* exit */
    case 3: r->rax = 0; return sched_sleep_current(rsp, (uint32_t)r->rdi);   /* sleep(ticks) */
    case 4: r->rax = (uint64_t)task_current(); break;  /* getpid */
    case 5: r->rax = 0; return sched_yield_rsp(rsp);   /* yield */
    case 6: r->rax = sched_now(); break;               /* ticks */
    case 7:                                            /* getc: блокуюче читання клавіші */
        if (kb_head != kb_tail) {
            r->rax = (uint8_t)kb_buf[kb_tail];
            kb_tail = (kb_tail + 1) % KB_SZ;
            break;
        }
        r->rax = 0;
        return sched_wait_key(rsp);
    case 8: {                                          /* open(path, mode) -> fd */
        char path[FS_PATH_MAX];
        struct task *t = sched_cur_task();
        int fd = -1;
        for (int i = 0; i < MAX_FDS; i++) if (t->fds[i].node < 0) { fd = i; break; }
        if (fd < 0 || r->rsi > 2 || user_str(r->rdi, path, sizeof path) < 0) { r->rax = (uint64_t)-1; break; }
        int idx = fs_resolve(t->cwd, path);
        if (r->rsi != 0 && idx == FS_ENOENT) idx = fs_create(t->cwd, path, FS_FILE);
        const struct fs_node *n = idx >= 0 ? fs_get(idx) : 0;
        if (!n || n->type != FS_FILE) { r->rax = (uint64_t)-1; break; }
        if (r->rsi != 0 && fs_is_protected(idx)) { r->rax = (uint64_t)-1; break; }   /* /bin лише для читання */
        if (r->rsi == 1) fs_write(idx, "", 0, 0);      /* режим "запис": очистити файл */
        t->fds[fd].node = idx; t->fds[fd].pos = 0; t->fds[fd].mode = (int)r->rsi;
        r->rax = (uint64_t)fd;
        break;
    }
    case 9: {                                          /* read(fd, buf, n) -> прочитано байтів */
        struct task *t = sched_cur_task();
        uint64_t fd = r->rdi, buf = r->rsi, n = r->rdx;
        if (fd >= MAX_FDS || t->fds[fd].node < 0 || t->fds[fd].mode != 0 || n > 4096 || !user_ok(buf, n)) {
            r->rax = (uint64_t)-1; break;
        }
        const struct fs_node *f = fs_get(t->fds[fd].node);
        if (!f || f->type != FS_FILE) { r->rax = (uint64_t)-1; break; }
        uint64_t left = f->size > t->fds[fd].pos ? f->size - t->fds[fd].pos : 0;
        if (n > left) n = left;
        for (uint64_t i = 0; i < n; i++) ((uint8_t *)buf)[i] = f->data[t->fds[fd].pos + i];
        t->fds[fd].pos += (uint32_t)n;
        r->rax = n;
        break;
    }
    case 10: {                                         /* fwrite(fd, buf, n): дописує у файл */
        struct task *t = sched_cur_task();
        uint64_t fd = r->rdi, buf = r->rsi, n = r->rdx;
        if (fd >= MAX_FDS || t->fds[fd].node < 0 || t->fds[fd].mode == 0 || n > 4096 || !user_ok(buf, n)) {
            r->rax = (uint64_t)-1; break;
        }
        r->rax = fs_write(t->fds[fd].node, (const void *)buf, (uint32_t)n, 1) == 0 ? n : (uint64_t)-1;
        break;
    }
    case 11: {                                         /* close(fd) */
        struct task *t = sched_cur_task();
        if (r->rdi >= MAX_FDS || t->fds[r->rdi].node < 0) { r->rax = (uint64_t)-1; break; }
        t->fds[r->rdi].node = -1;
        r->rax = 0;
        break;
    }
    case 12: {                                         /* list(path, index, struct udirent *) */
        char path[FS_PATH_MAX];
        struct task *t = sched_cur_task();
        r->rax = (uint64_t)-1;
        if (user_str(r->rdi, path, sizeof path) < 0 || !user_ok(r->rdx, sizeof(struct udirent))) break;
        int dir = fs_resolve(t->cwd, path[0] ? path : ".");
        const struct fs_node *d = dir >= 0 ? fs_get(dir) : 0;
        if (!d || d->type != FS_DIR) break;
        uint32_t k = 0;
        for (int i = 1; i < FS_MAX_NODES; i++) {
            const struct fs_node *c = fs_get(i);
            if (!c || c->parent != dir) continue;
            if (k++ == r->rsi) {
                struct udirent *o = (struct udirent *)r->rdx;
                for (int j = 0; j < 28; j++) o->name[j] = j < 27 ? c->name[j] : 0;
                o->size = c->size; o->type = c->type;
                r->rax = 0;
                break;
            }
        }
        break;
    }
    default: r->rax = (uint64_t)-1;
    }
    return rsp;
}

uintptr_t interrupt_handler(struct regs *r) {
    if (r->int_no == 128) return syscall_handler(r);
    if (r->int_no < 32 && (r->cs & 3) == 3) {          /* помилка в програмі користувача: вбиваємо лише її */
        uint64_t cr2 = 0;
        if (r->int_no == 14) __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        uint8_t old = color;
        color = 0x0C;
        puts("\n[kernel] process #"); put_dec((uint32_t)task_current());
        puts(" killed: "); puts(r->int_no < 20 ? exc_names[r->int_no] : "exception");
        if (r->int_no == 14) { puts(" at "); put_hex(cr2); }
        puts(" (rip="); put_hex(r->rip); puts(")\n");
        color = old;
        return sched_exit_current((uintptr_t)r);
    }
    if (r->int_no < 32) {
        color = 0x4F;                      /* білий на червоному */
        puts("\n*** KERNEL PANIC: ");
        puts(r->int_no < 20 ? exc_names[r->int_no] : "Unknown exception");
        puts(" ***\nint="); put_dec((uint32_t)r->int_no);
        puts(" err="); put_hex(r->err_code);
        puts(" rip="); put_hex(r->rip);
        if (r->int_no == 14) {
            uint64_t cr2;
            __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
            puts("\nFault address: "); put_hex(cr2);
            puts(r->err_code & 1 ? " (protection violation, " : " (page not present, ");
            puts(r->err_code & 2 ? "write)" : "read)");
        }
        puts("\nSystem halted.\n");
        if (gui_active) gui_panic_render();            /* без цього екран стільниці просто завмер би */
        for (;;) __asm__ volatile("cli; hlt");
    }
    uint64_t irq = r->int_no - 32;
    if (irq == 1 || irq == 12) i8042_service();
    if (irq >= 8) outb(0xA0, 0x20);        /* EOI */
    outb(0x20, 0x20);
    uintptr_t rsp = (uintptr_t)r;          /* стек, з якого продовжимо після iretq */
    if (irq == 0) { ticks++; rsp = schedule(rsp); }   /* тут відбувається перемикання задач */
    else rsp = sched_irq_exit(rsp);        /* миша чи клавіатура розбудила стільницю: не чекати тіка */
    return rsp;
}

/* ---------- пам'ять ---------- */
extern uint8_t kernel_end[];
struct mbinfo {
    uint32_t flags, mem_lower, mem_upper;
    uint32_t pad[8];                             /* поля 12..43, які нам не потрібні */
    uint32_t mmap_len, mmap_addr;                /* карта пам'яті (прапор 6) */
    uint32_t pad2[9];
    uint32_t fb_addr_lo, fb_addr_hi, fb_pitch, fb_width, fb_height;
    uint8_t fb_bpp, fb_type;
};
static struct fbinfo boot_fb;                    /* графічний режим, який встановив GRUB (ISO-збірка) */
static int boot_fb_ok = 0;
uint32_t sys_ram_kb = 0;
#define MB 0x100000u
static uintptr_t ram_top = 0;
static uintptr_t heap_size = 0;
#define HIGH_LIMIT ((uintptr_t)1 << 37)          /* 128 ГБ: далі - адреси для vmtest і простір програм користувача */
struct mmap_entry { uint32_t size; uint64_t base, len; uint32_t type; } __attribute__((packed));
static int paging_on = 0;

static uintptr_t align_up(uintptr_t v) { return (v + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1); }

static void mem_init(uint32_t magic, struct mbinfo *mbi) {
    if (magic != 0x2BADB002 || !(mbi->flags & 1)) {
        puts("WARNING: no memory info from bootloader\n");
        return;
    }
    uint32_t up = mbi->mem_upper;
    if (up > 3071 * 1024) up = 3071 * 1024;        /* ліміт 3 ГБ: вище йдуть MMIO пристроїв, а карти вміють DMA лише до 4 ГБ */
    ram_top = MB + (uintptr_t)up * 1024;
    struct { uintptr_t a, b; } high[4]; int nh = 0;            /* пам'ять вище 4 ГБ: лише для купи */
    if (mbi->flags & (1u << 6))
        for (uintptr_t p = mbi->mmap_addr, e = p + mbi->mmap_len; p + sizeof(struct mmap_entry) <= e && nh < 4;) {
            const struct mmap_entry *m = (const struct mmap_entry *)p;
            uintptr_t a = m->base, b = m->base + m->len;
            if (m->type == 1 && b > a && b > (uintptr_t)4096 * MB) {
                if (a < (uintptr_t)4096 * MB) a = (uintptr_t)4096 * MB;
                if (b > HIGH_LIMIT) b = HIGH_LIMIT;
                a = (a + 2 * MB - 1) & ~(uintptr_t)(2 * MB - 1); b &= ~(uintptr_t)(2 * MB - 1);
                if (b > a) { high[nh].a = a; high[nh++].b = b; }
            }
            p += m->size + 4;
        }
    sys_ram_kb = (uint32_t)(ram_top / 1024);
    uint32_t frames = (uint32_t)(ram_top / FRAME_SIZE);
    uint8_t *bitmap = (uint8_t *)align_up((uintptr_t)kernel_end);
    uintptr_t bm_end = align_up((uintptr_t)bitmap + (frames + 7) / 8);

    pmm_init(bitmap, frames);
    pmm_free_range(bm_end, ram_top);
    pmm_reserve_range((uintptr_t)mbi, (uintptr_t)mbi + FRAME_SIZE);

    /* Майже все - купі (браузер: картинки, дерево сторінки, JavaScript); сторінкам лишаємо восьму частину, але не менше 8 МБ */
    uintptr_t avail = pmm_free_count() * FRAME_SIZE, keep = avail / 8;
    if (keep < 8 * MB) keep = 8 * MB;
    if (keep > 64 * MB) keep = 64 * MB;
    if (keep > avail / 2) keep = avail / 2;
    heap_size = (avail - keep) & ~(FRAME_SIZE - 1);
    pmm_reserve_range(bm_end, bm_end + heap_size);
    heap_init((void *)bm_end, heap_size);
    paging_init(ram_top);
    paging_on = 1;
    for (int i = 0; i < nh; i++) {
        if (paging_map_big(high[i].a, high[i].b) || heap_add((void *)high[i].a, high[i].b - high[i].a)) continue;
        heap_size += high[i].b - high[i].a;
        sys_ram_kb += (uint32_t)((high[i].b - high[i].a) / 1024);
    }
}

static uint32_t parse_uint(const char *s) {
    uint32_t v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (uint32_t)(*s++ - '0');
    return v;
}

#define SLOTS 16
static void *slot_ptr[SLOTS];
static uint32_t slot_size[SLOTS];

static void cmd_mem(void) {
    struct heap_stats h;
    heap_get_stats(&h);
    puts("RAM top : "); put_dec(sys_ram_kb); puts(" KB\n");
    puts("Paging  : "); puts(paging_on ? "ON, CR3=" : "OFF");
    if (paging_on) put_hex(paging_cr3());
    putc('\n');
    puts("Frames  : free "); put_dec(pmm_free_count() * 4);
    puts(" KB (4 KB pages)\n");
    puts("Heap    : "); put_dec((uint32_t)(heap_size / 1024)); puts(" KB total, ");
    put_dec((uint32_t)(h.used_bytes / 1024)); puts(" KB used, "); put_dec((uint32_t)(h.free_bytes / 1024)); puts(" KB free\n");
    puts("Blocks  : "); put_dec((uint32_t)h.blocks); puts(" ("); put_dec((uint32_t)h.free_blocks);
    puts(" free), largest free "); put_dec((uint32_t)(h.largest_free / 1024)); puts(" KB\n");
}

static void cmd_alloc(const char *arg) {
    uint32_t n = parse_uint(arg);
    if (!n) { puts("Usage: alloc <bytes>\n"); return; }
    for (int i = 0; i < SLOTS; i++) {
        if (slot_ptr[i]) continue;
        void *p = kmalloc(n);
        if (!p) { puts("Out of memory\n"); return; }
        slot_ptr[i] = p; slot_size[i] = n;
        puts("#"); put_dec(i); puts(": "); put_dec(n); puts(" B at "); put_hex((uintptr_t)p); putc('\n');
        return;
    }
    puts("All 16 slots are used (free some)\n");
}

static void cmd_free(const char *arg) {
    uint32_t i = parse_uint(arg);
    if (i >= SLOTS || !slot_ptr[i]) { puts("Usage: free <slot 0-15> (see list)\n"); return; }
    kfree(slot_ptr[i]); slot_ptr[i] = 0;
    puts("Freed #"); put_dec(i); putc('\n');
}

static void cmd_list(void) {
    int any = 0;
    for (int i = 0; i < SLOTS; i++) if (slot_ptr[i]) {
        any = 1;
        puts("#"); put_dec(i); puts(": "); put_dec(slot_size[i]); puts(" B at "); put_hex((uintptr_t)slot_ptr[i]); putc('\n');
    }
    if (!any) puts("No allocations\n");
}

static uint64_t parse_hex(const char *s) {
    uint64_t v = 0;
    for (;; s++) {
        char c = *s;
        if (c >= '0' && c <= '9') v = v * 16 + (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v = v * 16 + (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = v * 16 + (uint32_t)(c - 'A' + 10);
        else return v;
    }
}

static void cmd_peek(const char *arg) {
    uintptr_t addr = parse_hex(arg) & ~(uintptr_t)3;
    puts("Reading "); put_hex(addr); puts(" ...\n");
    uint32_t v = *(volatile uint32_t *)addr;       /* може викликати Page Fault */
    puts("Value: "); put_hex(v); putc('\n');
}

static void cmd_vmtest(void) {
    if (!paging_on) { puts("Paging is off\n"); return; }
    const uintptr_t A = 0x2000000000ul, B = 0xE0000000ul;     /* A - вище 4 ГБ */
    uintptr_t fr = pmm_alloc();
    int ok = fr != 0 && paging_translate(0x100000) == 0x100000;
    ok = ok && paging_map(A, fr, PAGE_WRITE) == 0 && paging_map(B, fr, PAGE_WRITE) == 0;
    if (ok) {
        puts("Mapped "); put_hex(A); puts(" and "); put_hex(B);
        puts(" -> frame "); put_hex(fr); putc('\n');
        *(volatile uint32_t *)A = 0xCAFEBABE;      /* пишемо через одну адресу ... */
        uint32_t back = *(volatile uint32_t *)B;   /* ... читаємо через іншу */
        puts("Wrote CAFEBABE via A, read via B: "); put_hex(back); putc('\n');
        ok = back == 0xCAFEBABE && paging_translate(A + 4) == fr + 4;
    }
    paging_unmap(A); paging_unmap(B);
    ok = ok && paging_translate(A) == PAGE_NONE && paging_translate(B) == PAGE_NONE;
    if (fr) pmm_free(fr);
    puts(ok ? "vmtest: PASS\n" : "vmtest: FAIL\n");
}

static void cmd_ps(void) {
    static const char *st[] = { "-", "ready", "sleep", "zombie", "new", "input" };
    puts("ID STATE   CPU   NAME\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        const struct task *t = task_get(i);
        if (!t || t->state == T_UNUSED) continue;
        put_dec((uint32_t)i); puts("  ");
        puts(st[t->state]);
        for (size_t k = kstrlen(st[t->state]); k < 8; k++) putc(' ');
        put_dec(t->runtime); puts("  "); puts(t->name);
        if (t->is_user) puts(" [user]");
        putc('\n');
    }
}

static void cmd_spawn(const char *arg) {
    int id = spawn_demo(arg);
    if (id == -1) puts("Usage: spawn <counter|spinner|busy|countdown>\n");
    else if (id < 0) puts("No free task slots\n");
    else { puts("Started task #"); put_dec((uint32_t)id); puts(" ("); puts(arg); puts(")\n"); }
}

static volatile int sync_busy = 0, sync_owner = -1;     /* замок запису на диск і задача, яка його тримає */

static void cmd_kill(const char *arg) {
    int id = (int)parse_uint(arg);
    uint32_t f = irq_save();
    int busy = id > 0 && (id == sync_owner || id == disk_owner());  /* інакше замок диска лишився б зайнятим назавжди */
    int r = busy ? -1 : task_kill(id);
    irq_restore(f);
    if (busy) puts("This task is writing to the disk, try again\n");
    else if (r == 0) puts("Task killed\n");
    else puts("Usage: kill <id>  (see ps; shell #0 can't be killed)\n");
}

/* ---------- файлова система ---------- */
static char cwdp[VPATH_MAX] = "/";               /* поточний каталог терміналу: у пам'яті або на розділі диска */
const char *sys_shell_cwd(void) { return cwdp; } /* для стільниці: не видаляти каталог, у якому стоїть термінал */
static int cwd_node(void) { int i = fs_resolve(0, cwdp); return i < 0 ? 0 : i; }      /* для програм: вони бачать лише файли в пам'яті */
static const char *full(const char *arg) {       /* аргумент команди -> абсолютний шлях (спільний буфер); лапки навколо зайві, але дозволені */
    static char p[VPATH_MAX], q[VPATH_MAX];
    size_t n = kstrlen(arg);
    if (n > 1 && n < sizeof q && arg[0] == '"' && arg[n - 1] == '"') { ks_cpy(q, arg + 1, sizeof q); q[n - 2] = 0; arg = q; }
    return vfs_abs(cwdp, arg, p) ? "/?" : p;
}

static void fs_err(int e) { puts("Error: "); puts(fs_strerror(e)); putc('\n'); }

static void put_dec_w(uint32_t v, int w) {
    char b[11]; int i = 10; b[i] = 0;
    if (!v) b[--i] = '0';
    while (v) { b[--i] = (char)('0' + v % 10); v /= 10; }
    for (int k = 10 - i; k < w; k++) putc(' ');
    puts(b + i);
}

/* ---------- диск: автозбереження ---------- */
static uint32_t synced_gen = 0;                  /* версія файлів, яка вже на диску */

static struct blk store; static int stored;      /* ділянка диска, де лежать файли Freedom OS */
static int st_rd(uint32_t lba, uint32_t n, void *b) { disk_lock(1); int r = blk_read(&store, lba, n, b); disk_lock(0); return r; }
static int st_wr(uint32_t lba, uint32_t n, const void *b) { disk_lock(1); int r = blk_write(&store, lba, n, b) || blk_flush(&store) ? -1 : 0; disk_lock(0); return r; }
static struct blockdev store_bd = { 0, st_rd, st_wr };

/* Запис на диск можуть ініціювати і шелл, і стільниця: тримаємо простий замок, щоб не писали одночасно */
static int sync_lock(void) {
    uint32_t f = irq_save();
    int ok = !sync_busy;
    if (ok) { sync_busy = 1; sync_owner = task_current(); }
    irq_restore(f);
    return ok;
}
static void sync_unlock(void) { sync_owner = -1; sync_busy = 0; }

static void sync_wait(void) { while (!sync_lock()) { if (task_current() == 0) __asm__ volatile("hlt"); else task_sleep(1); } }

static void autosync(void) {                     /* викликається перед кожним запрошенням, якщо файли змінилися */
    if (!persist_ready() || fs_generation() == synced_gen) return;
    if (!sync_lock()) return;                    /* хтось уже пише; зміни підхопить наступний виклик */
    uint32_t g = fs_generation();
    int r = persist_sync();
    synced_gen = g;
    sync_unlock();
    if (r != PST_OK) { puts("[disk] save failed: "); puts(persist_strerror(r)); putc('\n'); }
}
static void autosync_wait(void) {                /* перед вимкненням: дочекатись і чужого запису, але не вічно */
    for (int i = 0; i < 30 * TIMER_HZ && persist_ready() && fs_generation() != synced_gen; i++) {
        autosync();
        __asm__ volatile("hlt");
    }
}

/* Диск працює опитуванням, тож запис із задачі gui зупиняв би стільницю. Пише окрема задача, gui її лише будить. */
static int saver_id = -1;
static void saver_task(void *arg) {
    (void)arg;
    for (;;) { autosync(); task_sleep(60 * TIMER_HZ); }
}
static int saver_alive(void) {
    const struct task *t = task_get(saver_id);
    return t && t->state != T_UNUSED && t->state != T_ZOMBIE && !kstrcmp(t->name, "autosave");
}
void sys_autosync(void) {                        /* для стільниці */
    if (!persist_ready() || fs_generation() == synced_gen) return;
    if (saver_alive()) sched_wake(saver_id, 0);
    else autosync();                             /* задачі немає: не вистачило місця або її зупинили */
}

static void prompt(void) {
    autosync();
    puts("freedom:"); puts(cwdp); puts("> ");
}

static void put_size(uint64_t v, int w) {        /* байти, а завеликі для 32 біт - у мегабайтах */
    if (v <= 0xFFFFFFFFu) { put_dec_w((uint32_t)v, w); return; }
    put_dec_w((uint32_t)(v >> 20), w - 1); putc('M');
}
static void cmd_ls(const char *arg) {
    struct vlist l; struct vstat s; const char *p = full(*arg ? arg : ".");
    int r = vfs_stat(p, &s);
    if (r < 0) { fs_err(r); return; }
    if (s.type == FS_FILE) { put_size(s.size, 10); puts("  "); puts(vfs_base(p)); putc('\n'); return; }
    if ((r = vfs_list(p, &l)) < 0) { fs_err(r); return; }
    fg_interrupt = 0;
    for (uint32_t i = 0; i < l.n && !fg_interrupt; i++) {
        const struct vent *c = &l.v[i];
        if (c->type == FS_DIR) puts("     <DIR>"); else put_size(c->size, 10);
        puts("  "); puts(c->name); puts(c->type == FS_DIR ? "/" : ""); puts(c->odd ? "  (link or encrypted)\n" : "\n");
    }
    if (!l.n) puts("(empty)\n");
    vlist_free(&l);
}

static void cmd_cd(const char *arg) {
    struct vstat s; const char *p = full(*arg ? arg : "/");
    int r = vfs_stat(p, &s);
    if (r < 0) fs_err(r);
    else if (s.type != FS_DIR) fs_err(FS_ENOTDIR);
    else ks_cpy(cwdp, p, sizeof cwdp);
}

static void cmd_pwd(void) { puts(cwdp); putc('\n'); }

static void cmd_cat(const char *arg) {
    if (!*arg) { puts("Usage: cat <file>\n"); return; }
    uint8_t *d; uint32_t n;
    int r = vfs_load(full(arg), &d, &n, 1u << 20);   /* довшого на цьому екрані не прочитати */
    if (r < 0) { fs_err(r); return; }
    fg_interrupt = 0;
    for (uint32_t k = 0; k < n && !fg_interrupt; k++) putc((char)d[k]);
    if (n && d[n - 1] != '\n') putc('\n');
    kfree(d);
}

static void cmd_echo(const char *arg) {
    const char *gt = arg;
    while (*gt && *gt != '>') gt++;
    if (!*gt) { puts(arg); putc('\n'); return; }
    int append = gt[1] == '>';
    const char *f = gt + (append ? 2 : 1);
    while (*f == ' ') f++;
    if (!*f) { puts("Usage: echo text > file   (>> to append)\n"); return; }
    char buf[512]; int n = 0;
    for (const char *t = arg; t < gt && n < 510; t++) buf[n++] = *t;
    while (n > 0 && buf[n - 1] == ' ') n--;
    buf[n++] = '\n';
    int r = vfs_save(full(f), buf, (uint32_t)n, append);
    if (r < 0) fs_err(r);
}

/* Відрізати шлях; з пробілами - у лапках: cp "My file.txt" /mnt/hda1 */
static const char *next_path(const char *s, char *o, int max) {
    int n = 0; char q = *s == '"' ? *s++ : ' ';
    while (*s && *s != q && n < max - 1) o[n++] = *s++;
    o[n] = 0;
    if (*s == '"') s++;
    while (*s == ' ') s++;
    return s;
}
static int copy_tick(void *u, uint64_t done, uint64_t total) {      /* великі копії показують відсотки; Ctrl+C перериває */
    int *last = u, p = total ? (int)(done * 100 / total) : 100;
    if (total > (32u << 20) && p / 10 != *last / 10) { put_dec((uint32_t)p / 10 * 10); puts("% "); *last = p; }
    return fg_interrupt;
}
static void cmd_cp(const char *arg) {
    static char a[VPATH_MAX], src[VPATH_MAX], b[VPATH_MAX];
    int rec = kstartswith(arg, "-r "), last = 0;
    if (rec) for (arg += 3; *arg == ' '; arg++) { }
    next_path(next_path(arg, a, sizeof a), b, sizeof b);
    if (!a[0] || !b[0]) { puts("Usage: cp [-r] <src> <dst>   (use \"quotes\" for names with spaces)\n"); return; }
    ks_cpy(src, full(a), sizeof src);
    fg_interrupt = 0;
    int r = vfs_copy(src, full(b), rec, copy_tick, &last);
    if (last) putc('\n');
    if (r < 0) fs_err(r);
}

static void tree(const char *path, int depth) {
    struct vlist l; char *q = depth < 32 ? kmalloc(VPATH_MAX) : 0;
    if (!q) return;
    if (!vfs_list(path, &l)) {
        for (uint32_t i = 0; i < l.n && !fg_interrupt; i++) {
            for (int k = 0; k < depth; k++) puts("  ");
            puts(l.v[i].name);
            if (l.v[i].type != FS_DIR) { putc('\n'); continue; }
            puts("/\n");
            if (kstrlen(path) + kstrlen(l.v[i].name) + 2 > VPATH_MAX) continue;
            ks_cpy(q, path, VPATH_MAX); if (path[1]) ks_cat(q, "/", VPATH_MAX);
            ks_cat(q, l.v[i].name, VPATH_MAX);
            tree(q, depth + 1);
        }
        vlist_free(&l);
    }
    kfree(q);
}

static void cmd_df(void) {
    uint32_t nn = 0, bytes = 0; uint64_t a, b;
    for (int i = 0; i < FS_MAX_NODES; i++) {
        const struct fs_node *n = fs_get(i);
        if (!n) continue;
        nn++;
        if (n->type == FS_FILE) bytes += n->size;
    }
    puts("Nodes: "); put_dec(nn); puts("/"); put_dec(FS_MAX_NODES);
    puts(" used, file data: "); put_dec(bytes / 1024); puts(" KB\n");
    if (persist_ready()) { puts("Disk : room for "); put_dec(persist_capacity() / 2048); puts(" MB of files, one file up to "); put_dec(FS_MAX_FILE >> 20); puts(" MB\n"); }
    for (int i = 0; vfs_mount(i); i++) {
        char p[24] = "/mnt/";
        ks_cat(p, vfs_mount(i)->name, sizeof p);
        puts(p); puts("  "); puts(vfs_mount(i)->vol->fs);
        if (!vfs_space(p, &a, &b)) { puts("  "); put_dec((uint32_t)(b >> 20)); puts(" MB free of "); put_dec((uint32_t)(a >> 20)); puts(" MB"); }
        puts(vfs_mount(i)->vol->ro ? "  read-only\n" : "\n");
    }
}

static int has_slash(const char *p) { for (; *p; p++) if (*p == '/') return 1; return 0; }

/* Розібрати "арг1 арг2 &": прибрати завершальний '&' (фоновий запуск) */
static void parse_args(const char *arg, char *out, int *bg) {
    int n = 0;
    while (arg[n] && n < 127) { out[n] = arg[n]; n++; }
    while (n > 0 && out[n - 1] == ' ') n--;
    *bg = 0;
    if (n > 0 && out[n - 1] == '&') { *bg = 1; n--; while (n > 0 && out[n - 1] == ' ') n--; }
    out[n] = 0;
}

/* Запустити програму. Повертає 0 - запущено, -1 - програми немає, -2 - не вдалося створити процес.
 * search_cwd=1 (команда run): спершу шукаємо у поточному каталозі, потім у /bin.
 * Для голого імені команди шукаємо лише в /bin, щоб випадково не виконати текстовий файл. */
static int launch(const char *prog, const char *args, int bg, int search_cwd) {
    uint8_t *img = 0; uint32_t size = 0; char name[12];
    int r = search_cwd || has_slash(prog) ? vfs_load(full(prog), &img, &size, USER_MAX_IMAGE + 1) : FS_ENOENT;
    if (r < 0 && !has_slash(prog) && kstrlen(prog) < FS_PATH_MAX - 6) {
        char alt[FS_PATH_MAX];
        ks_cpy(alt, "/bin/", sizeof alt); ks_cat(alt, prog, sizeof alt);
        r = vfs_load(alt, &img, &size, USER_MAX_IMAGE + 1);
    }
    if (r < 0) return -1;
    ks_cpy(name, vfs_base(prog), sizeof name);
    int id = task_create_user(name, img, size, cwd_node(), args);      /* образ скопійовано в сторінки процесу */
    kfree(img);
    if (id < 0) return -2;
    if (bg) {
        puts("Started process #"); put_dec((uint32_t)id); puts(" ("); puts(name); puts(") in background\n");
        return 0;
    }
    fg_interrupt = 0;                                  /* foreground: шелл чекає завершення, Ctrl+C - зупиняє */
    while (task_get(id)->state != T_ZOMBIE && task_get(id)->state != T_UNUSED) {
        if (fg_interrupt) { task_kill(id); puts("^C\n"); break; }
        __asm__ volatile("hlt");
    }
    task_reap();
    return 0;
}

static void cmd_run(const char *arg) {
    if (!*arg) { puts("Usage: run <program> [args] [&]   (see ls /bin)\n"); return; }
    char prog[FS_PATH_MAX]; int n = 0;
    while (*arg && *arg != ' ' && n < FS_PATH_MAX - 1) prog[n++] = *arg++;
    prog[n] = 0;
    while (*arg == ' ') arg++;
    char a[130]; int bg;
    parse_args(arg, a, &bg);
    int r = launch(prog, a, bg, 1);
    if (r == -1) fs_err(FS_ENOENT);
    else if (r < 0) puts("Cannot start process (no free slots or memory, or file too big)\n");
}

#define PROG(n) extern const uint8_t prog_##n##_start[], prog_##n##_end[];
PROG(hello) PROG(count) PROG(spin) PROG(evil) PROG(priv) PROG(cat) PROG(ls) PROG(notes) PROG(badptr)
#define SEED_PROG(n) fs_write_path(0, "/bin/" #n, prog_##n##_start, \
                                   (uint32_t)(prog_##n##_end - prog_##n##_start), 0)

static void fs_seed(void) {
    fs_create(0, "/home", FS_DIR);
    fs_create(0, "/home/user", FS_DIR);
    fs_create(0, "/tmp", FS_DIR);
    const char *t = "Welcome to Freedom OS!\nTry: hello, notes a.txt, cat a.txt, ls /bin, help prog\n";
    fs_write_path(0, "/readme.txt", t, (uint32_t)kstrlen(t), 0);
}

/* /bin завжди перезаписуємо програмами, вбудованими в ядро: після оновлення системи вони актуальні */
static const char *bin_names[] = { "hello", "count", "spin", "evil", "priv", "cat", "ls", "notes", "badptr" };

static void seed_bin(void) {
    fs_set_privileged(1);                        /* /bin захищений для всіх, крім ядра */
    fs_create(0, "/bin", FS_DIR);
    SEED_PROG(hello); SEED_PROG(count); SEED_PROG(spin); SEED_PROG(evil); SEED_PROG(priv);
    SEED_PROG(cat); SEED_PROG(ls); SEED_PROG(notes); SEED_PROG(badptr);
    int bin = fs_resolve(0, "/bin");             /* прибрати програми, яких у цій версії системи вже немає */
    for (int i = 1; i < FS_MAX_NODES && bin > 0; i++) {
        const struct fs_node *c = fs_get(i);
        if (!c || c->parent != bin) continue;
        int known = 0;
        for (unsigned b = 0; b < sizeof bin_names / sizeof bin_names[0]; b++)
            if (!kstrcmp(c->name, bin_names[b])) known = 1;
        if (!known) {
            char path[FS_PATH_MAX] = "/bin/";
            int n = 5;
            for (const char *q = c->name; *q && n < FS_PATH_MAX - 1; q++) path[n++] = *q;
            path[n] = 0;
            fs_remove_tree(0, path, 0);
        }
    }
    fs_set_privileged(0);
}

/* ---- сховище файлів Freedom OS: весь диск (як до версії 1.8) або окремий розділ ---- */
int storage_magic(const struct blk *b) {
    uint8_t s[1024];
    return b->count >= PERSIST_MIN_SECTORS && !blk_read(b, 0, 2, s) && (le32(s) == 0x4D445246 || le32(s + 512) == 0x4D445246);
}
static uint32_t storage_version(const struct blk *b) {      /* найновіший знімок у томі */
    uint8_t s[1024]; uint32_t v = 0;
    if (blk_read(b, 0, 2, s)) return 0;
    for (int i = 0; i < 1024; i += 512) if (le32(s + i) == 0x4D445246 && le32(s + i + 8) > v) v = le32(s + i + 8);
    return v;
}
int storage_where(struct blk *b) { if (stored && b) *b = store; return stored; }
static int storage_open(const struct blk *b) {
    store = *b;
    store_bd.sectors = b->count > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)b->count;
    int r = persist_attach(&store_bd);
    stored = r == PST_OK;
    return r;
}
void storage_release(void) { sync_wait(); persist_detach(); stored = 0; sync_unlock(); }
int storage_use(const struct blk *b) {
    uint32_t top = stored ? persist_seq() : 0, v;       /* томів може бути кілька: після перезавантаження беремо той, де версія найбільша */
    disk_lock(1);
    for (int i = 0; disk_get(i); i++) for (int k = 0; k < disk_get(i)->nv; k++) if (disk_get(i)->v[k].state == DV_FREEDOM && (v = storage_version(&disk_get(i)->v[k].b)) > top) top = v;
    disk_lock(0);
    sync_wait();
    persist_detach();
    int r = storage_open(b);
    if (r == PST_OK) r = persist_format(top);
    if (r == PST_OK) synced_gen = fs_generation(); else { persist_detach(); stored = 0; }
    sync_unlock();
    return r == PST_OK ? 0 : r == PST_ESIZE || r == PST_ETOOBIG ? FS_ENOSPC : r == PST_ENOMEM ? FS_ENOMEM : FS_EIO;
}

static void put_mb(uint64_t sectors) {
    uint64_t mb = sectors / 2048;
    if (mb >= 10240) { put_dec((uint32_t)(mb / 1024)); puts(" GB"); } else { put_dec((uint32_t)mb); puts(" MB"); }
}
static void put_pad(const char *s, size_t w) { puts(s); for (size_t n = kstrlen(s); n < w; n++) putc(' '); }
static void show_disk(struct disk *d) {
    puts(d->name); puts(": "); puts(d->model); puts(", "); put_mb(d->dev.sectors); puts(ata_dma((int)(intptr_t)d->dev.u) ? ", DMA, " : ", PIO, ");
    puts(d->io_error ? "READ ERROR\n" : d->t.kind == PT_GPT ? "GPT" : d->t.kind == PT_MBR ? "MBR" : d->nv ? "no partitions" : "blank\n");
    if (d->t.damaged) puts(d->t.damaged == 1 ? " (main GPT copy damaged, the backup one is used)" : " (backup GPT copy missing, any change restores it)");
    if (!d->io_error && (d->t.kind || d->nv)) putc('\n');
    for (int i = 0; i < d->nv; i++) {
        struct dview *v = &d->v[i];
        puts("  "); put_pad(v->name, 7); put_pad(v->what ? v->what : "?", 19); put_mb(v->b.count);
        if (v->state == DV_MOUNTED) { puts("  /mnt/"); puts(v->name); if (v->vol.label[0]) { puts("  \""); puts(v->vol.label); puts("\""); } if (v->vol.ro) puts("  read-only"); if (v->vol.unclean) puts("  (was not shut down cleanly)"); }
        if (v->state == DV_FREEDOM) puts(disk_busy_with(d, v->num) ? "  files of Freedom OS, saved automatically" : "  files of Freedom OS (not in use)");
        if (v->state == DV_BAD) puts("  damaged file system");
        putc('\n');
    }
}
static void cmd_disks(void) {
    if (!disk_get(0)) puts("No disks: files live in RAM only\n");
    for (int i = 0; disk_get(i); i++) show_disk(disk_get(i));
}

static void storage_init(void) {
    int n = disk_init(); const struct dview *mounted = 0, *best; uint32_t limit = 0xFFFFFFFFu;
    do {                                             /* томи Freedom OS - від найновішого; зіпсований пропускаємо */
        uint32_t top = 0, s;
        best = 0;
        for (int i = 0; disk_get(i); i++) for (int k = 0; k < disk_get(i)->nv; k++) {
            const struct dview *v = &disk_get(i)->v[k];
            if (v->state == DV_FREEDOM && (s = storage_version(&v->b)) > top && s < limit) { top = s; best = v; }
        }
        if (!best) break;
        const struct dview *v = best;
        limit = top;
        int r = storage_open(&v->b);
        if (r == PST_OK) r = persist_mount();
        if (r == PST_OK) mounted = v;
        else { puts("Cannot load files from "); puts(v->name); puts(": "); puts(persist_strerror(r)); putc('\n'); persist_detach(); stored = 0; }
    } while (!mounted);
    if (!n) puts("No disk found: files live in RAM only.\n"); else cmd_disks();
    if (mounted) { puts("Files loaded from "); puts(mounted->name); puts(" (version "); put_dec(persist_seq()); puts(").\n"); }
    if (n && !mounted) puts("Nothing is written to the disks until you choose where to keep your files:\n"
                            "'format yes' takes the whole blank disk hda, 'help disk' tells about partitions.\n");
    if (!mounted) fs_seed();
    seed_bin();
    putc('\n');
}

static void cmd_disk(void) {
    cmd_disks();
    if (persist_ready()) { puts("Storage: version "); put_dec(persist_seq()); puts(", autosave ON\n"); }
    else puts("Storage: not chosen, your files stay in RAM (see 'help disk')\n");
}

static void cmd_sync(void) {
    if (!persist_ready()) { puts("No formatted disk to save to (see disk)\n"); return; }
    sync_wait();
    int r = persist_sync();
    synced_gen = fs_generation();
    sync_unlock();
    if (r == PST_OK) { puts("Saved (version "); put_dec(persist_seq()); puts(")\n"); }
    else { puts("Save failed: "); puts(persist_strerror(r)); putc('\n'); }
}

static void cmd_format(const char *arg) {
    struct disk *d = disk_get(0);
    if (!d) { puts("No usable disk.\n"); return; }
    if (d->io_error || d->t.kind != PT_EMPTY || (d->nv && d->v[0].state != DV_FREEDOM)) {      /* чужі розділи й файли ця команда не чіпає */
        puts(d->name); puts(" already has partitions or a file system, so 'format' refuses to touch it:\n"); show_disk(d);
        puts("To keep Freedom OS files here, make a partition and run: mkfs freedom <partition> yes\n");
        return;
    }
    if (kstrcmp(arg, "yes")) {
        puts("WARNING: this ERASES the disk "); puts(d->name); puts(" ("); puts(d->model); puts(", "); put_mb(d->dev.sectors);
        puts(") and turns it into a Freedom OS volume.\nType 'format yes' to continue.\n");
        return;
    }
    int r = disk_mkfs(d, 0, PK_FREEDOM, "");
    if (r < 0) { puts("Format failed: "); puts(disk_strerror(r)); putc('\n'); }
    else puts("Disk formatted. Files are now saved automatically.\n");
}

/* part <диск> new gpt|mbr yes; part <диск> add <МБ|all> [вид] [ім'я]; part <диск> del <номер> yes */
static const char *next_word(const char *s, char *out, int max);
static void part_usage(void) {
    puts("Usage: part <disk> new gpt|mbr yes          new empty table, ERASES the whole disk\n"
         "       part <disk> add <MB|all> [fat32|freedom|linux|ntfs] [name]\n"
         "       part <disk> del <number> yes         delete a partition with its files\n");
}
static int disk_result(int r, const char *ok) {
    if (r < 0) { puts("Error: "); puts(disk_strerror(r)); putc('\n'); return 0; }
    puts(ok);
    return 1;
}
static void cmd_part(const char *arg) {
    char dn[16], op[16], a[32], b[32];
    const char *p = next_word(next_word(next_word(arg, dn, sizeof dn), op, sizeof op), a, sizeof a), *rest = next_word(p, b, sizeof b);
    if (!dn[0]) { cmd_disks(); return; }
    struct disk *d = disk_named(dn);
    if (!d) { puts("No such disk (see disks)\n"); return; }
    int num = (int)parse_uint(a);
    if (!kstrcmp(op, "new") && (!kstrcmp(a, "gpt") || !kstrcmp(a, "mbr"))) {
        if (kstrcmp(b, "yes")) {
            show_disk(d); puts("ALL of this will be ERASED. Add 'yes' to the command to continue.\n");
            if (disk_busy_with(d, -1)) puts("Your Freedom OS files are kept on this disk. They will stay in RAM only.\n");
            return;
        }
        if (disk_result(disk_table(d, a[0] == 'g' ? PT_GPT : PT_MBR), "New partition table created.\n")) show_disk(d);
    } else if (!kstrcmp(op, "add") && a[0]) {
        static const char *const kinds[] = { "fat32", "ntfs", "freedom", "linux" };
        int what = b[0] ? -1 : PK_FAT32;
        for (int i = 0; i < 4; i++) if (!kstrcmp(b, kinds[i])) what = i;
        if (what < 0 || (!num && kstrcmp(a, "all"))) { part_usage(); return; }
        int r = disk_add(d, what, 0, (uint64_t)num, rest);
        if (disk_result(r, "Partition created")) { puts(": "); puts(d->name); put_dec((uint32_t)r); puts(what == PK_FAT32 || what == PK_FREEDOM ? ". Now format it with mkfs.\n" : ".\n"); show_disk(d); }
    } else if (!kstrcmp(op, "del") && num) {
        if (kstrcmp(b, "yes")) { puts("The partition and all its files will be LOST. Add 'yes' to the command to continue.\n"); return; }
        if (disk_result(disk_del(d, num), "Partition deleted.\n")) show_disk(d);
    } else part_usage();
}
static void cmd_mkfs(const char *arg) {
    char fs[16], pn[16], label[32], yes[8]; struct disk *d = 0;
    const char *p = next_word(next_word(next_word(arg, fs, sizeof fs), pn, sizeof pn), label, sizeof label);
    next_word(p, yes, sizeof yes);
    if (!kstrcmp(label, "yes") && !yes[0]) { yes[0] = 'y'; label[0] = 0; }
    int what = !kstrcmp(fs, "fat32") ? PK_FAT32 : !kstrcmp(fs, "freedom") ? PK_FREEDOM : -1;
    if (what < 0 || !pn[0]) { puts("Usage: mkfs fat32|freedom <partition> [label] yes\n"); return; }
    struct dview *v = disk_view(pn, &d);
    int num = v ? v->num : 0;
    if (!v && !((d = disk_named(pn)) && d->t.kind == PT_EMPTY && !d->nv)) { puts("No such partition (see disks)\n"); return; }      /* порожній диск можна й без таблиці */
    if (!yes[0]) { puts("Everything on "); puts(pn); puts(" will be ERASED. Add 'yes' to the command to continue.\n"); return; }
    if (disk_result(disk_mkfs(d, num, what, label), what == PK_FREEDOM ? "Done. Your files are now saved here automatically.\n" : "Formatted.\n")) show_disk(d);
}

static void cmd_gui(void) {
    int r = gui_start(boot_fb_ok ? &boot_fb : 0);
    if (r != GUI_OK) { puts("Cannot start the desktop: "); puts(gui_strerror(r)); putc('\n'); return; }
    if (!saver_alive()) saver_id = task_create("autosave", saver_task, 0);
}

/* ---------- мережа ---------- */
static void put_ip(uint32_t ip) { char b[16]; ip_str(ip, b); puts(b); }
static void put_hex_w(uint32_t v, int digits) { while (digits--) putc("0123456789abcdef"[(v >> (4 * digits)) & 15]); }
static const char *next_word(const char *s, char *out, int max) {      /* відрізати слово; повертає решту рядка */
    int n = 0;
    while (*s == ' ') s++;
    while (*s && *s != ' ') { if (n < max - 1) out[n++] = *s; s++; }
    out[n] = 0;
    while (*s == ' ') s++;
    return s;
}

static void cmd_lspci(void) {
    for (int i = 0; i < pci_count(); i++) {
        const struct pci_dev *d = pci_get(i);
        put_hex_w(d->bus, 2); putc(':'); put_hex_w(d->dev, 2); putc('.'); put_hex_w(d->fn, 1); puts("  ");
        put_hex_w(d->ven, 4); putc(':'); put_hex_w(d->id, 4); puts("  "); puts(pci_class_name(d)); putc('\n');
    }
}

static void net_show(struct netif *n) {
    static const char *const cfg[] = { "none", "DHCP (searching)", "DHCP (requesting)", "DHCP", "static" };
    puts(n->name); puts(": "); puts(n->model); puts("\n  mac ");
    for (int i = 0; i < 6; i++) { if (i) putc(':'); put_hex_w(n->mac[i], 2); }
    puts("  link "); puts(n->link_up ? "up" : "down"); puts("  config "); puts(cfg[n->cfg]); putc('\n');
    if (n->ip) {
        puts("  ip "); put_ip(n->ip); puts("  mask "); put_ip(n->mask);
        puts("  gateway "); put_ip(n->gw); puts("  dns "); put_ip(n->dns); putc('\n');
    }
    puts("  frames: received "); put_dec(n->rx_frames); puts(", sent "); put_dec(n->tx_frames); putc('\n');
}
static void cmd_net(const char *arg) {
    char w[5][24];
    const char *p = arg;
    for (int i = 0; i < 5; i++) p = next_word(p, w[i], 24);
    if (!w[0][0]) {
        int any = 0;
        for (int i = 0; i < NET_IFS; i++) if (net_if(i)) { any = 1; net_show(net_if(i)); }
        if (!any) puts("No supported network card (need Intel e1000/e1000e or Realtek RTL8139, see lspci)\n");
    } else if (!kstrcmp(w[0], "dhcp")) {
        for (int i = 0; i < NET_IFS; i++) net_dhcp(i);
        puts("DHCP restarted, see net\n");
    } else if (!kstrcmp(w[0], "static") && net_if(IF_ETH)) {
        uint32_t ip, mask, gw, dns;
        if (!ip_parse(w[1], &ip) || !ip_parse(w[2], &mask) || !ip_parse(w[3], &gw) || !ip_parse(w[4], &dns)) puts("Usage: net static <ip> <mask> <gateway> <dns>\n");
        else net_static(IF_ETH, ip, mask, gw, dns);
    } else puts("Usage: net | net dhcp | net static <ip> <mask> <gateway> <dns>\n");
}

static int net_fail(int e) { if (e < 0) { puts("Error: "); puts(http_strerror(e)); putc('\n'); } return e < 0; }

static void cmd_ping(const char *arg) {
    uint32_t ip, ms;
    if (!*arg) { puts("Usage: ping <host or ip>\n"); return; }
    fg_interrupt = 0;
    if (net_fail(net_resolve(arg, &ip, &fg_interrupt))) return;
    for (int i = 0; i < 4 && !fg_interrupt; i++) {
        int e = net_ping(ip, &ms, &fg_interrupt);
        if (e == NET_ETIMEOUT) { puts("No reply from "); put_ip(ip); putc('\n'); continue; }
        if (net_fail(e)) return;
        puts("Reply from "); put_ip(ip); puts(": "); if (!ms) puts("<10"); else put_dec(ms); puts(" ms\n");
        uint32_t t = ticks;
        while (i < 3 && ticks - t < TIMER_HZ && !fg_interrupt) __asm__ volatile("hlt");
    }
}
static void cmd_dns(const char *arg) {
    uint32_t ip;
    if (!*arg) { puts("Usage: dns <host>\n"); return; }
    fg_interrupt = 0;
    if (!net_fail(net_resolve(arg, &ip, &fg_interrupt))) { put_ip(ip); putc('\n'); }
}

/* web <url> - текст сторінки в термінал; get <url> <file> - зберегти як є */
static void cmd_web(const char *arg, int save) {
    static char url[URL_MAX];
    static struct http_resp r;
    static struct http_progress p;
    const char *file = next_word(arg, url, sizeof url);
    if (!url[0] || (save && !*file)) { puts(save ? "Usage: get <url> <file>\n" : "Usage: web <url>\n"); return; }
    fg_interrupt = 0; p.abort = 0; net_abort_flag = &p.abort;
    int e = http_get(url, &r, &p);
    net_abort_flag = 0;
    if (net_fail(e)) return;
    puts("HTTP "); put_dec((uint32_t)r.status); puts(", "); put_dec(r.len); puts(" bytes"); puts(r.truncated ? " (incomplete)\n" : "\n");
    if (save) {
        int w = 0;
        if (r.status != 200 || r.truncated) puts("Not saved: the server did not return the whole file\n");
        else if ((w = vfs_save(full(file), r.body, r.len, 0)) < 0) fs_err(w);
    } else if (r.type[0] && !kstartswith(r.type, "text/")) puts("Not a text page (use get to save it)\n");
    else {
        struct page *pg = html_parse(r.body, r.len, r.charset, r.type[0] && kstrcmp(r.type, "text/html"));
        struct layout l = { 0, 0, 0, 0 };
        if (pg) {
            page_layout(pg, 78 * 8, &l);
            for (uint32_t i = 0; i < l.n && !fg_interrupt; i++) {
                const struct frag *q = &l.f[i];
                if (i && q->y != q[-1].y) putc('\n');
                if (!i || q->y != q[-1].y) for (int x = 0; x < q->x; x += 8) putc(' ');
                for (uint32_t k = 0; k < q->len; k++) putc(pg->text[q->off + k]);
            }
            putc('\n');
        }
        layout_free(&l); page_free(pg);
    }
    http_free(&r);
}

static void wifi_wait(void) {                        /* чекати завершення сканування чи під'єднання */
    fg_interrupt = 0;
    while (wifi_state() > WS_IDLE && wifi_state() < WS_UP && !fg_interrupt) if (!net_poll()) net_idle();
}
static void cmd_wifi(const char *arg) {
    char w[12];
    const char *rest = next_word(arg, w, sizeof w);
    if (!kstrcmp(w, "sim")) {
        if (!kstrcmp(rest, "off")) wifi_sim_stop();
        else if (wifi_sim_start()) puts("Out of memory\n");
        else puts("SIMULATED radio is on: this is NOT real Wi-Fi, only a test of the Wi-Fi code.\n"
                  "Try: wifi scan, wifi connect " SIM_SSID " " SIM_PASS "\n");
        return;
    }
    const struct wifi_radio *r = wifi_radio();
    if (!r) {
        int cards = 0;
        for (int i = 0; i < pci_count(); i++) if (pci_is_wifi(pci_get(i))) {
            cards++;
            puts("Wi-Fi card "); put_hex_w(pci_get(i)->ven, 4); putc(':'); put_hex_w(pci_get(i)->id, 4); puts(" found, but there is no driver for it yet\n");
        }
        if (!cards) puts("No Wi-Fi card found\n");
        puts("'wifi sim' turns on a simulated access point to test the Wi-Fi code\n");
        return;
    }
    if (!kstrcmp(w, "scan")) {
        if (wifi_scan()) { puts("Busy: disconnect first (wifi disconnect)\n"); return; }
        wifi_wait();
        for (int i = 0; i < wifi_bss_count(); i++) {
            const struct wifi_bss *b = wifi_bss_get(i);
            put_dec_w((uint32_t)b->signal, 4); puts("%  ch "); put_dec_w(b->chan, 2);
            puts(b->sec == SEC_OPEN ? "  open   " : b->sec == SEC_WPA2 ? "  WPA2   " : "  other  "); puts(b->ssid); putc('\n');
        }
    } else if (!kstrcmp(w, "connect") && *rest) {
        char ssid[33];
        const char *pw = next_word(rest, ssid, sizeof ssid);
        int e = wifi_connect(ssid, pw);
        if (!e) { wifi_wait(); e = wifi_state() == WS_UP ? WE_NONE : wifi_error(); }
        if (e) { puts("Failed: "); puts(wifi_error_name(e)); putc('\n'); }
        else if (wifi_state() == WS_UP) { puts("Connected to "); puts(wifi_ssid()); puts(", getting an address (see net)\n"); }
        else wifi_disconnect();                      /* Ctrl+C */
    } else if (!kstrcmp(w, "disconnect")) wifi_disconnect();
    else if (!w[0]) {
        puts("Radio: "); puts(r->name); puts("\nState: "); puts(wifi_state_name(wifi_state()));
        if (wifi_state() > WS_SCAN) { puts(", network "); puts(wifi_ssid()); }
        else if (wifi_error()) { puts(" ("); puts(wifi_error_name(wifi_error())); puts(")"); }
        putc('\n');
    } else puts("Usage: wifi | wifi scan | wifi connect <name> [password] | wifi disconnect | wifi sim [off]\n");
}

static void cmd_memtest(void) {
    struct heap_stats a, b;
    heap_get_stats(&a);
    uint32_t f0 = pmm_free_count();
    void *x = kmalloc(100), *y = kmalloc(200), *z = kmalloc(300);
    int ok = x && y && z && x != y && y != z;
    kfree(y); kfree(x); kfree(z);
    heap_get_stats(&b);
    ok = ok && b.blocks == a.blocks && b.free_bytes == a.free_bytes;
    uintptr_t p1 = pmm_alloc(), p2 = pmm_alloc();
    ok = ok && p1 && p2 && p1 != p2 && pmm_free_count() == f0 - 2;
    pmm_free(p1); pmm_free(p2);
    ok = ok && pmm_free_count() == f0;
    puts(ok ? "memtest: PASS\n" : "memtest: FAIL\n");
}

/* ---------- шелл ---------- */
static void reboot(void) {
    while (inb(0x64) & 2) { }
    outb(0x64, 0xFE);
}

static void timesync_task(void *arg) {
    (void)arg;
    for (;;) { clock_poll(); task_sleep(TIMER_HZ); }
}
static void put2(int v) { if (v < 10) putc('0'); put_dec((uint32_t)v); }
static void cmd_date(const char *arg) {
    if (!kstrcmp(arg, "sync")) {
        puts("Asking an NTP server...\n");
        int r = clock_sync();
        if (r) { puts("Sync failed: "); puts(net_strerror(r)); putc('\n'); return; }
    } else if (!kstrcmp(arg, "rtc")) {
        if (clock_from_rtc()) { puts("RTC gives no valid date\n"); return; }
    } else if (*arg) { puts("Usage: date [sync|rtc]\n"); return; }
    struct civil c;
    civil_from_unix(clock_local(), &c);
    put_dec((uint32_t)c.year); putc('-'); put2(c.mon); putc('-'); put2(c.day); putc(' ');
    put2(c.hour); putc(':'); put2(c.min); putc(':'); put2(c.sec);
    int off = zone_offset(clock_zone(), clock_now_unix()), a = off < 0 ? -off : off;
    puts(" UTC"); putc(off < 0 ? '-' : '+'); put_dec((uint32_t)(a / 60)); putc(':'); put2(a % 60);
    puts("  "); puts(zones[clock_zone()].id);
    puts(clock_source() == CS_NTP ? "  (NTP)\n" : clock_source() == CS_RTC ? "  (RTC)\n" : "  (unknown)\n");
}
static void cmd_tz(const char *arg) {
    if (*arg) {
        int z = -1;
        for (int i = 0; i < ZONES; i++) if (!kstrcmp(arg, zones[i].id)) z = i;
        if (z < 0) { puts("Unknown time zone (run tz for the list)\n"); return; }
        clock_set_zone(z);
        cmd_date("");
        return;
    }
    for (int i = 0; i < ZONES; i++) { puts(i == clock_zone() ? "* " : "  "); puts(zones[i].id); putc('\n'); }
}

/* для меню стільниці: зберегти файли і перезавантажити */
void sys_reboot(void) { autosync_wait(); reboot(); }

static void run(const char *cmd) {
    task_reap();
    if (kstrlen(cmd) == 0) return;
    char word[16]; int wl = 0;
    const char *arg = cmd;
    while (*arg && *arg != ' ') { if (wl < 15) word[wl++] = *arg; arg++; }
    word[wl] = 0;
    while (*arg == ' ') arg++;
    if (!kstrcmp(cmd, "help")) {
        puts("Commands:\n"
             "  help [fs|disk|mem|prog|net]   more help\n"
             "  clear, echo <t>, color <0-F>, uptime, about, reboot, halt\n"
             "  spawn <kind>   kernel task: counter spinner busy countdown\n"
             "  ps, kill <id>  list / stop tasks and processes\n"
             "  run <prog> [args] [&]   run a user-mode program\n"
             "  <prog> [args]  programs from /bin run by name (help prog)\n"
             "  date [sync|rtc]  time; sync with NTP or reread RTC\n"
             "  tz [zone]      list or choose the time zone\n"
             "  gui            start the graphical desktop (mouse, Ukrainian input)\n"
             "  crash          trigger a kernel exception (test)\n");
    } else if (!kstrcmp(cmd, "help prog")) {
        puts("User programs in /bin (run in ring 3):\n"
             "  hello          say hello\n"
             "  cat <file>     show a file (open/read syscalls)\n"
             "  ls [dir]       list a directory\n"
             "  notes <file>   append typed lines to a file (empty line = save)\n"
             "  count, spin    sleep/busy demos\n"
             "  evil, priv, badptr   try to break the kernel (it survives)\n"
             "Add '&' to run in background. Ctrl+C stops a foreground program.\n");
    } else if (!kstrcmp(cmd, "help net")) {
        puts("Network commands:\n"
             "  net            show cards, addresses and link state\n"
             "  net dhcp       get an address again\n"
             "  net static <ip> <mask> <gateway> <dns>\n"
             "  ping <host>    dns <host>\n"
             "  web <url>      show a web page as text (http:// or https://)\n"
             "  get <url> <file>   download a file (up to 16 MB)\n"
             "  wifi           Wi-Fi state; scan, connect <name> [password], disconnect\n"
             "  wifi sim       simulated access point (there are no real Wi-Fi drivers yet)\n"
             "  lspci          list PCI devices\n"
             "The graphical browser is in the desktop menu (gui).\n");
    } else if (!kstrcmp(cmd, "help mem")) {
        puts("Memory commands:\n"
             "  mem            memory statistics\n"
             "  alloc <n>      kmalloc n bytes;  free <slot>;  list\n"
             "  memtest        self-test of heap and page allocator\n"
             "  vmtest         test virtual memory mapping\n"
             "  peek <hex>     read memory at address (try 0)\n");
    } else if (!kstrcmp(cmd, "help fs")) {
        puts("Files (in RAM; partitions of the disks are under /mnt):\n"
             "  ls [path]      list directory\n"
             "  cd [path]      change directory\n"
             "  pwd            current directory\n"
             "  mkdir <path>   create directory\n"
             "  touch <path>   create empty file\n"
             "  cat <file>     show file\n"
             "  echo t > f     write text to file (>> appends)\n"
             "  cp [-r] <a> <b>   copy file/folder; names with spaces in \"quotes\"\n"
             "  rm [-r] <path> remove file/folder (-r: with contents)\n"
             "  tree [path]    show all files\n"
             "  df             file system usage\n"
             "  disk           disks and where your files are kept (help disk)\n"
             "  sync           save files to disk now (automatic otherwise)\n"
             "  format yes     keep files on the whole blank disk hda\n");
    } else if (!kstrcmp(cmd, "help disk")) {
        puts("Disks hda..hdd, partitions hda1, hda2... FAT32 and NTFS (read-only) open by themselves in /mnt/hda1.\n"
             "  disks          list disks and partitions\n"
             "  part <disk> new gpt|mbr yes      new empty table (ERASES the disk)\n"
             "  part <disk> add <MB|all> [fat32|freedom|linux|ntfs] [name]\n"
             "  part <disk> del <number> yes     delete a partition\n"
             "  mkfs fat32|freedom <partition> [label] yes     format a partition\n"
             "To keep your own files on a partitioned disk: part hda add 500 freedom, then\n"
             "mkfs freedom hda1 yes. The desktop has the same in the Disks window.\n");
    } else if (!kstrcmp(cmd, "clear")) {
        clear();
    } else if (kstartswith(cmd, "echo ")) {
        cmd_echo(cmd + 5);
    } else if (!kstrcmp(word, "ls")) {
        cmd_ls(arg);
    } else if (!kstrcmp(word, "cd")) {
        cmd_cd(arg);
    } else if (!kstrcmp(word, "pwd")) {
        cmd_pwd();
    } else if (!kstrcmp(word, "mkdir")) {
        if (!*arg) puts("Usage: mkdir <path>\n");
        else { int r = vfs_create(full(arg), FS_DIR); if (r < 0) fs_err(r); }
    } else if (!kstrcmp(word, "touch")) {
        if (!*arg) puts("Usage: touch <path>\n");
        else { int r = vfs_create(full(arg), FS_FILE); if (r < 0 && r != FS_EEXIST) fs_err(r); }
    } else if (!kstrcmp(word, "cat")) {
        cmd_cat(arg);
    } else if (!kstrcmp(word, "cp")) {
        cmd_cp(arg);
    } else if (!kstrcmp(word, "rm")) {
        if (!*arg) puts("Usage: rm [-r] <path>\n");
        else if (kstartswith(arg, "-r ")) {            /* -r: разом із вмістом */
            const char *p = arg + 3;
            while (*p == ' ') p++;
            int r = *p ? vfs_remove(full(p), 1, cwdp) : FS_EINVAL;
            if (r < 0) fs_err(r);
        } else { int r = vfs_remove(full(arg), 0, cwdp); if (r < 0) fs_err(r); }
    } else if (!kstrcmp(word, "tree")) {
        const char *q = full(*arg ? arg : "."); char *t = kmalloc(VPATH_MAX);
        if (t) { ks_cpy(t, q, VPATH_MAX); puts(t); putc('\n'); fg_interrupt = 0; tree(t, 1); kfree(t); }
    } else if (!kstrcmp(word, "df")) {
        cmd_df();
    } else if (!kstrcmp(word, "net")) {
        cmd_net(arg);
    } else if (!kstrcmp(word, "lspci")) {
        cmd_lspci();
    } else if (!kstrcmp(word, "ping")) {
        cmd_ping(arg);
    } else if (!kstrcmp(word, "dns")) {
        cmd_dns(arg);
    } else if (!kstrcmp(word, "web")) {
        cmd_web(arg, 0);
    } else if (!kstrcmp(word, "get")) {
        cmd_web(arg, 1);
    } else if (!kstrcmp(word, "wifi")) {
        cmd_wifi(arg);
    } else if (!kstrcmp(word, "gui")) {
        cmd_gui();
    } else if (!kstrcmp(word, "disk")) {
        cmd_disk();
    } else if (!kstrcmp(word, "disks")) {
        cmd_disks();
    } else if (!kstrcmp(word, "part")) {
        cmd_part(arg);
    } else if (!kstrcmp(word, "mkfs")) {
        cmd_mkfs(arg);
    } else if (!kstrcmp(word, "sync")) {
        cmd_sync();
    } else if (!kstrcmp(word, "format")) {
        cmd_format(arg);
    } else if (!kstrcmp(word, "run")) {
        cmd_run(arg);
    } else if (kstartswith(cmd, "color ")) {
        char c = cmd[6];
        int v = (c >= '0' && c <= '9') ? c - '0' :
                (c >= 'a' && c <= 'f') ? c - 'a' + 10 :
                (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (v < 0) puts("Usage: color <0-F>\n"); else color = (uint8_t)v;
    } else if (!kstrcmp(word, "date")) {
        cmd_date(arg);
    } else if (!kstrcmp(word, "tz")) {
        cmd_tz(arg);
    } else if (!kstrcmp(cmd, "uptime")) {
        uint32_t t = ticks;
        puts("Uptime: "); put_dec(t / TIMER_HZ); puts(" s ("); put_dec(t); puts(" ticks)\n");
    } else if (!kstrcmp(cmd, "mem")) {
        cmd_mem();
    } else if (kstartswith(cmd, "alloc ")) {
        cmd_alloc(cmd + 6);
    } else if (kstartswith(cmd, "free ")) {
        cmd_free(cmd + 5);
    } else if (!kstrcmp(cmd, "list")) {
        cmd_list();
    } else if (kstartswith(cmd, "spawn ")) {
        cmd_spawn(cmd + 6);
    } else if (!kstrcmp(cmd, "ps")) {
        cmd_ps();
    } else if (kstartswith(cmd, "kill ")) {
        cmd_kill(cmd + 5);
    } else if (!kstrcmp(cmd, "vmtest")) {
        cmd_vmtest();
    } else if (kstartswith(cmd, "peek ")) {
        cmd_peek(cmd + 5);
    } else if (!kstrcmp(cmd, "memtest")) {
        cmd_memtest();
    } else if (!kstrcmp(cmd, "crash")) {
        /* Ділення на нуль у C - UB, компілятор його викидає, тому робимо інструкцією DIV напряму */
        __asm__ volatile("xor %%edx, %%edx\n mov $1, %%eax\n xor %%ecx, %%ecx\n div %%ecx"
                         : : : "eax", "ecx", "edx");
    } else if (!kstrcmp(cmd, "about")) {
        puts("Freedom OS 1.8 - x86-64 teaching kernel (IRQ, paging, tasks, fs, ring 3, disk, GUI, network, TLS)\n");
    } else if (!kstrcmp(cmd, "reboot")) {
        autosync_wait();
        reboot();
    } else if (!kstrcmp(cmd, "halt")) {
        autosync_wait();
        puts("System halted.\n");
        for (;;) __asm__ volatile("cli; hlt");
    } else {
        char a[130]; int bg;
        parse_args(arg, a, &bg);
        int r = launch(word, a, bg, 0);                /* "cat file", "notes a.txt" ... */
        if (r == -1) { puts("Unknown command: "); puts(cmd); puts("\n(try help)\n"); }
        else if (r < 0) puts("Cannot start process\n");
    }
}

void kernel_main(uint32_t magic, struct mbinfo *mbi) {
    if (magic == 0x2BADB002 && (mbi->flags & (1u << 12)) && mbi->fb_type == 1 && mbi->fb_bpp == 32 && mbi->fb_addr_hi < 0x40) {     /* нижче 256 ГБ */
        boot_fb.addr = (uintptr_t)mbi->fb_addr_hi << 32 | mbi->fb_addr_lo; boot_fb.pitch = mbi->fb_pitch;
        boot_fb.w = mbi->fb_width; boot_fb.h = mbi->fb_height;
        boot_fb.bpp = mbi->fb_bpp; boot_fb.type = mbi->fb_type;
        boot_fb_ok = 1;
    }
    clear();
    gdt_init();
    idt_init();
    pic_init();
    pit_init();
    mem_init(magic, mbi);
    sched_init();
    bar_fill(0x1F);
    bar_put(1, "Freedom OS 1.8", 0x1F);
    fs_init();
    __asm__ volatile("sti");
    puts("Freedom OS 1.8 booted. Type help.\n\n");
    storage_init();
    clock_init();                                /* після диска: там лежить вибраний пояс */
    net_init();
    task_create("timesync", timesync_task, 0);
    if (net_if(IF_ETH)) { puts("Network: "); puts(net_if(IF_ETH)->model); puts(" (see help net)\n\n"); }
    if (boot_fb_ok) cmd_gui();                   /* графічний режим від GRUB: стільниця одразу */
    char buf[512];
    size_t len = 0;
    prompt();
    for (;;) {
        char c = getchar();
        if (c == '\n') {
            putc('\n');
            buf[len] = 0;
            run(buf);
            len = 0;
            prompt();
        } else if (c == '\b') {
            if (len > 0) {                       /* видалити цілий символ UTF-8 */
                do { len--; } while (len > 0 && ((uint8_t)buf[len] & 0xC0) == 0x80);
                putc('\b');
            }
        } else if (len < sizeof(buf) - 1 && (uint8_t)c >= 32 && (uint8_t)c != 127) {
            buf[len++] = c;
            putc(c);
        }
    }
}
