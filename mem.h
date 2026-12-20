#ifndef MEM_H
#define MEM_H
#include <stdint.h>
#include <stddef.h>

#define FRAME_SIZE 4096u

/* Захист критичних секцій на одному ядрі: вимкнути IRQ і потім відновити. */
#ifdef __i386__
static inline uint32_t irq_save(void) {
    uint32_t f;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(f) : : "memory");
    return f;
}
static inline void irq_restore(uint32_t f) {
    if (f & 0x200) __asm__ volatile("sti" : : : "memory");
}
#else
static inline uint32_t irq_save(void) { return 0; }
static inline void irq_restore(uint32_t f) { (void)f; }
#endif

/* --- менеджер фізичних сторінок (bitmap) --- */
void     pmm_init(uint8_t *bitmap, uint32_t total_frames); /* спершу все "зайнято" */
void     pmm_free_range(uint32_t start, uint32_t end);     /* позначити вільним */
void     pmm_reserve_range(uint32_t start, uint32_t end);  /* позначити зайнятим */
uint32_t pmm_alloc(void);                                  /* адреса сторінки, 0 = немає */
void     pmm_free(uint32_t addr);
uint32_t pmm_free_count(void);

/* --- купа ядра: kmalloc / kfree --- */
struct heap_stats {
    uint32_t used_bytes, free_bytes, blocks, free_blocks, largest_free;
};
void  heap_init(void *start, uint32_t size);
void *kmalloc(uint32_t n);
void  kfree(void *p);
void  heap_get_stats(struct heap_stats *st);

/* --- сторінкова адресація (paging, 4 КБ сторінки) --- */
#define PAGE_PRESENT 1u
#define PAGE_WRITE   2u
#define PAGE_USER    4u
#define PAGE_NONE    0xFFFFFFFFu
void     paging_init(uint32_t ram_top);                 /* identity-map + увімкнення */
int      paging_map(uint32_t virt, uint32_t phys, uint32_t flags); /* 0 = ok */
void     paging_unmap(uint32_t virt);
uint32_t paging_translate(uint32_t virt);               /* фізична адреса або PAGE_NONE */
uint32_t paging_cr3(void);

/* --- адресні простори процесів (режим користувача) --- */
uint32_t paging_new_space(void);                        /* новий каталог сторінок (фіз. адреса) */
int      paging_map_in(uint32_t dir, uint32_t virt, uint32_t phys, uint32_t flags);
void     paging_destroy_space(uint32_t dir);            /* звільнити сторінки користувача + каталог */
void     paging_switch(uint32_t dir);                   /* завантажити CR3 */
int      paging_check_user(uint32_t dir, uint32_t virt, uint32_t len); /* 1 = уся ділянка доступна ring 3 */
#endif
