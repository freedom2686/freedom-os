#ifndef ATA_H
#define ATA_H
#include <stdint.h>
int         ata_init(void);                                   /* 1 = знайдено диск (первинний IDE, master) */
uint32_t    ata_sectors(void);
const char *ata_model(void);
int         ata_dma(void);                                    /* 1 = дані переносить контролер, 0 = процесор (повільно) */
int         ata_read(uint32_t lba, uint32_t count, void *buf);          /* 0 = ok */
int         ata_write(uint32_t lba, uint32_t count, const void *buf);
#endif
