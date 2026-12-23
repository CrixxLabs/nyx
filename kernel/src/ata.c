#include "ata.h"
#include "io.h"

/* Primary ATA bus I/O ports */
#define ATA_IO_BASE       0x1F0
#define ATA_DATA          (ATA_IO_BASE + 0)
#define ATA_ERROR         (ATA_IO_BASE + 1)
#define ATA_SECCOUNT      (ATA_IO_BASE + 2)
#define ATA_LBA_LO        (ATA_IO_BASE + 3)
#define ATA_LBA_MID       (ATA_IO_BASE + 4)
#define ATA_LBA_HI        (ATA_IO_BASE + 5)
#define ATA_DRIVE_HEAD    (ATA_IO_BASE + 6)
#define ATA_STATUS        (ATA_IO_BASE + 7)
#define ATA_COMMAND       (ATA_IO_BASE + 7)
#define ATA_CONTROL       0x3F6

/* Status register bits */
#define ATA_SR_ERR        (1u << 0)
#define ATA_SR_DRQ        (1u << 3)
#define ATA_SR_DF         (1u << 5)
#define ATA_SR_DRDY       (1u << 6)
#define ATA_SR_BSY        (1u << 7)

/* Commands */
#define ATA_CMD_READ_PIO  0x20
#define ATA_CMD_WRITE_PIO 0x30
#define ATA_CMD_FLUSH     0xE7
#define ATA_CMD_IDENTIFY  0xEC

#define ATA_TIMEOUT       1000000U

static int      g_present      = 0;
static uint32_t g_sector_count = 0;
static char     g_model[41];

static void ata_delay_400ns(void) {
    (void)inb(ATA_CONTROL);
    (void)inb(ATA_CONTROL);
    (void)inb(ATA_CONTROL);
    (void)inb(ATA_CONTROL);
}

static int ata_wait_not_bsy(void) {
    for (uint32_t i = 0; i < ATA_TIMEOUT; i++) {
        uint8_t st = inb(ATA_STATUS);
        if ((st & ATA_SR_BSY) == 0) {
            return 0;
        }
    }
    return -1;
}

static int ata_wait_drq(void) {
    for (uint32_t i = 0; i < ATA_TIMEOUT; i++) {
        uint8_t st = inb(ATA_STATUS);
        if (st & (ATA_SR_ERR | ATA_SR_DF)) {
            return -1;
        }
        if ((st & ATA_SR_BSY) == 0 && (st & ATA_SR_DRQ)) {
            return 0;
        }
    }
    return -1;
}

int ata_init(void) {
    g_present      = 0;
    g_sector_count = 0;
    g_model[0]     = '\0';

    /* Disable IRQs on primary bus (we poll cleanly in PIO mode) */
    outb(ATA_CONTROL, 0x02);

    /* Floating bus check */
    if (inb(ATA_STATUS) == 0xFF) {
        return -1;
    }

    /* Select primary master */
    outb(ATA_DRIVE_HEAD, 0xA0);
    ata_delay_400ns();

    outb(ATA_SECCOUNT, 0);
    outb(ATA_LBA_LO,   0);
    outb(ATA_LBA_MID,  0);
    outb(ATA_LBA_HI,   0);

    outb(ATA_COMMAND, ATA_CMD_IDENTIFY);
    ata_delay_400ns();

    uint8_t status = inb(ATA_STATUS);
    if (status == 0) {
        return -1; /* No drive attached */
    }

    if (ata_wait_not_bsy() != 0) {
        return -1;
    }

    /* Reject ATAPI / non-ATA devices */
    if (inb(ATA_LBA_MID) != 0 || inb(ATA_LBA_HI) != 0) {
        return -1;
    }

    if (ata_wait_drq() != 0) {
        return -1;
    }

    uint16_t identify[256];
    for (int i = 0; i < 256; i++) {
        identify[i] = inw(ATA_DATA);
    }

    /* Extract 28-bit LBA addressable sector count */
    g_sector_count = (uint32_t)identify[60] | ((uint32_t)identify[61] << 16);

    /* Extract ASCII model string (byte-swapped inside each 16-bit word) */
    int pos = 0;
    for (int w = 27; w <= 46; w++) {
        g_model[pos++] = (char)((identify[w] >> 8) & 0xFF);
        g_model[pos++] = (char)(identify[w] & 0xFF);
    }
    g_model[40] = '\0';
    while (pos > 0 && (g_model[pos - 1] == ' ' || g_model[pos - 1] == '\0')) {
        g_model[--pos] = '\0';
    }

    if (g_sector_count == 0) {
        return -1;
    }

    g_present = 1;
    return 0;
}

int ata_is_present(void) {
    return g_present;
}

uint32_t ata_get_sector_count(void) {
    return g_sector_count;
}

const char *ata_get_model(void) {
    return g_present ? g_model : "none";
}

static int ata_select_lba28(uint32_t lba, uint8_t count) {
    if (lba > 0x0FFFFFFFU) {
        return -1;
    }
    if (ata_wait_not_bsy() != 0) {
        return -1;
    }

    outb(ATA_DRIVE_HEAD, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    ata_delay_400ns();
    outb(ATA_SECCOUNT, count);
    outb(ATA_LBA_LO,   (uint8_t)(lba & 0xFF));
    outb(ATA_LBA_MID,  (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_LBA_HI,   (uint8_t)((lba >> 16) & 0xFF));
    return 0;
}

int ata_read_sectors(uint32_t lba, uint8_t count, void *buf) {
    if (!g_present || !buf || count == 0) {
        return -1;
    }
    if (lba >= g_sector_count || count > g_sector_count - lba) {
        return -1;
    }

    if (ata_select_lba28(lba, count) != 0) {
        return -1;
    }
    outb(ATA_COMMAND, ATA_CMD_READ_PIO);

    uint16_t *dst = (uint16_t *)buf;
    for (uint8_t s = 0; s < count; s++) {
        ata_delay_400ns();
        if (ata_wait_drq() != 0) {
            return -1;
        }
        for (int i = 0; i < 256; i++) {
            dst[i] = inw(ATA_DATA);
        }
        dst += 256;
    }

    return 0;
}

int ata_write_sectors(uint32_t lba, uint8_t count, const void *buf) {
    if (!g_present || !buf || count == 0) {
        return -1;
    }
    if (lba >= g_sector_count || count > g_sector_count - lba) {
        return -1;
    }

    if (ata_select_lba28(lba, count) != 0) {
        return -1;
    }
    outb(ATA_COMMAND, ATA_CMD_WRITE_PIO);

    const uint16_t *src = (const uint16_t *)buf;
    for (uint8_t s = 0; s < count; s++) {
        ata_delay_400ns();
        if (ata_wait_drq() != 0) {
            return -1;
        }
        for (int i = 0; i < 256; i++) {
            outw(ATA_DATA, src[i]);
        }
        src += 256;
    }

    /* Flush drive write cache so writes survive immediate poweroff/reboot */
    outb(ATA_COMMAND, ATA_CMD_FLUSH);
    if (ata_wait_not_bsy() != 0) {
        return -1;
    }
    return 0;
}
