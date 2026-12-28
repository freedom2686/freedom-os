#ifndef PCI_H
#define PCI_H
#include <stdint.h>
#define PCI_MAX 64
struct pci_dev { uint8_t bus, dev, fn, class_id, sub; uint16_t ven, id; };
int  pci_scan(void);                                   /* знайти пристрої; повертає їх кількість */
int  pci_count(void);
const struct pci_dev *pci_get(int i);
uint32_t pci_read32(const struct pci_dev *d, int off);
void pci_write32(const struct pci_dev *d, int off, uint32_t v);
uint32_t pci_bar(const struct pci_dev *d, int n, int *is_io);   /* 0 = немає або вище 4 ГБ */
void pci_enable(const struct pci_dev *d);              /* порти + пам'ять + bus mastering (DMA) */
int  pci_is_wifi(const struct pci_dev *d);
const char *pci_class_name(const struct pci_dev *d);
#endif
