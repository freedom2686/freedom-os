#include "ulib.h"
/* Нескінченний цикл у ring 3: шелл не зависає, бо таймер витісняє процес. Зупинити: kill <id> */
ENTRY {
    volatile unsigned n = 0;
    for (;;) n++;
}
