#ifndef PERSIST_H
#define PERSIST_H
#include <stdint.h>

/* Блоковий пристрій: сектори по 512 байт. Для ядра це ATA-диск, для тестів - масив у пам'яті. */
struct blockdev {
    uint32_t sectors;
    int (*read)(uint32_t lba, uint32_t count, void *buf);          /* 0 = ok */
    int (*write)(uint32_t lba, uint32_t count, const void *buf);
};

/* Розмітка диска: сектори 0 і 1 - суперблоки слотів A і B, далі дані двох слотів по 2 МБ. */
#define PERSIST_SLOT_SECTORS 4096u
#define PERSIST_DATA_START   16u
#define PERSIST_MIN_SECTORS  (PERSIST_DATA_START + 2 * PERSIST_SLOT_SECTORS)

enum { PST_OK = 0, PST_ENODEV = -1, PST_ENOFMT = -2, PST_EIO = -3, PST_ESIZE = -4, PST_ENOMEM = -5, PST_ETOOBIG = -6 };

int  persist_attach(const struct blockdev *bd);   /* PST_ESIZE, якщо диск замалий */
int  persist_mount(void);                         /* знайти найновіший справний слот і завантажити файли */
int  persist_format(void);                        /* ЗНИЩУЄ вміст початку диска і записує поточні файли */
int  persist_sync(void);                          /* записати знімок у неактивний слот, потім "закомітити" */
int  persist_ready(void);                         /* томи підключено, можна зберігати */
uint32_t persist_seq(void);
const char *persist_strerror(int e);
#endif
