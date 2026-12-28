#include "ulib.h"
/* Передає ядру неправильні вказівники в системних викликах. Ядро має відмовити, а не впасти. */
static void check(const char *what, int r) {
    uputs(what);
    uputs(r == -1 ? "rejected (ok)\n" : "ACCEPTED (BUG!)\n");
}
ENTRY {
    int fd = sys_open("/readme.txt", 0);
    check("write from kernel memory : ", sys_write((const char *)0x100000, 64));
    check("write past user window   : ", sys_write((const char *)0x80003FFFF0, 64));
    check("open() with kernel path  : ", sys_open((const char *)0x100000, 0));
    check("read() into kernel memory: ", sys_read(fd, (void *)0x100000, 16));
    check("read() unmapped address  : ", sys_read(fd, (void *)0x8000200000, 16));
    check("non-canonical address    : ", sys_write((const char *)0x8000000000000000, 16));
    check("pointer above 4 GB       : ", sys_write((const char *)(0x100000000 + 0x100000), 16));
    check("length that wraps around : ", sys3(SYS_WRITE, (long)ARGS, -1, 0));
    check("bad file descriptor      : ", sys_read(7, (void *)ARGS, 4));
    uputs("kernel survived\n");
    sys_exit(0);
}
