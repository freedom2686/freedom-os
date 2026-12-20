#include "ulib.h"
ENTRY {
    int pid = sys_getpid();
    for (int i = 1; i <= 5; i++) {
        uputs("[count pid="); uputd((unsigned)pid); uputs("] tick "); uputd((unsigned)i); uputs("\n");
        sys_sleep(100);                      /* 1 секунда */
    }
    uputs("[count] done\n");
    sys_exit(0);
}
