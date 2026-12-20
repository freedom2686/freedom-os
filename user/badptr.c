#include "ulib.h"
/* Передає ядру неправильні вказівники в системних викликах. Ядро має відмовити, а не впасти. */
static void check(const char *what, int r) {
    uputs(what);
    uputs(r == -1 ? "rejected (ok)\n" : "ACCEPTED (BUG!)\n");
}
ENTRY {
    int fd = sys_open("/readme.txt", 0);
    check("write from kernel memory : ", sys_write((const char *)0x100000, 64));
    check("write past user window   : ", sys_write((const char *)0x403FFFF0, 64));
    check("open() with kernel path  : ", sys_open((const char *)0x100000, 0));
    check("read() into kernel memory: ", sys_read(fd, (void *)0x100000, 16));
    check("read() unmapped address  : ", sys_read(fd, (void *)0x40200000, 16));
    check("bad file descriptor      : ", sys_read(7, (void *)ARGS, 4));
    uputs("kernel survived\n");
    sys_exit(0);
}
