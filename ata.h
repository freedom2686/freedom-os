#ifndef ATA_H
#define ATA_H
#include <stdint.h>
#define ATA_DRIVES 4                                          /* 0, 1 - первинний канал (master, slave), 2, 3 - вторинний */
int         ata_init(void);                                   /* скільки дисків знайдено */
uint64_t    ata_sectors(int d);                               /* 0 = диска немає */
const char *ata_model(int d);
int         ata_dma(int d);                                   /* 1 = дані переносить контролер, 0 = процесор (повільно) */
int         ata_read(int d, uint64_t lba, uint32_t count, void *buf);          /* 0 = ok */
int         ata_write(int d, uint64_t lba, uint32_t count, const void *buf);
int         ata_flush(int d);                                 /* після цього записане переживе вимкнення */
#endif
