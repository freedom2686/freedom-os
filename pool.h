#ifndef POOL_H
#define POOL_H
/* Пул пам'яті сторінки: багато дрібних об'єктів, які звільняються всі разом (або поодинці - у вільні списки).
 * Вичерпання пам'яті не повертає 0, а стрибає в точку відновлення (trap): розбір і верстка не мусять
 * перевіряти кожне виділення, а все, що встигли виділити, лишається в пулі й звільниться разом із ним. */
#include <stdint.h>
#include <stddef.h>
#if __STDC_HOSTED__
#include <setjmp.h>
typedef jmp_buf trap_t;
#define trap_set(t) setjmp(t)
#define trap_go(t)  longjmp(t, 1)
#else
typedef void *trap_t[5];
#define trap_set(t) __builtin_setjmp(t)
#define trap_go(t)  __builtin_longjmp(t, 1)
#endif

#define POOL_CLASSES 40
struct pblock { struct pblock *next, *prev; size_t size, pad; };
struct pool {
    struct pblock chunks, big;           /* кільцеві списки */
    void *fl[POOL_CLASSES];
    uint8_t *cur; uint32_t left;
    size_t used, limit;                  /* байтів узято з купи ядра / дозволено */
    trap_t *trap;
};
void  pool_init(struct pool *p, size_t limit, trap_t *trap);
void *pool_alloc(struct pool *p, size_t n);              /* обнулена пам'ять, вирівняна на 16; не повертає 0 */
void  pool_free(struct pool *p, void *m, size_t n);      /* n - той самий, що при виділенні */
void  pool_destroy(struct pool *p);
char *pool_strn(struct pool *p, const char *s, size_t n);
#endif
