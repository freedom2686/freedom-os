/* Перебір шини PCI через порти 0xCF8/0xCFC. */
#include "pci.h"
#include "mem.h"

static inline void outl(uint16_t p, uint32_t v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(p)); }
static inline uint32_t inl(uint16_t p) { uint32_t v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); return v; }

static struct pci_dev devs[PCI_MAX];
static int ndevs = 0;

static uint32_t addr_of(const struct pci_dev *d, int off) {
    return 0x80000000u | ((uint32_t)d->bus << 16) | ((uint32_t)d->dev << 11) | ((uint32_t)d->fn << 8) | (uint32_t)(off & 0xFC);
}
uint32_t pci_read32(const struct pci_dev *d, int off) {
    uint32_t f = irq_save();                           /* адреса і дані - дві окремі операції */
    outl(0xCF8, addr_of(d, off));
    uint32_t v = inl(0xCFC);
    irq_restore(f);
    return v;
}
void pci_write32(const struct pci_dev *d, int off, uint32_t v) {
    uint32_t f = irq_save();
    outl(0xCF8, addr_of(d, off));
    outl(0xCFC, v);
    irq_restore(f);
}

int pci_scan(void) {
    ndevs = 0;
    for (int bus = 0; bus < 256; bus++)
        for (int dev = 0; dev < 32; dev++) {
            int fns = 1;
            for (int fn = 0; fn < fns; fn++) {
                struct pci_dev d = { (uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0, 0, 0, 0 };
                uint32_t id = pci_read32(&d, 0);
                if ((id & 0xFFFF) == 0xFFFF) continue;
                if (fn == 0 && (pci_read32(&d, 0x0C) & 0x800000)) fns = 8;   /* багатофункційний пристрій */
                uint32_t cls = pci_read32(&d, 0x08);
                d.ven = (uint16_t)id; d.id = (uint16_t)(id >> 16);
                d.class_id = (uint8_t)(cls >> 24); d.sub = (uint8_t)(cls >> 16);
                if (ndevs < PCI_MAX) devs[ndevs++] = d;
            }
        }
    return ndevs;
}
int pci_count(void) { return ndevs; }
const struct pci_dev *pci_get(int i) { return i >= 0 && i < ndevs ? &devs[i] : 0; }

uint32_t pci_bar(const struct pci_dev *d, int n, int *is_io) {
    uint32_t b = pci_read32(d, 0x10 + n * 4);
    *is_io = (int)(b & 1);
    if (b & 1) return b & ~3u;
    if ((b & 6) == 4 && pci_read32(d, 0x14 + n * 4)) return 0;     /* 64-бітна адреса вище 4 ГБ */
    return b & ~0xFu;
}
void pci_enable(const struct pci_dev *d) {
    pci_write32(d, 0x04, (pci_read32(d, 0x04) & 0xFFFF) | 0x07);
}
int pci_is_wifi(const struct pci_dev *d) { return d->class_id == 0x02 && d->sub == 0x80; }
const char *pci_class_name(const struct pci_dev *d) {
    if (d->class_id == 0x02) return d->sub == 0x00 ? "Ethernet" : d->sub == 0x80 ? "Wireless / other network" : "Network";
    switch (d->class_id) {
    case 0x01: return "Storage";
    case 0x03: return "Display";
    case 0x04: return "Multimedia";
    case 0x06: return "Bridge";
    case 0x0C: return d->sub == 0x03 ? "USB controller" : "Serial bus";
    default: return "Other";
    }
}
