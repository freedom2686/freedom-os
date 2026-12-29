/* Пул пам'яті сторінки (див. pool.h). Дрібні розміри - класами по 16 байт, до 32 КБ - степенями двійки,
 * більші - окремими блоками купи. */
#include "pool.h"
#include "mem.h"
#include "klib.h"

#define CHUNK 65536u

static int class_of(size_t n, size_t *sz) {            /* -1 = завелике для класів */
    if (n <= 512) { int c = n ? (int)((n + 15) / 16) : 1; *sz = (size_t)c * 16; return c; }
    size_t s = 1024;
    for (int c = 33; c < 39; c++, s *= 2) if (n <= s) { *sz = s; return c; }
    return -1;
}
static void link_in(struct pblock *head, struct pblock *b) { b->next = head->next; b->prev = head; head->next->prev = b; head->next = b; }

static struct pblock *grab(struct pool *p, size_t n) {
    struct pblock *b = 0;
    if (n < 0x7FFFFFFF && p->used + n <= p->limit) b = kmalloc((uint32_t)n);
    if (!b) trap_go(*p->trap);
    b->size = n; p->used += n;
    return b;
}

void pool_init(struct pool *p, size_t limit, trap_t *trap) {
    memset(p, 0, sizeof *p);
    p->chunks.next = p->chunks.prev = &p->chunks;
    p->big.next = p->big.prev = &p->big;
    p->limit = limit; p->trap = trap;
}
void *pool_alloc(struct pool *p, size_t n) {
    size_t sz;
    int c = class_of(n, &sz);
    if (c < 0) {
        struct pblock *b = grab(p, n + sizeof *b);
        link_in(&p->big, b);
        return memset(b + 1, 0, n);
    }
    void *m = p->fl[c];
    if (m) p->fl[c] = *(void **)m;
    else {
        if (p->left < sz) {                            /* хвіст старого шматка просто губиться */
            struct pblock *b = grab(p, CHUNK);
            link_in(&p->chunks, b);
            p->cur = (uint8_t *)(b + 1); p->left = CHUNK - (uint32_t)sizeof *b;
        }
        m = p->cur; p->cur += sz; p->left -= (uint32_t)sz;
    }
    return memset(m, 0, sz);
}
void pool_free(struct pool *p, void *m, size_t n) {
    size_t sz;
    if (!m) return;
    int c = class_of(n, &sz);
    if (c < 0) {
        struct pblock *b = (struct pblock *)m - 1;
        b->next->prev = b->prev; b->prev->next = b->next;
        p->used -= b->size;
        kfree(b);
        return;
    }
    *(void **)m = p->fl[c]; p->fl[c] = m;
}
static void drop(struct pblock *head) {
    for (struct pblock *b = head->next, *n; b && b != head; b = n) { n = b->next; kfree(b); }
}
void pool_destroy(struct pool *p) {
    drop(&p->chunks); drop(&p->big);
    pool_init(p, p->limit, p->trap);
}
char *pool_strn(struct pool *p, const char *s, size_t n) {
    char *d = pool_alloc(p, n + 1);
    memcpy(d, s, n);
    return d;
}
