/* Intel PRO/1000 (e1000 / 82574L): типова мережева карта у QEMU, VirtualBox і VMware. */
#include "nic.h"
#include "mem.h"
#include "klib.h"

#define CTRL   0x0000
#define STATUS 0x0008
#define ICR    0x00C0
#define IMC    0x00D8
#define RCTL   0x0100
#define TCTL   0x0400
#define TIPG   0x0410
#define RDBAL  0x2800
#define RDBAH  0x2804
#define RDLEN  0x2808
#define RDH    0x2810
#define RDT    0x2818
#define TDBAL  0x3800
#define TDBAH  0x3804
#define TDLEN  0x3808
#define TDH    0x3810
#define TDT    0x3818
#define MTA    0x5200
#define RAL    0x5400
#define RAH    0x5404

#define CTRL_RST   (1u << 26)
#define RCTL_EN    (1u << 1)
#define RCTL_UPE   (1u << 3)
#define RCTL_BAM   (1u << 15)
#define RCTL_SECRC (1u << 26)

struct rx_desc { uint32_t addr, addr_hi; uint16_t len, csum; uint8_t status, errors; uint16_t special; } __attribute__((packed));
struct tx_desc { uint32_t addr, addr_hi; uint16_t len; uint8_t cso, cmd, status, css; uint16_t special; } __attribute__((packed));

#define NRX 64
#define NTX 32
#define BUFSZ 2048
#define MMIO_SIZE 0x20000u

static volatile uint8_t *regs;
static volatile struct rx_desc *rxd;
static volatile struct tx_desc *txd;
static uint8_t *rxb, *txb;
static uint32_t rx_i, tx_i;

static void wr(uint32_t r, uint32_t v) { *(volatile uint32_t *)(regs + r) = v; }
static uint32_t rd(uint32_t r) { return *(volatile uint32_t *)(regs + r); }
static void delay(void) { for (int i = 0; i < 2000; i++) (void)rd(STATUS); }

static int e_send(const uint8_t *f, uint32_t len) {
    if (len > BUFSZ) return -1;
    volatile struct tx_desc *d = &txd[tx_i];
    if (!(d->status & 1)) return -1;                   /* кільце заповнене */
    memcpy(txb + tx_i * BUFSZ, f, len);
    if (len < 60) { memset(txb + tx_i * BUFSZ + len, 0, 60 - len); len = 60; }
    d->len = (uint16_t)len; d->status = 0; d->cso = 0; d->css = 0; d->special = 0;
    d->cmd = 0x0B;                                     /* EOP | IFCS | RS */
    __asm__ volatile("" : : : "memory");
    tx_i = (tx_i + 1) % NTX;
    wr(TDT, tx_i);
    return 0;
}

static int e_poll(void (*rx)(const uint8_t *, uint32_t)) {
    int n = 0;
    while (n < NRX && (rxd[rx_i].status & 1)) {
        volatile struct rx_desc *d = &rxd[rx_i];
        __asm__ volatile("" : : : "memory");
        if ((d->status & 2) && !d->errors && d->len <= ETH_MAXFRAME) rx(rxb + rx_i * BUFSZ, d->len);
        d->status = 0;
        wr(RDT, rx_i);                                 /* віддати буфер назад карті */
        rx_i = (rx_i + 1) % NRX;
        n++;
    }
    return n;
}
static int e_link(void) { return (int)((rd(STATUS) >> 1) & 1); }
static void e_promisc(int on) { wr(RCTL, on ? rd(RCTL) | RCTL_UPE : rd(RCTL) & ~RCTL_UPE); }

int e1000_probe(const struct pci_dev *d, struct nic *out) {
    if (d->ven != 0x8086) return 0;
    if (d->id != 0x100E && d->id != 0x100F && d->id != 0x1004 && d->id != 0x10D3) return 0;
    int io;
    uint32_t bar = pci_bar(d, 0, &io);
    if (!bar || io || (bar >> 22) == 0x100) return 0;  /* 0x40000000 - вікно процесів користувача */
    pci_enable(d);
    for (uint32_t a = bar; a < bar + MMIO_SIZE; a += FRAME_SIZE)
        if (paging_map(a, a, PAGE_WRITE)) return 0;
    regs = (volatile uint8_t *)bar;

    wr(IMC, 0xFFFFFFFFu);
    wr(RCTL, 0); wr(TCTL, 0);
    wr(CTRL, rd(CTRL) | CTRL_RST);                     /* скидання; MAC завантажиться з EEPROM */
    delay();
    for (int i = 0; i < 100 && (rd(CTRL) & CTRL_RST); i++) delay();
    delay();
    wr(IMC, 0xFFFFFFFFu); (void)rd(ICR);
    uint32_t c = rd(CTRL);
    c |= (1u << 6) | (1u << 5);                        /* підняти з'єднання, автошвидкість */
    c &= ~((1u << 3) | (1u << 7) | (1u << 31));
    wr(CTRL, c);
    uint32_t lo = rd(RAL), hi = rd(RAH);
    if (!lo && !(hi & 0xFFFF)) return 0;
    for (int i = 0; i < 4; i++) out->mac[i] = (uint8_t)(lo >> (8 * i));
    out->mac[4] = (uint8_t)hi; out->mac[5] = (uint8_t)(hi >> 8);
    for (uint32_t i = 0; i < 128; i++) wr(MTA + i * 4, 0);

    rxd = kmalloc(NRX * sizeof(struct rx_desc)); txd = kmalloc(NTX * sizeof(struct tx_desc));
    rxb = kmalloc(NRX * BUFSZ); txb = kmalloc(NTX * BUFSZ);
    if (!rxd || !txd || !rxb || !txb) {
        kfree((void *)rxd); kfree((void *)txd); kfree(rxb); kfree(txb);
        return 0;
    }
    memset((void *)rxd, 0, NRX * sizeof(struct rx_desc));
    memset((void *)txd, 0, NTX * sizeof(struct tx_desc));
    for (uint32_t i = 0; i < NRX; i++) rxd[i].addr = (uint32_t)rxb + i * BUFSZ;      /* virt == phys */
    for (uint32_t i = 0; i < NTX; i++) { txd[i].addr = (uint32_t)txb + i * BUFSZ; txd[i].status = 1; }
    rx_i = tx_i = 0;
    wr(RDBAL, (uint32_t)rxd); wr(RDBAH, 0); wr(RDLEN, NRX * sizeof(struct rx_desc));
    wr(TDBAL, (uint32_t)txd); wr(TDBAH, 0); wr(TDLEN, NTX * sizeof(struct tx_desc));
    wr(TDH, 0); wr(TDT, 0);
    wr(TIPG, 0x0060200A);
    wr(TCTL, (1u << 1) | (1u << 3) | (0x0Fu << 4) | (0x40u << 12));
    wr(RDH, 0);
    wr(RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC);         /* буфери 2048 байт, без CRC */
    wr(RDT, NRX - 1);

    out->model = d->id == 0x10D3 ? "Intel 82574L (e1000e)" : "Intel PRO/1000 (e1000)";
    out->send = e_send; out->poll = e_poll; out->link = e_link; out->promisc = e_promisc;
    return 1;
}
