#include "ulib.h"
/* ls [каталог]: перегляд каталогу через системний виклик list */
ENTRY {
    const char *dir = *ARGS ? ARGS : ".";
    struct udirent e;
    int count = 0;
    for (int i = 0; sys_list(dir, i, &e) == 0; i++) {
        count++;
        if (e.type == 2) uputs("  <DIR>  ");
        else { uputs("  "); uputd(e.size); uputs(" B  "); }
        uputs(e.name);
        uputs("\n");
    }
    if (!count) uputs("(empty or not a directory)\n");
    sys_exit(0);
}
