/* Мінімальна бібліотека для програм Freedom OS у режимі користувача (ring 3).
 * Системні виклики: int 0x80, номер в RAX, аргументи в RDI, RSI, RDX, результат в RAX. */
#ifndef ULIB_H
#define ULIB_H
#define SYS_WRITE  1
#define SYS_EXIT   2
#define SYS_SLEEP  3
#define SYS_GETPID 4
#define SYS_YIELD  5
#define SYS_TICKS  6
#define SYS_GETC   7     /* блокуюче читання клавіші */
#define SYS_OPEN   8     /* open(path, режим): 0 читання, 1 запис (з очищенням), 2 дописування */
#define SYS_READ   9
#define SYS_FWRITE 10
#define SYS_CLOSE  11
#define SYS_LIST   12    /* list(каталог, індекс, struct udirent *) */

static inline int sys3(long n, long a, long b, long c) {
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "memory");
    return (int)r;
}
static inline int  sys_write(const char *s, int n) { return sys3(SYS_WRITE, (long)s, n, 0); }
static inline void sys_exit(int code)              { sys3(SYS_EXIT, code, 0, 0); for (;;) { } }
static inline void sys_sleep(int ticks)            { sys3(SYS_SLEEP, ticks, 0, 0); }
static inline int  sys_getpid(void)                { return sys3(SYS_GETPID, 0, 0, 0); }
static inline void sys_yield(void)                 { sys3(SYS_YIELD, 0, 0, 0); }
static inline int  sys_ticks(void)                 { return sys3(SYS_TICKS, 0, 0, 0); }

static inline int  sys_getc(void)                  { return sys3(SYS_GETC, 0, 0, 0); }
static inline int  sys_open(const char *p, int m)  { return sys3(SYS_OPEN, (long)p, m, 0); }
static inline int  sys_read(int fd, void *b, int n){ return sys3(SYS_READ, fd, (long)b, n); }
static inline int  sys_fwrite(int fd, const void *b, int n) { return sys3(SYS_FWRITE, fd, (long)b, n); }
static inline int  sys_close(int fd)               { return sys3(SYS_CLOSE, fd, 0, 0); }
struct udirent { char name[28]; unsigned size; unsigned type; };   /* type: 1 файл, 2 каталог */
static inline int  sys_list(const char *p, int i, struct udirent *e) { return sys3(SYS_LIST, (long)p, i, (long)e); }

static inline int ustrlen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static inline void uputs(const char *s) { sys_write(s, ustrlen(s)); }
static inline void uputd(unsigned v) {
    char b[12]; int i = 11; b[i] = 0;
    if (!v) b[--i] = '0';
    while (v) { b[--i] = (char)('0' + v % 10); v /= 10; }
    uputs(b + i);
}
/* Рядок аргументів, який шелл кладе на вершину стека (run cat file.txt -> "file.txt") */
#define ARGS ((const char *)0x80003FFF00)

/* Читання рядка з клавіатури з ехом і Backspace; повертає довжину */
static inline int ugets(char *buf, int max) {
    int n = 0;
    for (;;) {
        char c = (char)sys_getc();
        if (c == '\n') { sys_write("\n", 1); buf[n] = 0; return n; }
        if (c == '\b') { if (n > 0) { n--; sys_write("\b", 1); } continue; }
        if (c >= 32 && n < max - 1) { buf[n++] = c; sys_write(&c, 1); }
    }
}
/* Точка входу: лінкер ставить її першою за адресою 0x8000000000 */
#define ENTRY __attribute__((section(".text.start"))) void _start(void)
#endif
