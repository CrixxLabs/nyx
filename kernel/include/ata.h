#ifndef NYX_ATA_H
#define NYX_ATA_H

#include <stdint.h>

#define ATA_SECTOR_SIZE 512U

/* Probes and initializes the primary master IDE/ATA disk in PIO mode.
 * Returns 0 if a drive is detected, -1 if missing or unsupported. */
int ata_init(void);

int ata_is_present(void);
uint32_t ata_get_sector_count(void);
const char *ata_get_model(void);

/* 28-bit LBA polling read/write. Returns 0 on success, -1 on error/missing disk. */
int ata_read_sectors(uint32_t lba, uint8_t count, void *buf);
int ata_write_sectors(uint32_t lba, uint8_t count, const void *buf);

#endif /* NYX_ATA_H */
