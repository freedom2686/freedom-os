#include "ulib.h"
/* Спроба записати в пам'ять ядра. Ядро має вбити процес, а не впасти. */
ENTRY {
    uputs("evil: writing to kernel memory at 0x100000...\n");
    *(volatile unsigned *)0x100000 = 0xDEAD;
    uputs("evil: this line must never print\n");
    sys_exit(0);
}
