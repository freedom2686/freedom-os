#include "ulib.h"
ENTRY {
    uputs("Hello from user mode (ring 3)! pid=");
    uputd((unsigned)sys_getpid());
    uputs("\n");
    sys_exit(0);
}
