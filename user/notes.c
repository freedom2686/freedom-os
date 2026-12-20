#include "ulib.h"
/* notes <файл>: рядки з клавіатури дописуються у файл; порожній рядок завершує введення */
ENTRY {
    const char *name = ARGS;
    if (!*name) { uputs("Usage: notes <file>\n"); sys_exit(1); }
    int fd = sys_open(name, 2);
    if (fd < 0) { uputs("notes: cannot open "); uputs(name); uputs("\n"); sys_exit(1); }
    uputs("Type lines to add to "); uputs(name); uputs(". Empty line = save and quit.\n");
    char line[128];
    int total = 0;
    for (;;) {
        uputs("> ");
        int n = ugets(line, sizeof line - 1);
        if (n == 0) break;
        line[n++] = '\n';
        if (sys_fwrite(fd, line, n) < 0) { uputs("notes: write failed\n"); break; }
        total += n;
    }
    sys_close(fd);
    uputs("Saved "); uputd((unsigned)total); uputs(" bytes.\n");
    sys_exit(0);
}
