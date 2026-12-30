/* Драйвер ATA (IDE), адресація LBA28, первинний канал, пристрій master. Працює опитуванням (без переривань).
 * Дані переносить сам контролер (bus master DMA, шматками до 64 КБ); якщо він цього не вміє - процесор, по слову (PIO). */
#include <stddef.h>
#include "ata.h"
#include "pci.h"
#include "mem.h"
#include "klib.h"

#define ATA_DATA   0x1F0
#define ATA_COUNT  0x1F2
#define ATA_LBA0   0x1F3
#define ATA_LBA1   0x1F4
#define ATA_LBA2   0x1F5
#define ATA_DRIVE  0x1F6
#define ATA_STATUS 0x1F7
#define ATA_CMD    0x1F7
#define ATA_ALT    0x3F6

#define ST_ERR 0x01
#define ST_DRQ 0x08
#define ST_DF  0x20
#define ST_BSY 0x80

#define TIMEOUT 2000000

#define DMA_SECT 128u
static uint16_t bm;                             /* порти bus master (0 - DMA немає): +0 команда, +2 стан, +4 адреса таблиці */
static uint32_t *prd; static uint8_t *bounce;   /* таблиця з одного запису і проміжний буфер нижче 4 ГБ */
static uint32_t total_sectors = 0;
static char model[41];

static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(p)); }
static inline void outl(uint16_t p, uint32_t v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static inline void insw(uint16_t port, void *addr, size_t n) {          /* size_t: rep рахує за всім RCX */
    __asm__ volatile("rep insw" : "+D"(addr), "+c"(n) : "d"(port) : "memory");
}
static inline void outsw(uint16_t port, const void *addr, size_t n) {
    __asm__ volatile("rep outsw" : "+S"(addr), "+c"(n) : "d"(port) : "memory");
}

static void delay400ns(void) { for (int i = 0; i < 4; i++) inb(ATA_ALT); }

static int wait_idle(void) {                    /* чекаємо, поки BSY скинеться */
    for (int i = 0; i < TIMEOUT; i++) if (!(inb(ATA_ALT) & ST_BSY)) return 0;
    return -1;
}
static int wait_drq(void) {                     /* чекаємо готовності передачі даних */
    for (int i = 0; i < TIMEOUT; i++) {
        uint8_t s = inb(ATA_ALT);
        if (s & ST_BSY) continue;
        if (s & (ST_ERR | ST_DF)) return -1;
        if (s & ST_DRQ) return 0;
    }
    return -1;
}

static void setup(uint32_t lba, uint32_t n, uint8_t cmd) {
    outb(ATA_DRIVE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));   /* LBA-режим, master */
    outb(ATA_COUNT, (uint8_t)n);
    outb(ATA_LBA0, (uint8_t)lba);
    outb(ATA_LBA1, (uint8_t)(lba >> 8));
    outb(ATA_LBA2, (uint8_t)(lba >> 16));
    outb(ATA_CMD, cmd);
}

static void dma_init(const uint16_t *id) {
    bm = 0;
    if (!(id[49] & (1u << 8))) return;          /* диск не вміє DMA */
    if (!pci_count()) pci_scan();
    for (int i = 0; i < pci_count(); i++) {
        const struct pci_dev *d = pci_get(i);
        int io;
        if (d->class_id != 0x01 || d->sub != 0x01) continue;
        uint32_t cls = pci_read32(d, 0x08), b = pci_bar(d, 4, &io);
        if (!(cls & 0x8000) || (cls & 0x0100) || !io || !b) continue;      /* потрібен bus master і звичайні порти 0x1F0 */
        if (!bounce && !(bounce = kmalloc(DMA_SECT * 512 * 2 + 32))) return;      /* запас: буфер не може перетинати межу 64 КБ */
        uint8_t *p = (uint8_t *)(((uintptr_t)bounce + DMA_SECT * 512 - 1) & ~(uintptr_t)(DMA_SECT * 512 - 1));
        if ((uintptr_t)p + DMA_SECT * 512 > 0xFFFFFFFFu) return;
        if (!prd && !(prd = kmalloc(16))) return;
        prd[0] = dma(p); prd[1] = 0;
        pci_enable(d);
        bm = (uint16_t)b;
        return;
    }
}
/* Один шматок (n <= DMA_SECT) через контролер; 0 = ok */
static int dma_run(uint32_t lba, uint32_t n, int write) {
    prd[1] = ((n * 512) & 0xFFFF) | 0x80000000u;               /* довжина (0 = 64 КБ) і ознака останнього запису */
    outb(bm, 0);
    outl((uint16_t)(bm + 4), dma(prd));
    outb((uint16_t)(bm + 2), (uint8_t)(inb((uint16_t)(bm + 2)) | 6));      /* скинути помилку й переривання */
    outb(bm, write ? 0 : 8);
    setup(lba, n, write ? 0xCA : 0xC8);
    outb(bm, write ? 1 : 9);
    int r = -1;
    for (int i = 0; i < TIMEOUT; i++) {
        uint8_t s = inb((uint16_t)(bm + 2));
        if (s & 2) break;
        if (!(s & 1) || (s & 4)) { if (!wait_idle() && !(inb(ATA_ALT) & (ST_ERR | ST_DF | ST_DRQ))) r = 0; break; }
    }
    outb(bm, 0);
    outb((uint16_t)(bm + 2), (uint8_t)(inb((uint16_t)(bm + 2)) | 6));
    return r;
}
static uint8_t *dma_buf(void) { return (uint8_t *)(uintptr_t)prd[0]; }
static void dma_off(void) {                     /* контролер підвів: скинути канал і далі працювати через PIO */
    bm = 0;
    outb(ATA_ALT, 0x06); delay400ns(); outb(ATA_ALT, 0x02); delay400ns();
    wait_idle();
}

int ata_init(void) {
    outb(ATA_ALT, 0x02);                         /* nIEN: переривання диска вимкнено, працюємо опитуванням */
    outb(ATA_DRIVE, 0xA0);
    delay400ns();
    if (inb(ATA_STATUS) == 0xFF) return 0;       /* шина "плаває": пристроїв немає */
    outb(ATA_COUNT, 0); outb(ATA_LBA0, 0); outb(ATA_LBA1, 0); outb(ATA_LBA2, 0);
    outb(ATA_CMD, 0xEC);                         /* IDENTIFY */
    if (inb(ATA_STATUS) == 0) return 0;
    if (wait_idle() != 0) return 0;
    if (inb(ATA_LBA1) || inb(ATA_LBA2)) return 0;   /* ATAPI/SATA-сигнатура: це не простий ATA */
    if (wait_drq() != 0) return 0;
    uint16_t id[256];
    insw(ATA_DATA, id, 256);
    if (!(id[49] & (1u << 9))) return 0;         /* без LBA не підтримуємо */
    total_sectors = (uint32_t)id[60] | ((uint32_t)id[61] << 16);
    for (int i = 0; i < 20; i++) {               /* рядок моделі: слова 27..46, байти переставлені */
        model[2 * i] = (char)(id[27 + i] >> 8);
        model[2 * i + 1] = (char)(id[27 + i] & 0xFF);
    }
    model[40] = 0;
    dma_init(id);
    for (int i = 39; i >= 0 && model[i] == ' '; i--) model[i] = 0;
    return total_sectors != 0;
}

uint32_t ata_sectors(void) { return total_sectors; }
const char *ata_model(void) { return model; }
int ata_dma(void) { return bm != 0; }

int ata_read(uint32_t lba, uint32_t count, void *buf) {
    if (!total_sectors || lba + count > total_sectors || lba + count < lba) return -1;
    uint8_t *p = buf;
    while (count) {
        uint32_t n = count > 128 ? 128 : count;
        if (wait_idle() != 0) return -1;
        if (bm) {
            if (dma_run(lba, n, 0)) { dma_off(); continue; }
            memcpy(p, dma_buf(), n * 512);
            p += n * 512; lba += n; count -= n;
            continue;
        }
        setup(lba, n, 0x20);                     /* READ SECTORS */
        for (uint32_t i = 0; i < n; i++) {
            if (wait_drq() != 0) return -1;
            insw(ATA_DATA, p, 256);
            p += 512;
        }
        lba += n; count -= n;
    }
    return 0;
}

int ata_write(uint32_t lba, uint32_t count, const void *buf) {
    if (!total_sectors || lba + count > total_sectors || lba + count < lba) return -1;
    const uint8_t *p = buf;
    while (count) {
        uint32_t n = count > 128 ? 128 : count;
        if (wait_idle() != 0) return -1;
        if (bm) {
            memcpy(dma_buf(), p, n * 512);
            if (dma_run(lba, n, 1)) { dma_off(); continue; }
            p += n * 512; lba += n; count -= n;
            continue;
        }
        setup(lba, n, 0x30);                     /* WRITE SECTORS */
        for (uint32_t i = 0; i < n; i++) {
            if (wait_drq() != 0) return -1;
            outsw(ATA_DATA, p, 256);
            p += 512;
        }
        lba += n; count -= n;
        if (wait_idle() != 0) return -1;
    }
    outb(ATA_CMD, 0xE7);                         /* FLUSH CACHE: дані справді на диску */
    return wait_idle();
}
