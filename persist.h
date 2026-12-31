#ifndef PERSIST_H
#define PERSIST_H
#include <stdint.h>

/* Блоковий пристрій: сектори по 512 байт. Для ядра це ATA-диск, для тестів - масив у пам'яті. */
struct blockdev {
    uint32_t sectors;
    int (*read)(uint32_t lba, uint32_t count, void *buf);          /* 0 = ok */
    int (*write)(uint32_t lba, uint32_t count, const void *buf);
};

/* Розмітка диска: сектори 0 і 1 - суперблоки слотів A і B, далі дані двох слотів.
 * Малий диск (версія 1): слоти по 2 МБ з сектора 16. Більший (версія 2): слоти ділять навпіл усе після старих двох,
 * тож диск версії 1 переходить на нову розмітку при першому записі, а старий знімок до того часу лишається цілим. */
#define PERSIST_SLOT_SECTORS 4096u
#define PERSIST_DATA_START   16u
#define PERSIST_MIN_SECTORS  (PERSIST_DATA_START + 2 * PERSIST_SLOT_SECTORS)
#define PERSIST_BIG_SECTORS  (PERSIST_MIN_SECTORS + 2 * PERSIST_SLOT_SECTORS)      /* від такого розміру - версія 2 */

enum { PST_OK = 0, PST_ENODEV = -1, PST_ENOFMT = -2, PST_EIO = -3, PST_ESIZE = -4, PST_ENOMEM = -5, PST_ETOOBIG = -6 };

int  persist_attach(const struct blockdev *bd);   /* PST_ESIZE, якщо диск замалий */
void persist_detach(void);                        /* забути пристрій: файли далі живуть лише в пам'яті */
int  persist_mount(void);                         /* знайти найновіший справний слот і завантажити файли */
int  persist_format(uint32_t after);              /* ЗНИЩУЄ вміст початку диска і записує поточні файли; номери версій - від after + 1 */
int  persist_sync(void);                          /* записати знімок у неактивний слот, потім "закомітити" */
int  persist_ready(void);                         /* томи підключено, можна зберігати */
uint32_t persist_seq(void);
uint32_t persist_capacity(void);                  /* скільки секторів уміщає один знімок усіх файлів */
const char *persist_strerror(int e);
#endif
