/* Realtek RTL8139: проста карта 100 Мбіт/с (старі ПК, QEMU -nic user,model=rtl8139). */
#include "nic.h"
#include "mem.h"
#include "klib.h"

static uint16_t io;
static inline void w8(uint32_t r, uint8_t v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"((uint16_t)(io + r))); }
static inline void w16(uint32_t r, uint16_t v) { __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"((uint16_t)(io + r))); }
static inline void w32(uint32_t r, uint32_t v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"((uint16_t)(io + r))); }
static inline uint8_t r8(uint32_t r) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"((uint16_t)(io + r))); return v; }
static inline uint32_t r32(uint32_t r) { uint32_t v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"((uint16_t)(io + r))); return v; }

#define TSD    0x10u
#define TSAD   0x20u
#define RBSTART 0x30u
#define CMD    0x37u
#define CAPR   0x38u
#define IMR    0x3Cu
#define ISR    0x3Eu
#define TCR    0x40u
#define RCR    0x44u
#define CONFIG1 0x52u
#define MSR    0x58u

#define RXSZ 32768u
#define TXSZ 2048u
#define RCR_BASE ((2u << 11) | (1u << 7) | (7u << 8) | 0x0Au)   /* 32 КБ, WRAP, без ліміту DMA, свій MAC + broadcast */

static uint8_t *rxb, *txb;
static uint32_t rx_off, tx_i, rcr = RCR_BASE;

static int r_send(const uint8_t *f, uint32_t len) {
    if (len > TXSZ) return -1;
    if (!(r32(TSD + tx_i * 4) & (1u << 13))) return -1;          /* карта ще передає цей буфер */
    memcpy(txb + tx_i * TXSZ, f, len);
    if (len < 60) { memset(txb + tx_i * TXSZ + len, 0, 60 - len); len = 60; }
    w32(TSAD + tx_i * 4, (uint32_t)txb + tx_i * TXSZ);
    w32(TSD + tx_i * 4, len);
    tx_i = (tx_i + 1) % 4;
    return 0;
}
static void rx_start(void) {
    w8(CMD, 0x0C);                                     /* увімкнути прийом і передачу */
    w32(RCR, rcr);
    w32(TCR, 0x03000600);
}
static int r_poll(void (*rx)(const uint8_t *, uint32_t)) {
    int n = 0;
    while (n < 64 && !(r8(CMD) & 1)) {
        __asm__ volatile("" : : : "memory");
        const uint8_t *p = rxb + rx_off;
        uint32_t st = p[0] | ((uint32_t)p[1] << 8), len = p[2] | ((uint32_t)p[3] << 8);
        if (len == 0xFFF0) break;                      /* кадр ще копіюється */
        if (!(st & 1) || len < 8 || len > ETH_MAXFRAME + 4) {    /* збій кільця: перезапустити приймач */
            w8(CMD, 0x04);
            rx_off = 0;
            w32(RBSTART, (uint32_t)rxb);
            rx_start();
            break;
        }
        rx(p + 4, len - 4);                            /* без CRC */
        rx_off = ((rx_off + len + 4 + 3) & ~3u) % RXSZ;
        w16(CAPR, (uint16_t)(rx_off - 16));
        n++;
    }
    w16(ISR, 0xFFFF);
    return n;
}
static int r_link(void) { return !(r8(MSR) & 4); }
static void r_promisc(int on) { rcr = RCR_BASE | (on ? 1u : 0u); w32(RCR, rcr); }

int rtl8139_probe(const struct pci_dev *d, struct nic *out) {
    if (d->ven != 0x10EC || d->id != 0x8139) return 0;
    int is_io, i;
    uint32_t bar = pci_bar(d, 0, &is_io);
    if (!bar || !is_io) return 0;
    pci_enable(d);
    io = (uint16_t)bar;
    w8(CONFIG1, 0);                                    /* вивести зі сну */
    w8(CMD, 0x10);                                     /* скидання */
    for (i = 0; i < 1000000 && (r8(CMD) & 0x10); i++) { }
    if (i == 1000000) return 0;
    for (uint32_t k = 0; k < 6; k++) out->mac[k] = r8(k);
    rxb = kmalloc(RXSZ + 16 + TXSZ); txb = kmalloc(4 * TXSZ);
    if (!rxb || !txb) { kfree(rxb); kfree(txb); return 0; }
    rx_off = tx_i = 0;
    w32(RBSTART, (uint32_t)rxb);
    w16(IMR, 0);                                       /* без переривань: опитуємо */
    rx_start();
    out->model = "Realtek RTL8139";
    out->send = r_send; out->poll = r_poll; out->link = r_link; out->promisc = r_promisc;
    return 1;
}
