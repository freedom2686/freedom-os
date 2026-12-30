#ifndef MEM_H
#define MEM_H
#include <stdint.h>
#include <stddef.h>

#define FRAME_SIZE ((uintptr_t)4096)    /* тип адреси: інакше ~(FRAME_SIZE - 1) обрізав би старші 32 біти */

/* Захист критичних секцій на одному ядрі: вимкнути IRQ і потім відновити. */
#if !__STDC_HOSTED__                        /* ядро (-ffreestanding); у тестах на хості cli заборонена */
static inline uint32_t irq_save(void) {
    uint64_t f;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(f) : : "memory");
    return (uint32_t)f;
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
void     pmm_free_range(uintptr_t start, uintptr_t end);   /* позначити вільним */
void     pmm_reserve_range(uintptr_t start, uintptr_t end); /* позначити зайнятим */
uintptr_t pmm_alloc(void);                                 /* адреса сторінки, 0 = немає */
void     pmm_free(uintptr_t addr);
uint32_t pmm_free_count(void);

/* --- купа ядра: kmalloc / kfree --- */
struct heap_stats {
    size_t used_bytes, free_bytes, blocks, free_blocks, largest_free;
};
void  heap_init(void *start, size_t size);
int   heap_add(void *start, size_t size);              /* ще одна ділянка пам'яті, не суміжна з першою; 0 = ok */
void *kmalloc(uint32_t n);
void  kfree(void *p);
void  heap_get_stats(struct heap_stats *st);

/* Адреса для DMA: карти знають лише фізичні 32-бітні. Купа ядра відображена virt == phys;
 * драйвери беруть буфери при старті, коли купа ще роздає пам'ять нижче 4 ГБ. */
static inline uint32_t dma(const volatile void *p) { return (uint32_t)(uintptr_t)p; }

/* --- сторінкова адресація (paging, 4 КБ сторінки) --- */
#define PAGE_PRESENT 1u
#define PAGE_WRITE   2u
#define PAGE_USER    4u
#define PAGE_NONE    (~(uintptr_t)0)
void      paging_init(uintptr_t ram_top);                /* identity-map RAM і перехід на власні таблиці */
int       paging_map_big(uintptr_t start, uintptr_t end); /* identity-map сторінками 2 МБ (межі кратні 2 МБ); 0 = ok */
int       paging_map(uintptr_t virt, uintptr_t phys, uint32_t flags); /* 0 = ok */
void      paging_unmap(uintptr_t virt);
uintptr_t paging_translate(uintptr_t virt);              /* фізична адреса або PAGE_NONE */
uintptr_t paging_cr3(void);

/* --- адресні простори процесів (режим користувача) --- */
uintptr_t paging_new_space(void);                        /* нова PML4 (фіз. адреса) */
int       paging_map_in(uintptr_t dir, uintptr_t virt, uintptr_t phys, uint32_t flags);
void      paging_destroy_space(uintptr_t dir);           /* звільнити сторінки користувача + таблиці */
void      paging_switch(uintptr_t dir);                  /* завантажити CR3 */
int       paging_check_user(uintptr_t dir, uintptr_t virt, uintptr_t len); /* 1 = уся ділянка доступна ring 3 */
#endif
