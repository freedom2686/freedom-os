/* Чотирирівнева сторінкова адресація x86-64: PML4 -> PDPT -> PD -> PT (по 512 записів), сторінки 4 КБ.
 * Ядро: вся RAM відображена "один до одного" (virt == phys), крім сторінки 0, і лише для ring 0.
 * Усе це разом із MMIO лежить у першому записі PML4 (0 - 512 ГБ).
 * Процеси: кожен має власну PML4. Записи ядра копіюються в неї (нижчі таблиці спільні, але
 * без прапора USER, тож ring 3 до них не дістанеться), а другий запис PML4 (з USER_BASE, 512 ГБ)
 * належить лише процесу і має прапор USER. */
#include "mem.h"

#define ENTRIES   512
#define USER_SLOT 1                   /* USER_BASE >> 39 */
#define ADDR_MASK 0x000FFFFFFFFFF000ull
#define PAGE_BIG  0x80u                /* запис PD: сторінка 2 МБ, таблиці PT немає */
#define BIG_SIZE  ((uintptr_t)2 << 20)

typedef uint64_t pte_t;

static pte_t *pml4;
static int enabled;

static void zero_page(pte_t *p) { for (int i = 0; i < ENTRIES; i++) p[i] = 0; }
static void flush(uintptr_t virt) {
    if (enabled) __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
}
static pte_t *table_of(pte_t e) { return (pte_t *)(uintptr_t)(e & ADDR_MASK); }
static unsigned index_of(uintptr_t virt, int level) { return (unsigned)(virt >> (12 + 9 * level)) & (ENTRIES - 1); }

/* Запис найнижчої таблиці для virt або 0, якщо якоїсь із таблиць немає.
 * need - прапори, які мусить мати кожен проміжний запис. */
static pte_t *walk(pte_t *root, uintptr_t virt, pte_t need) {
    pte_t *t = root;
    need |= PAGE_PRESENT;
    for (int level = 3; level > 0; level--) {
        pte_t e = t[index_of(virt, level)];
        if ((e & need) != need || (e & PAGE_BIG)) return 0;
        t = table_of(e);
    }
    return &t[index_of(virt, 0)];
}

static int map_in(pte_t *root, uintptr_t virt, uintptr_t phys, uint32_t flags) {
    pte_t *t = root;
    for (int level = 3; level > 0; level--) {
        pte_t *e = &t[index_of(virt, level)];
        if (!(*e & PAGE_PRESENT)) {                    /* потрібна нова таблиця */
            uintptr_t n = pmm_alloc();
            if (!n) return -1;
            zero_page((pte_t *)n);
            *e = n | PAGE_PRESENT | PAGE_WRITE;
        }
        *e |= flags & PAGE_USER;
        t = table_of(*e);
    }
    t[index_of(virt, 0)] = (phys & ADDR_MASK) | (flags & 7u) | PAGE_PRESENT;
    return 0;
}

int paging_map(uintptr_t virt, uintptr_t phys, uint32_t flags) {
    int r = map_in(pml4, virt, phys, flags);
    if (r == 0) flush(virt);
    return r;
}

void paging_unmap(uintptr_t virt) {
    pte_t *e = walk(pml4, virt, 0);
    if (!e) return;
    *e = 0;
    flush(virt);
}

uintptr_t paging_translate(uintptr_t virt) {
    pte_t *e = walk(pml4, virt, 0);
    if (!e || !(*e & PAGE_PRESENT)) return PAGE_NONE;
    return (uintptr_t)(*e & ADDR_MASK) | (virt & (FRAME_SIZE - 1));
}

/* Пам'ять вище 4 ГБ: сторінки по 2 МБ, інакше таблиці з'їли б чимало молодшої пам'яті. Її має лише купа ядра. */
int paging_map_big(uintptr_t start, uintptr_t end) {
    for (uintptr_t a = start; a < end; a += BIG_SIZE) {
        pte_t *t = pml4;
        for (int level = 3; level > 1; level--) {
            pte_t *e = &t[index_of(a, level)];
            if (!(*e & PAGE_PRESENT)) {
                uintptr_t n = pmm_alloc();
                if (!n) return -1;
                zero_page((pte_t *)n);
                *e = n | PAGE_PRESENT | PAGE_WRITE;
            }
            t = table_of(*e);
        }
        t[index_of(a, 1)] = a | PAGE_PRESENT | PAGE_WRITE | PAGE_BIG;
        flush(a);
    }
    return 0;
}

uintptr_t paging_cr3(void) { return (uintptr_t)pml4; }

/* ---- адресні простори процесів ---- */
uintptr_t paging_new_space(void) {
    pte_t *d = (pte_t *)pmm_alloc();
    if (!d) return 0;
    for (int i = 0; i < ENTRIES; i++)                        /* ядро (RAM, кадровий буфер...) видно в кожному просторі */
        d[i] = i == USER_SLOT ? 0 : pml4[i];
    return (uintptr_t)d;
}

int paging_map_in(uintptr_t dir, uintptr_t virt, uintptr_t phys, uint32_t flags) {
    return map_in((pte_t *)dir, virt, phys, flags);
}

/* звільнити все, на що вказує запис: сторінку (level 0) або таблицю разом із вмістом */
static void free_entry(pte_t e, int level) {
    if (!(e & PAGE_PRESENT)) return;
    if (level > 0)
        for (int i = 0; i < ENTRIES; i++) free_entry(table_of(e)[i], level - 1);
    pmm_free((uintptr_t)(e & ADDR_MASK));
}

void paging_destroy_space(uintptr_t dir) {
    free_entry(((pte_t *)dir)[USER_SLOT], 3);
    pmm_free(dir);
}

void paging_switch(uintptr_t dir) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(dir) : "memory");
}

int paging_check_user(uintptr_t dir, uintptr_t virt, uintptr_t len) {
    if (len == 0) return 1;
    uintptr_t end = virt + len - 1;
    if (end < virt) return 0;
    for (uintptr_t a = virt & ~(FRAME_SIZE - 1);; a += FRAME_SIZE) {
        pte_t *e = walk((pte_t *)dir, a, PAGE_USER);
        if (!e || (*e & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER)) return 0;
        if (a + FRAME_SIZE > end || a + FRAME_SIZE < a) break;
    }
    return 1;
}

/* Сторінки вже ввімкнув boot.s (тимчасові таблиці на 4 ГБ); тут переходимо на власні. */
void paging_init(uintptr_t ram_top) {
    pml4 = (pte_t *)pmm_alloc();
    zero_page(pml4);
    for (uintptr_t a = FRAME_SIZE; a < ram_top; a += FRAME_SIZE)
        paging_map(a, a, PAGE_WRITE);
    paging_switch((uintptr_t)pml4);
    enabled = 1;
}
