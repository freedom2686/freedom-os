/* Дворівнева сторінкова адресація x86: каталог (1024) -> таблиці (1024) -> сторінки 4 КБ.
 * Ядро: вся RAM відображена "один до одного" (virt == phys), крім сторінки 0, і лише для ring 0.
 * Процеси: кожен має власний каталог. Записи ядра копіюються в нього (таблиці спільні, але
 * без прапора USER, тож ring 3 до них не дістанеться), а вікно 0x40000000-0x40400000
 * належить лише процесу і має прапор USER. */
#include "mem.h"

#define USER_PDE 256u                 /* 0x40000000 >> 22 */

static uint32_t *pd;
static int enabled;
static uint32_t kern_pdes;

static void zero_page(uint32_t *p) { for (int i = 0; i < 1024; i++) p[i] = 0; }
static void flush(uint32_t virt) {
    if (enabled) __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
}

static int map_in(uint32_t *dir, uint32_t virt, uint32_t phys, uint32_t flags) {
    uint32_t di = virt >> 22, ti = (virt >> 12) & 0x3FF;
    if (!(dir[di] & PAGE_PRESENT)) {                   /* потрібна нова таблиця сторінок */
        uint32_t t = pmm_alloc();
        if (!t) return -1;
        zero_page((uint32_t *)t);
        dir[di] = t | PAGE_PRESENT | PAGE_WRITE | (flags & PAGE_USER);
    } else if (flags & PAGE_USER) {
        dir[di] |= PAGE_USER;
    }
    uint32_t *pt = (uint32_t *)(dir[di] & ~0xFFFu);
    pt[ti] = (phys & ~0xFFFu) | (flags & 7u) | PAGE_PRESENT;
    return 0;
}

int paging_map(uint32_t virt, uint32_t phys, uint32_t flags) {
    int r = map_in(pd, virt, phys, flags);
    if (r == 0) flush(virt);
    return r;
}

void paging_unmap(uint32_t virt) {
    uint32_t di = virt >> 22, ti = (virt >> 12) & 0x3FF;
    if (!(pd[di] & PAGE_PRESENT)) return;
    ((uint32_t *)(pd[di] & ~0xFFFu))[ti] = 0;
    flush(virt);
}

uint32_t paging_translate(uint32_t virt) {
    uint32_t di = virt >> 22, ti = (virt >> 12) & 0x3FF;
    if (!(pd[di] & PAGE_PRESENT)) return PAGE_NONE;
    uint32_t e = ((uint32_t *)(pd[di] & ~0xFFFu))[ti];
    if (!(e & PAGE_PRESENT)) return PAGE_NONE;
    return (e & ~0xFFFu) | (virt & 0xFFFu);
}

uint32_t paging_cr3(void) { return (uint32_t)pd; }

/* ---- адресні простори процесів ---- */
uint32_t paging_new_space(void) {
    uint32_t *d = (uint32_t *)pmm_alloc();
    if (!d) return 0;
    zero_page(d);
    for (uint32_t i = 0; i < 1024; i++)                      /* ядро (RAM, кадровий буфер...) видно в кожному просторі */
        if (i != USER_PDE) d[i] = pd[i];
    return (uint32_t)d;
}

int paging_map_in(uint32_t dir, uint32_t virt, uint32_t phys, uint32_t flags) {
    return map_in((uint32_t *)dir, virt, phys, flags);
}

void paging_destroy_space(uint32_t dir) {
    uint32_t *d = (uint32_t *)dir;
    if (d[USER_PDE] & PAGE_PRESENT) {
        uint32_t *t = (uint32_t *)(d[USER_PDE] & ~0xFFFu);
        for (int i = 0; i < 1024; i++)
            if (t[i] & PAGE_PRESENT) pmm_free(t[i] & ~0xFFFu);
        pmm_free((uint32_t)t);
    }
    pmm_free(dir);
}

void paging_switch(uint32_t dir) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(dir) : "memory");
}

int paging_check_user(uint32_t dir, uint32_t virt, uint32_t len) {
    if (len == 0) return 1;
    uint32_t *d = (uint32_t *)dir;
    uint32_t end = virt + len - 1;
    if (end < virt) return 0;
    for (uint32_t a = virt & ~0xFFFu;; a += FRAME_SIZE) {
        uint32_t de = d[a >> 22];
        if ((de & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER)) return 0;
        uint32_t e = ((uint32_t *)(de & ~0xFFFu))[(a >> 12) & 0x3FF];
        if ((e & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER)) return 0;
        if (a + FRAME_SIZE > end || a + FRAME_SIZE < a) break;
    }
    return 1;
}

void paging_init(uint32_t ram_top) {
    pd = (uint32_t *)pmm_alloc();
    zero_page(pd);
    kern_pdes = (ram_top + 0x3FFFFFu) >> 22;
    for (uint32_t a = FRAME_SIZE; a < ram_top; a += FRAME_SIZE)
        paging_map(a, a, PAGE_WRITE);
    uint32_t cr0;
    __asm__ volatile("mov %0, %%cr3" : : "r"((uint32_t)pd));
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80010000u;                                /* PG + WP */
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0));
    enabled = 1;
}
