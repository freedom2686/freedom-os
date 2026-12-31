#ifndef FS_H
#define FS_H
#include <stdint.h>

#define FS_MAX_NODES 1024
#define FS_NAME_MAX  127                 /* байтів UTF-8: 63 українські літери */
#define FS_PATH_MAX  512
#define FS_MAX_FILE  (64u << 20)
#define FS_FILE 1
#define FS_DIR  2

#define FS_ENOENT    (-1)   /* немає такого файлу чи каталогу */
#define FS_EEXIST    (-2)
#define FS_ENOTDIR   (-3)
#define FS_EISDIR    (-4)
#define FS_ENOSPC    (-5)
#define FS_EINVAL    (-6)
#define FS_ENOTEMPTY (-7)
#define FS_EBUSY     (-8)
#define FS_EPERM     (-9)   /* спроба змінити захищений каталог /bin */
/* далі - лише для розділів дисків (vfs.h) */
#define FS_EIO       (-10)
#define FS_EROFS     (-11)  /* том або файл лише для читання */
#define FS_ENOTSUP   (-12)  /* невідома файлова система; посилання; зашифрований файл */
#define FS_ECORRUPT  (-13)
#define FS_ETOOBIG   (-14)
#define FS_ENOMEM    (-15)
#define FS_EINTR     (-16)  /* перервано людиною */

struct fs_node {
    char name[FS_NAME_MAX + 1];
    uint8_t type;            /* 0 = вільний вузол */
    int parent;
    uint8_t *data;
    uint32_t size, cap;
};

void fs_init(void);
int  fs_resolve(int cwd, const char *path);            /* індекс вузла або помилка (<0) */
int  fs_create(int cwd, const char *path, int type);   /* новий файл/каталог */
int  fs_write(int idx, const void *data, uint32_t n, int append);
int  fs_write_path(int cwd, const char *path, const void *data, uint32_t n, int append);
int  fs_remove(int cwd, const char *path, int cwd_now);
int  fs_copy(int cwd, const char *src, const char *dst);
int  fs_remove_tree(int cwd, const char *path, int cwd_now);   /* видалити файл або каталог разом із вмістом */
int  fs_is_protected(int idx);                         /* 1, якщо вузол - /bin або лежить усередині нього */
void fs_set_privileged(int on);                        /* лише для ядра: вимикає захист (наповнення /bin при старті) */
int  fs_path(int idx, char *buf, int n);               /* абсолютний шлях вузла */
const struct fs_node *fs_get(int idx);                 /* 0, якщо вузол вільний */
const char *fs_strerror(int e);

/* Збереження на диск: лічильник змін + серіалізація всього дерева */
uint32_t fs_generation(void);                          /* зростає після кожної зміни */
uint8_t *fs_snapshot(uint32_t *len, uint32_t align);   /* kmalloc-буфер (кратний align, хвіст нулі) або 0 */
int      fs_restore(const uint8_t *buf, uint32_t len); /* 0 = дерево замінено, <0 = помилка (старе цілe) */
#endif
