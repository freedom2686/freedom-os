/* Купа ядра: зв'язаний список блоків, first-fit, поділ і злиття вільних.
 * Ділянок може бути кілька (нижче і вище 4 ГБ): список спільний, але блоки зливаються лише всередині ділянки. */
#include "mem.h"

struct block {
    size_t size, free;
    struct block *next, *prev;
};
#define HDR ((uint32_t)((sizeof(struct block) + 15) & ~(size_t)15))

static struct block *head;
#define REGIONS 8
static struct { uint8_t *start, *end; } reg[REGIONS];
static int nreg;

void heap_init(void *start, size_t size) { head = 0; nreg = 0; heap_add(start, size); }
int heap_add(void *start, size_t size) {             /* нова ділянка йде в кінець: молодша пам'ять (придатна для DMA) роздається першою */
    size &= ~(size_t)15;
    if (nreg == REGIONS || size < 2 * HDR) return -1;
    struct block *b = start, *last = head;
    while (last && last->next) last = last->next;
    b->size = size - HDR; b->free = 1; b->next = 0; b->prev = last;
    if (last) last->next = b; else head = b;
    reg[nreg].start = start; reg[nreg++].end = (uint8_t *)start + size;
    return 0;
}
static int adjacent(const struct block *a, const struct block *b) { return (const uint8_t *)a + HDR + a->size == (const uint8_t *)b; }

static void *kmalloc_nolock(uint32_t n) {
    if (n > 0xFFFFFFF0u) return 0;
    n = (n + 15) & ~15u;
    if (n == 0) n = 16;
    for (struct block *b = head; b; b = b->next) {
        if (!b->free || b->size < n) continue;
        if (b->size >= n + HDR + 16) {              /* поділити блок */
            struct block *nb = (struct block *)((uint8_t *)b + HDR + n);
            nb->size = b->size - n - HDR;
            nb->free = 1;
            nb->next = b->next; nb->prev = b;
            if (b->next) b->next->prev = nb;
            b->next = nb; b->size = n;
        }
        b->free = 0;
        return (uint8_t *)b + HDR;
    }
    return 0;
}

static void kfree_nolock(void *p) {
    if (!p) return;
    uint8_t *bp = (uint8_t *)p;
    int ours = 0;
    for (int i = 0; i < nreg; i++) if (bp >= reg[i].start + HDR && bp < reg[i].end) ours = 1;
    if (!ours) return;                               /* не наш вказівник */
    struct block *b = (struct block *)(bp - HDR);
    if (b->free) return;                             /* подвійне звільнення */
    b->free = 1;
    if (b->next && b->next->free && adjacent(b, b->next)) {             /* злити з наступним */
        b->size += HDR + b->next->size;
        b->next = b->next->next;
        if (b->next) b->next->prev = b;
    }
    if (b->prev && b->prev->free && adjacent(b->prev, b)) {             /* злити з попереднім */
        struct block *pv = b->prev;
        pv->size += HDR + b->size;
        pv->next = b->next;
        if (b->next) b->next->prev = pv;
    }
}

void *kmalloc(uint32_t n) {
    uint32_t f = irq_save();
    void *p = kmalloc_nolock(n);
    irq_restore(f);
    return p;
}

void kfree(void *p) {
    uint32_t f = irq_save();
    kfree_nolock(p);
    irq_restore(f);
}

void heap_get_stats(struct heap_stats *st) {
    st->used_bytes = st->free_bytes = st->blocks = st->free_blocks = st->largest_free = 0;
    for (struct block *b = head; b; b = b->next) {
        st->blocks++;
        if (b->free) {
            st->free_blocks++; st->free_bytes += b->size;
            if (b->size > st->largest_free) st->largest_free = b->size;
        } else st->used_bytes += b->size;
    }
}
