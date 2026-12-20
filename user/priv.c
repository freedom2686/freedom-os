#include "ulib.h"
/* Спроба виконати привілейовану інструкцію у ring 3 -> General Protection Fault. */
ENTRY {
    uputs("priv: trying privileged instruction (cli)...\n");
    __asm__ volatile("cli");
    uputs("priv: this line must never print\n");
    sys_exit(0);
}
