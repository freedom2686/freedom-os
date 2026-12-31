#ifndef VOL_H
#define VOL_H
/* Що мусить уміти драйвер файлової системи на диску (fat.c, ntfs.c). Користуються цим лише vfs.c і тести;
 * решта системи працює зі шляхами через vfs.h. Помилки - коди FS_* із fs.h. */
#include "blk.h"
#include "fs.h"

struct vnode {                                    /* знайдений файл або каталог; живе, доки каталог не змінили */
    uint64_t size;
    uint64_t id;                                  /* FAT: перший кластер; NTFS: номер запису MFT */
    int64_t mtime;                                /* місцевий час, секунди від 1970; 0 - невідомо */
    uint8_t type, ro, odd;                        /* FS_FILE/FS_DIR; лише читання; odd: посилання чи інше, що ми не відкриємо */
    /* FAT: де лежить запис каталогу і що було до змін (див. commit) */
    uint64_t dir, old; uint32_t ent, nent; uint8_t fresh, touched; uint64_t was;
};
struct vol {
    struct blk b;
    const struct fsops *ops;
    void *p;                                      /* дані драйвера */
    char label[64];
    const char *fs;                               /* "FAT32", "NTFS" ... */
    int ro, unclean;                              /* unclean: минулого разу том не відключили як слід */
};
typedef int (*vlist_cb)(void *u, const char *name, const struct vnode *n);      /* 1 = досить */
struct fsops {
    void (*umount)(struct vol *v);
    void (*root)(struct vol *v, struct vnode *n);
    int  (*list)(struct vol *v, const struct vnode *dir, vlist_cb f, void *u);
    int  (*find)(struct vol *v, const struct vnode *dir, const char *name, struct vnode *out);
    int  (*read)(struct vol *v, struct vnode *n, uint64_t off, void *buf, uint32_t len);      /* скільки прочитано */
    int  (*space)(struct vol *v, uint64_t *total, uint64_t *avail);      /* байтів */
    /* далі - лише для томів із записом, інакше 0 */
    int  (*create)(struct vol *v, const struct vnode *dir, const char *name, int type, struct vnode *out);
    int  (*write)(struct vol *v, struct vnode *n, const void *buf, uint32_t len);      /* дописати в кінець */
    int  (*empty)(struct vol *v, struct vnode *n);      /* почати вміст заново: старий лишається на диску до commit */
    int  (*commit)(struct vol *v, struct vnode *n, int ok);      /* ok: записати розмір у каталог і звільнити старе; інакше - повернути, як було */
    int  (*remove)(struct vol *v, struct vnode *n);      /* каталог має бути порожній */
    int  (*sync)(struct vol *v);                        /* усе на диску, том позначено справним */
};
extern int64_t (*vol_clock)(void);                /* місцевий час для дат файлів; 0 - годинника немає */

int  fat_mount(struct vol *v);                    /* v->b заповнено; 0 = це FAT і том підключено, FS_ENOTSUP - інша файлова система */
int  fat_format(const struct blk *b, const char *label, uint32_t seed);      /* FAT32; до 33 МБ - FAT16 */
int  ntfs_mount(struct vol *v);
#endif
