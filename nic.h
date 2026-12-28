#ifndef NIC_H
#define NIC_H
#include <stdint.h>
#include "pci.h"
#define ETH_MAXFRAME 1514
/* Драйвер мережевої карти. Працюємо опитуванням (без IRQ): poll викликає задача "net". */
struct nic {
    const char *model;
    uint8_t mac[6];
    int  (*send)(const uint8_t *frame, uint32_t len);          /* 0 = поставлено в чергу */
    int  (*poll)(void (*rx)(const uint8_t *frame, uint32_t len));   /* скільки кадрів прийнято */
    int  (*link)(void);                                        /* 1 = кабель під'єднано */
    void (*promisc)(int on);                                   /* приймати кадри для чужих MAC */
};
int e1000_probe(const struct pci_dev *d, struct nic *out);     /* 1 = це наша карта і вона працює */
int rtl8139_probe(const struct pci_dev *d, struct nic *out);
#endif
