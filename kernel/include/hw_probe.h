#ifndef NYX_HW_PROBE_H
#define NYX_HW_PROBE_H

#include <stdint.h>

typedef struct hw_info {
    char     vendor[13];
    char     brand[49];
    uint32_t logical_cpus;
    int      has_lm;
    int      has_sse;
    int      has_sse2;
    int      has_avx;

    int      pci_ahci_count;
    int      pci_nvme_count;
    int      pci_xhci_count;
    int      pci_audio_count;
} hw_info_t;

void hw_probe_init(void);
const hw_info_t *hw_probe_get_info(void);

#endif /* NYX_HW_PROBE_H */
