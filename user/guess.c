#include "ulib.h"
/* Гра "вгадай число" - інтерактивна програма: читає клавіатуру через getc */
static unsigned parse(const char *s) {
    unsigned v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (unsigned)(*s++ - '0');
    return v;
}
ENTRY {
    unsigned seed = (unsigned)sys_ticks();
    unsigned target = 1 + ((seed * 1103515245u + 12345u) >> 16) % 100;
    uputs("I picked a number from 1 to 100. Guess it! (Ctrl+C to quit)\n");
    char line[16];
    for (unsigned tries = 1;; tries++) {
        uputs("guess> ");
        ugets(line, sizeof line);
        unsigned g = parse(line);
        if (g == target) {
            uputs("Correct! Tries: "); uputd(tries); uputs("\n");
            sys_exit(0);
        }
        uputs(g < target ? "Higher.\n" : "Lower.\n");
    }
}
