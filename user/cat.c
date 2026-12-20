#include "ulib.h"
/* cat <файл>: читає файл через open/read і виводить на екран */
ENTRY {
    const char *name = ARGS;
    if (!*name) { uputs("Usage: cat <file>\n"); sys_exit(1); }
    int fd = sys_open(name, 0);
    if (fd < 0) { uputs("cat: cannot open "); uputs(name); uputs("\n"); sys_exit(1); }
    char buf[128];
    int n;
    while ((n = sys_read(fd, buf, sizeof buf)) > 0) sys_write(buf, n);
    sys_close(fd);
    sys_exit(0);
}
