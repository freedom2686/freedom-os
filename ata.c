/* Драйвер ATA (IDE): два канали по два диски, адресація LBA28 і LBA48. Працює опитуванням (без переривань).
 * Дані переносить сам контролер (bus master DMA, шматками до 64 КБ); якщо він цього не вміє - процесор, по слову (PIO).
 * Канали й проміжний буфер спільні, тож звертатись можна лише по черзі: це забезпечує disk_lock (disk.c). */
#include <stddef.h>
#include "ata.h"
#include "pci.h"
#include "mem.h"
#include "klib.h"

/* регістри каналу: зсув від базового порту */
#define R_DATA   0
#define R_COUNT  2
#define R_LBA0   3
#define R_LBA1   4
#define R_LBA2   5
#define R_DRIVE  6
#define R_STATUS 7
#define R_CMD    7

#define ST_ERR 0x01
#define ST_DRQ 0x08
#define ST_DF  0x20
#define ST_BSY 0x80

#define TIMEOUT 2000000

#define DMA_SECT 128u
static const uint16_t base[2] = { 0x1F0, 0x170 }, alt[2] = { 0x3F6, 0x376 };
static uint16_t bmbase;                         /* порти bus master контролера (0 - немає); другий канал - на 8 далі */
static uint32_t *prd; static uint8_t *bounce;   /* таблиця з одного запису і проміжний буфер нижче 4 ГБ */
static struct drive { uint64_t sectors; int ext, dma; char model[41]; } drv[ATA_DRIVES];      /* sectors = 0 - диска немає */

static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(p)); }
static inline void outl(uint16_t p, uint32_t v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static inline void insw(uint16_t port, void *addr, size_t n) {          /* size_t: rep рахує за всім RCX */
    __asm__ volatile("rep insw" : "+D"(addr), "+c"(n) : "d"(port) : "memory");
}
static inline void outsw(uint16_t port, const void *addr, size_t n) {
    __asm__ volatile("rep outsw" : "+S"(addr), "+c"(n) : "d"(port) : "memory");
}
static void reg(int d, int r, uint8_t v) { outb((uint16_t)(base[d >> 1] + r), v); }
static uint8_t alt_status(int d) { return inb(alt[d >> 1]); }

static void delay400ns(int d) { for (int i = 0; i < 4; i++) alt_status(d); }

static int wait_idle(int d) {                   /* чекаємо, поки BSY скинеться */
    for (int i = 0; i < TIMEOUT; i++) if (!(alt_status(d) & ST_BSY)) return 0;
    return -1;
}
static int wait_drq(int d) {                    /* чекаємо готовності передачі даних */
    for (int i = 0; i < TIMEOUT; i++) {
        uint8_t s = alt_status(d);
        if (s & ST_BSY) continue;
        if (s & (ST_ERR | ST_DF)) return -1;
        if (s & ST_DRQ) return 0;
    }
    return -1;
}

/* cmd28, cmd48 - та сама дія у двох системах адресації; довшу беремо, лише коли коротка не дістає */
static int setup(int d, uint64_t lba, uint32_t n, uint8_t cmd28, uint8_t cmd48) {
    int far = lba + n > 0x10000000u;
    if (far && !drv[d].ext) return -1;
    reg(d, R_DRIVE, (uint8_t)(0xE0 | (d & 1) << 4 | (far ? 0 : (lba >> 24) & 0x0F)));
    delay400ns(d);
    if (wait_idle(d)) return -1;
    if (far) { reg(d, R_COUNT, (uint8_t)(n >> 8)); reg(d, R_LBA0, (uint8_t)(lba >> 24)); reg(d, R_LBA1, (uint8_t)(lba >> 32)); reg(d, R_LBA2, (uint8_t)(lba >> 40)); }
    reg(d, R_COUNT, (uint8_t)n);
    reg(d, R_LBA0, (uint8_t)lba);
    reg(d, R_LBA1, (uint8_t)(lba >> 8));
    reg(d, R_LBA2, (uint8_t)(lba >> 16));
    reg(d, R_CMD, far ? cmd48 : cmd28);
    return 0;
}

static void dma_init(void) {
    if (!pci_count()) pci_scan();
    for (int i = 0; i < pci_count(); i++) {
        const struct pci_dev *d = pci_get(i);
        int io;
        if (d->class_id != 0x01 || d->sub != 0x01) continue;
        uint32_t cls = pci_read32(d, 0x08), b = pci_bar(d, 4, &io);
        if (!(cls & 0x8000) || (cls & 0x0500) || !io || !b) continue;      /* потрібен bus master і звичайні порти 0x1F0, 0x170 */
        if (!bounce && !(bounce = kmalloc(DMA_SECT * 512 * 2 + 32))) return;      /* запас: буфер не може перетинати межу 64 КБ */
        uint8_t *p = (uint8_t *)(((uintptr_t)bounce + DMA_SECT * 512 - 1) & ~(uintptr_t)(DMA_SECT * 512 - 1));
        if ((uintptr_t)p + DMA_SECT * 512 > 0xFFFFFFFFu) return;
        if (!prd && !(prd = kmalloc(16))) return;
        prd[0] = dma(p); prd[1] = 0;
        pci_enable(d);
        bmbase = (uint16_t)b;
        return;
    }
}
/* Один шматок (n <= DMA_SECT) через контролер; 0 = ok */
static int dma_run(int d, uint64_t lba, uint32_t n, int write) {
    uint16_t bm = (uint16_t)(bmbase + (d >> 1) * 8);           /* +0 команда, +2 стан, +4 адреса таблиці */
    prd[1] = ((n * 512) & 0xFFFF) | 0x80000000u;               /* довжина (0 = 64 КБ) і ознака останнього запису */
    outb(bm, 0);
    outl((uint16_t)(bm + 4), dma(prd));
    outb((uint16_t)(bm + 2), (uint8_t)(inb((uint16_t)(bm + 2)) | 6));      /* скинути помилку й переривання */
    outb(bm, write ? 0 : 8);
    if (setup(d, lba, n, write ? 0xCA : 0xC8, write ? 0x35 : 0x25)) return -1;
    outb(bm, write ? 1 : 9);
    int r = -1;
    for (int i = 0; i < TIMEOUT; i++) {
        uint8_t s = inb((uint16_t)(bm + 2));
        if (s & 2) break;
        if (!(s & 1) || (s & 4)) { if (!wait_idle(d) && !(alt_status(d) & (ST_ERR | ST_DF | ST_DRQ))) r = 0; break; }
    }
    outb(bm, 0);
    outb((uint16_t)(bm + 2), (uint8_t)(inb((uint16_t)(bm + 2)) | 6));
    return r;
}
static uint8_t *dma_buf(void) { return (uint8_t *)(uintptr_t)prd[0]; }
static void dma_off(int d) {                    /* контролер підвів: скинути канал і далі працювати через PIO */
    drv[d].dma = 0;
    outb(alt[d >> 1], 0x06); delay400ns(d); outb(alt[d >> 1], 0x02); delay400ns(d);
    wait_idle(d);
}

static int identify(int d) {
    struct drive *q = &drv[d];
    uint16_t id[256];
    outb(alt[d >> 1], 0x02);                     /* nIEN: переривання диска вимкнено, працюємо опитуванням */
    reg(d, R_DRIVE, (uint8_t)(0xA0 | (d & 1) << 4));
    delay400ns(d);
    if (inb((uint16_t)(base[d >> 1] + R_STATUS)) == 0xFF) return 0;       /* шина "плаває": пристроїв немає */
    reg(d, R_COUNT, 0); reg(d, R_LBA0, 0); reg(d, R_LBA1, 0); reg(d, R_LBA2, 0);
    reg(d, R_CMD, 0xEC);                         /* IDENTIFY */
    if (inb((uint16_t)(base[d >> 1] + R_STATUS)) == 0) return 0;
    if (wait_idle(d) != 0) return 0;
    if (inb((uint16_t)(base[d >> 1] + R_LBA1)) || inb((uint16_t)(base[d >> 1] + R_LBA2))) return 0;   /* ATAPI/SATA-сигнатура: це не простий ATA */
    if (wait_drq(d) != 0) return 0;
    insw((uint16_t)(base[d >> 1] + R_DATA), id, 256);
    if (!(id[49] & (1u << 9))) return 0;         /* без LBA не підтримуємо */
    q->sectors = (uint32_t)id[60] | ((uint32_t)id[61] << 16);
    q->ext = (id[83] & 0xC400) == 0x4400;
    if (q->ext) { uint64_t n = id[100] | (uint64_t)id[101] << 16 | (uint64_t)id[102] << 32 | (uint64_t)id[103] << 48; if (n > q->sectors) q->sectors = n; }
    q->dma = bmbase && (id[49] & (1u << 8));
    for (int i = 0; i < 20; i++) {               /* рядок моделі: слова 27..46, байти переставлені */
        q->model[2 * i] = (char)(id[27 + i] >> 8);
        q->model[2 * i + 1] = (char)(id[27 + i] & 0xFF);
    }
    q->model[40] = 0;
    for (int i = 39; i >= 0 && q->model[i] == ' '; i--) q->model[i] = 0;
    return q->sectors != 0;
}
int ata_init(void) {
    int n = 0;
    dma_init();
    for (int d = 0; d < ATA_DRIVES; d++) { memset(&drv[d], 0, sizeof drv[d]); if (identify(d)) n++; else drv[d].sectors = 0; }
    return n;
}

uint64_t ata_sectors(int d) { return drv[d].sectors; }
const char *ata_model(int d) { return drv[d].model; }
int ata_dma(int d) { return drv[d].dma; }

int ata_read(int d, uint64_t lba, uint32_t count, void *buf) {
    if (lba > drv[d].sectors || count > drv[d].sectors - lba) return -1;
    uint8_t *p = buf;
    while (count) {
        uint32_t n = count > DMA_SECT ? DMA_SECT : count;
        if (wait_idle(d) != 0) return -1;
        if (drv[d].dma) {
            if (dma_run(d, lba, n, 0)) { dma_off(d); continue; }
            memcpy(p, dma_buf(), n * 512);
            p += n * 512; lba += n; count -= n;
            continue;
        }
        if (setup(d, lba, n, 0x20, 0x24)) return -1;           /* READ SECTORS */
        for (uint32_t i = 0; i < n; i++) {
            if (wait_drq(d) != 0) return -1;
            insw((uint16_t)(base[d >> 1] + R_DATA), p, 256);
            p += 512;
        }
        lba += n; count -= n;
    }
    return 0;
}

int ata_write(int d, uint64_t lba, uint32_t count, const void *buf) {
    if (lba > drv[d].sectors || count > drv[d].sectors - lba) return -1;
    const uint8_t *p = buf;
    while (count) {
        uint32_t n = count > DMA_SECT ? DMA_SECT : count;
        if (wait_idle(d) != 0) return -1;
        if (drv[d].dma) {
            memcpy(dma_buf(), p, n * 512);
            if (dma_run(d, lba, n, 1)) { dma_off(d); continue; }
            p += n * 512; lba += n; count -= n;
            continue;
        }
        if (setup(d, lba, n, 0x30, 0x34)) return -1;           /* WRITE SECTORS */
        for (uint32_t i = 0; i < n; i++) {
            if (wait_drq(d) != 0) return -1;
            outsw((uint16_t)(base[d >> 1] + R_DATA), p, 256);
            p += 512;
        }
        lba += n; count -= n;
        if (wait_idle(d) != 0) return -1;
    }
    return 0;
}
int ata_flush(int d) {                           /* FLUSH CACHE: дані справді на диску */
    if (!drv[d].sectors) return -1;
    reg(d, R_DRIVE, (uint8_t)(0xE0 | (d & 1) << 4));
    delay400ns(d);
    if (wait_idle(d)) return -1;
    reg(d, R_CMD, drv[d].ext ? 0xEA : 0xE7);
    delay400ns(d);
    return wait_idle(d) || (alt_status(d) & (ST_ERR | ST_DF)) ? -1 : 0;
}
