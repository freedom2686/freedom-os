#ifndef PART_H
#define PART_H
/* Таблиці розділів MBR (разом із логічними розділами) і GPT: читання, створення, зміна.
 * GPT перевіряємо за CRC32; якщо головна копія зіпсована, беремо запасну з кінця диска, а перший же запис відновлює обидві. */
#include "blk.h"

enum { PT_EMPTY, PT_MBR, PT_GPT };
enum { PE_OK = 0, PE_IO = -1, PE_FULL = -2, PE_NOSPACE = -3, PE_INVAL = -4, PE_NOENT = -5, PE_TOOBIG = -6, PE_BUSY = -7, PE_NOMEM = -8, PE_NOTABLE = -9 };
enum { PK_FAT32, PK_NTFS, PK_FREEDOM, PK_LINUX, PK_EFI, PK_KINDS };      /* призначення нового розділу */

#define PART_MAX   64
#define PART_ALIGN 2048u                                      /* нові розділи - на межі 1 МБ */
struct part {
    int num;                                                  /* номер: у MBR 1-4 основні, від 5 логічні; у GPT - запис у таблиці */
    uint64_t start, count;
    uint8_t type, boot, container;                            /* MBR: тип, прапорець завантаження; container - розширений розділ */
    uint8_t guid[16];                                         /* GPT: тип розділу */
    char name[112];                                           /* GPT: ім'я */
};
struct ptable {
    int kind, n, damaged;                                     /* damaged: 1 - головна копія GPT зіпсована, 2 - запасна */
    struct part p[PART_MAX];                                  /* за зростанням початку */
    uint64_t first, last;                                     /* сектори, доступні розділам (включно) */
};

int  part_scan(const struct blk *disk, struct ptable *t);     /* PE_OK або PE_IO; таблиці немає - kind = PT_EMPTY */
int  part_new(const struct blk *disk, int kind, uint32_t seed);      /* порожня таблиця замість старої. seed - випадкове число */
/* Додати розділ на count секторів (0 - уся ділянка) у вільну ділянку, що починається з at (0 - обрати самому). Номер або помилка */
int  part_add(const struct blk *disk, int what, uint64_t at, uint64_t count, const char *name, uint32_t seed);
int  part_del(const struct blk *disk, int num);
int  part_retype(const struct blk *disk, int num, int what);  /* позначити, що тепер у розділі */
int  part_gap(const struct ptable *t, int i, uint64_t *start, uint64_t *count);      /* i-та вільна ділянка від 1 МБ; 0 = більше немає */
const char *part_type_name(const struct ptable *t, const struct part *p);
const char *part_strerror(int e);
#endif
