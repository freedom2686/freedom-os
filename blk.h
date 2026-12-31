#ifndef BLK_H
#define BLK_H
/* Блоковий пристрій: цілий диск або його ділянка (розділ). Сектори по 512 байт, номери - від початку ділянки.
 * Дрібні читання йдуть через кеш, записи - одразу на диск (кеш лише оновлюється), тож кеш ніколи не новіший за диск.
 * Замків тут немає: у ядрі всі виклики роблять, тримаючи disk_lock (disk.h). */
#include <stdint.h>

struct blkdev {                                               /* сам пристрій: ATA у ядрі, файл або масив у тестах */
    void *u;
    int id;                                                   /* різні пристрої мають різні номери: це ключ кешу */
    uint64_t sectors;
    int (*rd)(void *u, uint64_t lba, uint32_t n, void *buf);         /* 0 = ok */
    int (*wr)(void *u, uint64_t lba, uint32_t n, const void *buf);
    int (*flush)(void *u);                                    /* дані справді на диску; може бути 0 */
};
struct blk { const struct blkdev *d; uint64_t start, count; };

int  blk_read(const struct blk *b, uint64_t lba, uint32_t n, void *buf);        /* 0 = ok, -1 = помилка або поза межами */
int  blk_write(const struct blk *b, uint64_t lba, uint32_t n, const void *buf);
int  blk_flush(const struct blk *b);
int  blk_bytes(const struct blk *b, uint64_t off, void *buf, uint32_t n);       /* читання з довільного байта */
int  blk_put(const struct blk *b, uint64_t off, const void *buf, uint32_t n);   /* запис із довільного байта (через читання секторів) */
int  blk_zero(const struct blk *b, uint64_t lba, uint64_t n);
void blk_forget(int id);                                      /* викинути з кешу все про пристрій */

/* числа молодшим байтом уперед - так їх зберігають MBR, GPT, FAT і NTFS */
static inline uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static inline uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }
static inline void wle16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void wle32(uint8_t *p, uint32_t v) { wle16(p, v); wle16(p + 2, v >> 16); }
static inline void wle64(uint8_t *p, uint64_t v) { wle32(p, (uint32_t)v); wle32(p + 4, (uint32_t)(v >> 32)); }

/* UTF-16 (LE) <-> UTF-8 для імен файлів. Повертають довжину результату або -1, якщо не вмістилось */
int  u16_to_utf8(const uint8_t *s, int n, char *o, int max);          /* n - одиниць UTF-16; o завжди з нулем у кінці */
int  utf8_to_u16(const char *s, uint16_t *o, int max);                /* -1 також для зіпсованого UTF-8 */
uint16_t u16_upper(uint16_t c);                                       /* велика літера: латиниця, кирилиця, грецька */
#endif
