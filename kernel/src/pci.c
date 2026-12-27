#include "pci.h"
#include "io.h"

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

static pci_device_t g_devices[PCI_MAX_DEVICES];
static size_t       g_device_count = 0;

static uint32_t make_addr(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    return (1U << 31) |
           ((uint32_t)bus << 16) |
           ((uint32_t)(slot & 0x1F) << 11) |
           ((uint32_t)(func & 0x07) << 8) |
           ((uint32_t)(offset & 0xFC));
}

uint32_t pci_read_config32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    outl(PCI_CONFIG_ADDR, make_addr(bus, slot, func, offset));
    return inl(PCI_CONFIG_DATA);
}

void pci_write_config32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value) {
    outl(PCI_CONFIG_ADDR, make_addr(bus, slot, func, offset));
    outl(PCI_CONFIG_DATA, value);
}

static void record_function(uint8_t bus, uint8_t slot, uint8_t func) {
    if (g_device_count >= PCI_MAX_DEVICES) {
        return;
    }

    uint32_t id = pci_read_config32(bus, slot, func, 0x00);
    uint16_t vendor = (uint16_t)(id & 0xFFFF);
    if (vendor == 0xFFFF) {
        return;
    }

    uint16_t device = (uint16_t)((id >> 16) & 0xFFFF);
    uint32_t class_reg = pci_read_config32(bus, slot, func, 0x08);
    uint32_t bar0      = pci_read_config32(bus, slot, func, 0x10);
    uint32_t irq_reg   = pci_read_config32(bus, slot, func, 0x3C);

    pci_device_t *d = &g_devices[g_device_count++];
    d->bus        = bus;
    d->slot       = slot;
    d->func       = func;
    d->vendor_id  = vendor;
    d->device_id  = device;
    d->class_code = (uint8_t)((class_reg >> 24) & 0xFF);
    d->subclass   = (uint8_t)((class_reg >> 16) & 0xFF);
    d->prog_if    = (uint8_t)((class_reg >> 8) & 0xFF);
    d->irq_line   = (uint8_t)(irq_reg & 0xFF);
    d->bar0       = bar0;
}

int pci_init(void) {
    g_device_count = 0;

    for (uint16_t bus = 0; bus < 256; bus++) {
        for (uint8_t slot = 0; slot < 32; slot++) {
            uint32_t id = pci_read_config32((uint8_t)bus, slot, 0, 0x00);
            if ((id & 0xFFFF) == 0xFFFF) {
                continue;
            }
            record_function((uint8_t)bus, slot, 0);

            uint32_t hdr = pci_read_config32((uint8_t)bus, slot, 0, 0x0C);
            uint8_t header_type = (uint8_t)((hdr >> 16) & 0xFF);
            if (header_type & 0x80) {
                for (uint8_t func = 1; func < 8; func++) {
                    record_function((uint8_t)bus, slot, func);
                }
            }
        }
    }

    return 0;
}

size_t pci_get_device_count(void) {
    return g_device_count;
}

const pci_device_t *pci_get_device(size_t index) {
    if (index >= g_device_count) {
        return NULL;
    }
    return &g_devices[index];
}

const pci_device_t *pci_find_device(uint16_t vendor_id, uint16_t device_id) {
    for (size_t i = 0; i < g_device_count; i++) {
        if (g_devices[i].vendor_id == vendor_id &&
            g_devices[i].device_id == device_id) {
            return &g_devices[i];
        }
    }
    return NULL;
}

void pci_enable_bus_master(const pci_device_t *dev) {
    pci_set_bus_master(dev, 1);
}

void pci_set_bus_master(const pci_device_t *dev, int enable) {
    if (!dev) {
        return;
    }
    uint32_t cmd = pci_read_config32(dev->bus, dev->slot, dev->func, 0x04);
    cmd |= (1U << 0) | (1U << 1); /* Keep I/O Space + Memory Space enabled for MMIO */
    if (enable) {
        cmd |= (1U << 2);         /* Bus Master ON */
    } else {
        cmd &= ~(1U << 2);        /* Bus Master OFF (DMA silenced) */
    }
    pci_write_config32(dev->bus, dev->slot, dev->func, 0x04, cmd);
}
