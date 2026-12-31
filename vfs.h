#ifndef VFS_H
#define VFS_H
/* Спільний вхід до всіх файлів: власних у пам'яті (fs.c) і тих, що на розділах дисків (/mnt/hda1/...).
 * Усі шляхи тут абсолютні й нормалізовані (vfs_abs). Помилки - коди FS_* із fs.h. */
#include <stdint.h>
#include "vol.h"

#define VPATH_MAX 1024
#define VFS_MOUNTS 32

struct vstat { uint64_t size; int64_t mtime; uint8_t type, ro, odd; };      /* odd: відкрити не зможемо (посилання, шифрування...) */
struct vent  { const char *name; uint64_t size; int64_t mtime; uint8_t type, ro, odd; };
struct vlist { struct vent *v; uint32_t n, cap; char *names; uint32_t len, room; };
struct vmount { char name[16]; struct vol *vol; int busy; };      /* busy: триває копіювання, том не можна змінювати */

int  vfs_abs(const char *cwd, const char *arg, char *out);        /* out[VPATH_MAX]; 0 або FS_EINVAL */
int  vfs_stat(const char *path, struct vstat *s);
int  vfs_list(const char *path, struct vlist *l);                 /* спершу каталоги, за абеткою; після 0 - vlist_free */
void vlist_free(struct vlist *l);
int  vfs_load(const char *path, uint8_t **data, uint32_t *n, uint32_t max);      /* копія початку файлу (до max байтів) у купі */
int  vfs_save(const char *path, const void *data, uint32_t n, int append);
int  vfs_create(const char *path, int type);
int  vfs_remove(const char *path, int recursive, const char *cwd);      /* cwd: цей каталог і його предків не видаляємо */
/* Скопіювати файл або (recursive) каталог. dst - нове ім'я або наявний каталог. progress: 1 = перервати; може бути 0 */
int  vfs_copy(const char *src, const char *dst, int recursive, int (*progress)(void *u, uint64_t done, uint64_t total), void *u);
int  vfs_space(const char *path, uint64_t *total, uint64_t *avail);      /* лише для розділів */
int  vfs_ro(const char *path);                                    /* 1 = створити тут нічого не можна */
const char *vfs_base(const char *path);                           /* останнє ім'я шляху */
void vfs_parent(char *path);                                      /* шлях -> каталог, у якому він лежить */

/* підключені томи (керує disk.c) */
int  vfs_attach(const char *name, struct vol *v);                 /* v належить тому, хто підключив, до vfs_detach */
int  vfs_detach(const char *name);                                /* FS_EBUSY, якщо десь триває копіювання */
const struct vmount *vfs_mount(int i);                            /* 0 = більше немає */
uint32_t vfs_generation(void);                                    /* зростає після змін на розділах */
extern void (*vfs_lock)(int on);                                  /* замок дисків: брати на час кожного звернення */
#endif
