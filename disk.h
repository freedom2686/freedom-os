#ifndef DISK_H
#define DISK_H
/* Диски й розділи: hda-hdd - диски ATA, hda1 - перший розділ першого диска. FAT і NTFS підключаються самі до /mnt/hda1.
 * Дії над розділами викликають термінал (disks, part, mkfs) і вікно "Диски" (diskui.c). */
#include "part.h"
#include "vfs.h"

enum { DV_NONE, DV_MOUNTED, DV_FREEDOM, DV_UNKNOWN, DV_BAD };      /* NONE - розширений розділ; BAD - знайома система, але пошкоджена */
struct dview {                                    /* розділ або диск без розділів (num = 0) */
    char name[8];
    int num, state;
    struct blk b;
    struct vol vol;                               /* підключений том (DV_MOUNTED) */
    const char *what;                             /* "FAT32", "NTFS", "Freedom OS", "BitLocker"... або тип із таблиці */
};
struct disk {
    char name[4]; const char *model;
    struct blkdev dev;
    struct blk b;                                 /* увесь диск */
    struct ptable t;
    struct dview v[PART_MAX]; int nv;
    int io_error;
};

int  disk_init(void);                             /* знайти диски й підключити томи; кількість дисків */
struct disk *disk_get(int i);                     /* 0 = більше немає */
struct dview *disk_view(const char *name, struct disk **d);      /* за іменем розділу або диска без розділів; 0 = немає */
struct disk *disk_named(const char *name);

/* Дії. Повертають 0 (disk_add - номер розділу) або помилку: коди PE_* мінус 100, інакше FS_* - текст дає disk_strerror */
int  disk_table(struct disk *d, int kind);        /* нова порожня таблиця: стирає весь диск */
int  disk_add(struct disk *d, int what, uint64_t at, uint64_t mb, const char *name);      /* at - початок вільної ділянки або 0; mb = 0 - уся ділянка */
int  disk_del(struct disk *d, int num);
int  disk_mkfs(struct disk *d, int num, int what, const char *label);        /* PK_FAT32 або PK_FREEDOM; num = 0 - диск без розділів */
int  disk_busy_with(const struct disk *d, int num);      /* 1 = тут лежать файли Freedom OS; num < 0 - будь-де на диску */
const char *disk_strerror(int e);

void disk_lock(int on);                           /* один господар на всі диски; можна брати вкладено */
int  disk_owner(void);                            /* задача, що тримає замок, або -1 */

/* kernel.c: сховище власних файлів Freedom OS */
int  storage_use(const struct blk *b);            /* відформатувати ділянку й зберігати файли тут; 0 = ok */
void storage_release(void);                       /* більше не зберігати: файли лишаються в пам'яті */
int  storage_where(struct blk *b);                /* 1 = зберігаємо, b - де саме */
int  storage_magic(const struct blk *b);          /* 1 = тут том Freedom OS */
#endif
