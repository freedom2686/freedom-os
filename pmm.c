/* Фізичний менеджер пам'яті: один біт на сторінку 4 КБ (1 = зайнято). */
#include "mem.h"

static uint8_t *bm;
static uint32_t total, freec;

static inline int  tst(uintptr_t f) { return bm[f >> 3] & (1u << (f & 7)); }
static inline void set(uintptr_t f) { bm[f >> 3] |= (uint8_t)(1u << (f & 7)); }
static inline void clr(uintptr_t f) { bm[f >> 3] &= (uint8_t)~(1u << (f & 7)); }

void pmm_init(uint8_t *bitmap, uint32_t total_frames) {
    bm = bitmap; total = total_frames; freec = 0;
    for (uint32_t i = 0; i < (total + 7) / 8; i++) bm[i] = 0xFF;
}

void pmm_free_range(uintptr_t start, uintptr_t end) {
    uintptr_t first = (start + FRAME_SIZE - 1) / FRAME_SIZE, last = end / FRAME_SIZE;
    for (uintptr_t f = first; f < last && f < total; f++)
        if (tst(f)) { clr(f); freec++; }
}

void pmm_reserve_range(uintptr_t start, uintptr_t end) {
    uintptr_t first = start / FRAME_SIZE, last = (end + FRAME_SIZE - 1) / FRAME_SIZE;
    for (uintptr_t f = first; f < last && f < total; f++)
        if (!tst(f)) { set(f); freec--; }
}

uintptr_t pmm_alloc(void) {
    for (uint32_t f = 0; f < total; f++)
        if (!tst(f)) { set(f); freec--; return f * FRAME_SIZE; }
    return 0;
}

void pmm_free(uintptr_t addr) {
    uintptr_t f = addr / FRAME_SIZE;
    if (f < total && tst(f)) { clr(f); freec++; }
}

uint32_t pmm_free_count(void) { return freec; }
