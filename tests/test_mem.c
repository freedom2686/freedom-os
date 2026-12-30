/* Тест pmm.c і heap.c на хості: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../mem.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

int main(void) {
    /* PMM */
    uint32_t frames = 1024;
    uint8_t *bm = malloc(frames / 8);
    pmm_init(bm, frames);
    CHECK(pmm_free_count() == 0);
    pmm_free_range(0x100000, 0x300000);
    uint32_t base = pmm_free_count();
    CHECK(base == 512);
    uint32_t a = pmm_alloc(), b = pmm_alloc();
    CHECK(a && b && a != b && a % 4096 == 0);
    CHECK(pmm_free_count() == base - 2);
    pmm_free(a); pmm_free(a);                        /* подвійний free безпечний */
    CHECK(pmm_free_count() == base - 1);
    pmm_reserve_range(0x100000, 0x101000);
    pmm_free(b);
    CHECK(pmm_free_count() <= base);
    printf("pmm ok\n");

    /* HEAP */
    uint32_t hs = 1 << 20;
    void *buf = aligned_alloc(16, hs);
    heap_init(buf, hs);
    struct heap_stats s0, s1;
    heap_get_stats(&s0);
    CHECK(s0.blocks == 1 && s0.free_blocks == 1);

    void *x = kmalloc(100), *y = kmalloc(200), *z = kmalloc(300);
    CHECK(x && y && z && (uintptr_t)x % 16 == 0);
    kfree(y); kfree(x); kfree(z);
    heap_get_stats(&s1);
    CHECK(s1.blocks == 1 && s1.free_bytes == s0.free_bytes);   /* повне злиття */
    kfree(x);                                                  /* double free */
    kfree((void *)0x1234);                                     /* чужий вказівник */
    CHECK(kmalloc(hs * 2) == 0);                               /* завелике */

    /* стрес-тест */
    enum { N = 200 };
    void *p[N] = {0}; uint32_t sz[N] = {0};
    srand(42);
    for (int i = 0; i < 20000; i++) {
        int k = rand() % N;
        if (p[k]) {
            for (uint32_t j = 0; j < sz[k]; j++) CHECK(((uint8_t *)p[k])[j] == (uint8_t)k);
            kfree(p[k]); p[k] = 0;
        } else {
            sz[k] = 1 + rand() % 2000;
            p[k] = kmalloc(sz[k]);
            if (p[k]) memset(p[k], k, sz[k]);
        }
    }
    for (int k = 0; k < N; k++) kfree(p[k]);
    heap_get_stats(&s1);
    CHECK(s1.blocks == 1 && s1.free_bytes == s0.free_bytes && s1.used_bytes == 0);
    free(buf); free(bm);
    printf("heap ok (stress 20000 ops)\n");

    /* друга ділянка: роздається після першої, блоки між ділянками не зливаються */
    uint8_t *two = aligned_alloc(16, 2 * hs);
    heap_init(two, hs / 2);
    CHECK(heap_add(two + hs / 2, hs) == 0);                    /* навіть суміжна за адресою - тут злиття безпечне */
    void *q = kmalloc(hs / 4), *w = kmalloc(hs * 3 / 4);
    CHECK(q && w && (uint8_t *)q < two + hs / 2 && (uint8_t *)w >= two + hs / 2);
    kfree(q); kfree(w);
    heap_init(two, hs / 2); CHECK(heap_add(two + hs, hs / 2) == 0);      /* а тут між ними дірка */
    heap_get_stats(&s0); CHECK(s0.blocks == 2);
    void *m[64]; int n = 0;
    while (n < 64 && (m[n] = kmalloc(60000))) memset(m[n++], 7, 60000);
    CHECK(n > 14);
    for (int i = 0; i < n; i += 2) kfree(m[i]);
    for (int i = 1; i < n; i += 2) kfree(m[i]);
    heap_get_stats(&s1); CHECK(s1.blocks == 2 && s1.free_bytes == s0.free_bytes && kmalloc(hs * 3 / 4) == 0);
    kfree(two + hs / 2 + 64);                                  /* вказівник у дірку - чужий */
    free(two);
    printf("heap regions ok\n");
    return 0;
}
