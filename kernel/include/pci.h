#ifndef NYX_PCI_H
#define NYX_PCI_H

#include <stdint.h>
#include <stddef.h>

#define PCI_MAX_DEVICES 32

typedef struct pci_device {
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t  class_code;
    uint8_t  subclass;
    uint8_t  prog_if;
    uint8_t  irq_line;
    uint32_t bar0;
} pci_device_t;

int pci_init(void);
size_t pci_get_device_count(void);
const pci_device_t *pci_get_device(size_t index);
const pci_device_t *pci_find_device(uint16_t vendor_id, uint16_t device_id);

uint32_t pci_read_config32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
void pci_write_config32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value);
void pci_enable_bus_master(const pci_device_t *dev);
void pci_set_bus_master(const pci_device_t *dev, int enable);

#endif /* NYX_PCI_H */
