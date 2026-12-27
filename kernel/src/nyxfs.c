#include "nyxfs.h"
#include "ata.h"
#include "heap.h"
#include "framebuffer.h"
#include "serial.h"

/* On-disk layout (starts at 1 MiB offset so LBA 0..2047 stay free) */
#define NYXFS_DISK_LBA      2048U
#define NYXFS_DISK_MAGIC    0x4E59584653303031ULL /* "NYXFS001" */
#define NYXFS_DISK_VERSION  1U
#define NYXFS_TABLE_SECTORS 16U /* 64 entries * 128 B = 8192 B = 16 sectors */
#define NYXFS_MAX_DATA      (64U * 1024U) /* 64 KiB max serialized payload */

typedef struct {
    uint64_t magic;
    uint32_t version;
    uint32_t entry_count;
    uint32_t data_bytes;
    uint32_t data_sectors;
    uint8_t  reserved[512 - 24];
} __attribute__((packed)) nyxfs_disk_header_t;

typedef struct {
    uint32_t type;
    uint32_t size;
    uint32_t offset;
    uint32_t reserved;
    char     path[NYXFS_MAX_PATH];
    uint8_t  pad[128 - 16 - NYXFS_MAX_PATH];
} __attribute__((packed)) nyxfs_disk_entry_t;

extern void *memcpy(void *restrict dest, const void *restrict src, size_t n);
extern void *memset(void *s, int c, size_t n);

extern const uint8_t embedded_hello_elf_start[];
extern const uint8_t embedded_hello_elf_end[];
extern const uint8_t embedded_sysstat_elf_start[];
extern const uint8_t embedded_sysstat_elf_end[];
extern const uint8_t embedded_nyxcat_elf_start[];
extern const uint8_t embedded_nyxcat_elf_end[];

static nyxfs_node_t g_nodes[NYXFS_MAX_NODES];
static int          g_loaded_from_disk = 0;
static size_t       g_restored_count   = 0;

static size_t fs_strlen(const char *s) {
    size_t n = 0;
    while (s && s[n] != '\0') {
        n++;
    }
    return n;
}

static int fs_streq(const char *a, const char *b) {
    if (!a || !b) {
        return 0;
    }
    while (*a && *b) {
        if (*a != *b) {
            return 0;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static int is_seeded_bin_path(const char *path) {
    return (fs_streq(path, "/bin/hello.elf") ||
            fs_streq(path, "/bin/sysstat.elf") ||
            fs_streq(path, "/bin/nyxcat.elf"));
}

static void fs_copy_path(char *dst, const char *src) {
    size_t i = 0;
    while (i + 1 < NYXFS_MAX_PATH && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int find_node_idx(const char *path) {
    if (!path || path[0] != '/') {
        return -1;
    }
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        if (g_nodes[i].type != NYXFS_FREE && fs_streq(g_nodes[i].path, path)) {
            return i;
        }
    }
    return -1;
}

static int alloc_node_slot(void) {
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        if (g_nodes[i].type == NYXFS_FREE) {
            return i;
        }
    }
    return -1;
}

int nyxfs_create(const char *path, nyxfs_type_t type) {
    if (!path || path[0] != '/' || fs_strlen(path) >= NYXFS_MAX_PATH) {
        return -1;
    }
    if (type != NYXFS_FILE && type != NYXFS_DIR) {
        return -1;
    }
    if (find_node_idx(path) >= 0) {
        return -1;
    }

    int slot = alloc_node_slot();
    if (slot < 0) {
        return -1;
    }

    g_nodes[slot].type = type;
    fs_copy_path(g_nodes[slot].path, path);
    g_nodes[slot].data = NULL;
    g_nodes[slot].size = 0;
    return 0;
}

int nyxfs_write(const char *path, const char *data, size_t len) {
    if (!path || path[0] != '/' || fs_strlen(path) >= NYXFS_MAX_PATH) {
        return -1;
    }

    int idx = find_node_idx(path);
    if (idx < 0) {
        if (nyxfs_create(path, NYXFS_FILE) != 0) {
            return -1;
        }
        idx = find_node_idx(path);
        if (idx < 0) {
            return -1;
        }
    }

    if (g_nodes[idx].type != NYXFS_FILE) {
        return -1;
    }

    char *new_buf = NULL;
    if (len > 0) {
        new_buf = (char *)kmalloc(len + 1);
        if (!new_buf) {
            return -1;
        }
        if (data) {
            memcpy(new_buf, data, len);
        }
        new_buf[len] = '\0';
    }

    if (g_nodes[idx].data) {
        kfree(g_nodes[idx].data);
    }

    g_nodes[idx].data = new_buf;
    g_nodes[idx].size = len;
    return 0;
}

int64_t nyxfs_read(const char *path, char *buf, size_t max_len) {
    if (!path || !buf || max_len == 0) {
        return -1;
    }

    int idx = find_node_idx(path);
    if (idx < 0 || g_nodes[idx].type != NYXFS_FILE) {
        return -1;
    }

    size_t to_copy = g_nodes[idx].size;
    if (to_copy >= max_len) {
        to_copy = max_len - 1;
    }
    if (to_copy > 0 && g_nodes[idx].data) {
        memcpy(buf, g_nodes[idx].data, to_copy);
    }
    buf[to_copy] = '\0';
    return (int64_t)to_copy;
}

int64_t nyxfs_read_raw(const char *path, void *buf, size_t max_len) {
    if (!path || !buf || max_len == 0) {
        return -1;
    }

    int idx = find_node_idx(path);
    if (idx < 0 || g_nodes[idx].type != NYXFS_FILE) {
        return -1;
    }

    size_t size = g_nodes[idx].size;
    if (size > max_len) {
        return -1;
    }
    if (size > 0 && g_nodes[idx].data) {
        memcpy(buf, g_nodes[idx].data, size);
    }
    return (int64_t)size;
}

int nyxfs_delete(const char *path) {
    int idx = find_node_idx(path);
    if (idx < 0) {
        return -1;
    }

    if (g_nodes[idx].data) {
        kfree(g_nodes[idx].data);
    }

    g_nodes[idx].type    = NYXFS_FREE;
    g_nodes[idx].path[0] = '\0';
    g_nodes[idx].data    = NULL;
    g_nodes[idx].size    = 0;
    return 0;
}

const nyxfs_node_t *nyxfs_get_node(size_t index) {
    if (index >= NYXFS_MAX_NODES) {
        return NULL;
    }
    return &g_nodes[index];
}

void nyxfs_list(void) {
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("  TYPE  SIZE      PATH\n");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    serial_print("  TYPE  SIZE      PATH\n");

    for (size_t i = 0; i < NYXFS_MAX_NODES; i++) {
        if (g_nodes[i].type == NYXFS_FREE) {
            continue;
        }
        const char *type_str = (g_nodes[i].type == NYXFS_DIR) ? "DIR " : "FILE";
        fb_print("  ");
        fb_print(type_str);
        fb_print("  ");
        fb_print_dec(g_nodes[i].size);
        fb_print(" B      ");
        fb_print(g_nodes[i].path);
        fb_print("\n");

        serial_print("  ");
        serial_print(type_str);
        serial_print("  ");
        serial_print_dec(g_nodes[i].size);
        serial_print(" B      ");
        serial_print(g_nodes[i].path);
        serial_print("\n");
    }
}

/* --------------------------------------------------------------------------
 * Persistent ATA backing (superblock + flat entry table + raw payload)
 * -------------------------------------------------------------------------- */

int nyxfs_sync(void) {
    if (!ata_is_present()) {
        return -1;
    }

    nyxfs_disk_header_t header;
    memset(&header, 0, sizeof(header));
    header.magic   = NYXFS_DISK_MAGIC;
    header.version = NYXFS_DISK_VERSION;

    nyxfs_disk_entry_t *entries = (nyxfs_disk_entry_t *)kmalloc(
        NYXFS_MAX_NODES * sizeof(nyxfs_disk_entry_t));
    if (!entries) {
        return -1;
    }
    memset(entries, 0, NYXFS_MAX_NODES * sizeof(nyxfs_disk_entry_t));

    /* Compute total serialized payload (skip /bin/hello.elf; always re-seeded) */
    uint32_t data_bytes = 0;
    uint32_t count = 0;
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        if (g_nodes[i].type == NYXFS_FREE) {
            continue;
        }
        if (is_seeded_bin_path(g_nodes[i].path)) {
            continue;
        }
        if (g_nodes[i].type == NYXFS_FILE &&
            (uint64_t)data_bytes + g_nodes[i].size > NYXFS_MAX_DATA) {
            kfree(entries);
            return -1;
        }
        entries[count].type   = (uint32_t)g_nodes[i].type;
        entries[count].size   = (uint32_t)g_nodes[i].size;
        entries[count].offset = data_bytes;
        fs_copy_path(entries[count].path, g_nodes[i].path);

        if (g_nodes[i].type == NYXFS_FILE) {
            data_bytes += (uint32_t)g_nodes[i].size;
        }
        count++;
    }

    uint32_t data_sectors = (data_bytes + ATA_SECTOR_SIZE - 1) / ATA_SECTOR_SIZE;
    header.entry_count    = count;
    header.data_bytes     = data_bytes;
    header.data_sectors   = data_sectors;

    uint8_t *payload = NULL;
    if (data_sectors > 0) {
        payload = (uint8_t *)kmalloc(data_sectors * ATA_SECTOR_SIZE);
        if (!payload) {
            kfree(entries);
            return -1;
        }
        memset(payload, 0, data_sectors * ATA_SECTOR_SIZE);

        uint32_t offset = 0;
        for (int i = 0; i < NYXFS_MAX_NODES; i++) {
            if (g_nodes[i].type == NYXFS_FREE || is_seeded_bin_path(g_nodes[i].path)) {
                continue;
            }
            if (g_nodes[i].type == NYXFS_FILE && g_nodes[i].size > 0 && g_nodes[i].data) {
                memcpy(payload + offset, g_nodes[i].data, g_nodes[i].size);
                offset += (uint32_t)g_nodes[i].size;
            }
        }
    }

    int rc = 0;
    if (ata_write_sectors(NYXFS_DISK_LBA, 1, &header) != 0) {
        rc = -1;
    } else if (ata_write_sectors(NYXFS_DISK_LBA + 1, NYXFS_TABLE_SECTORS, entries) != 0) {
        rc = -1;
    } else if (data_sectors > 0) {
        uint32_t written = 0;
        while (written < data_sectors) {
            uint8_t chunk = (uint8_t)((data_sectors - written > 64) ? 64 : (data_sectors - written));
            if (ata_write_sectors(NYXFS_DISK_LBA + 1 + NYXFS_TABLE_SECTORS + written,
                                  chunk, payload + written * ATA_SECTOR_SIZE) != 0) {
                rc = -1;
                break;
            }
            written += chunk;
        }
    }

    if (payload) {
        kfree(payload);
    }
    kfree(entries);
    return rc;
}

static int nyxfs_load_from_disk(void) {
    if (!ata_is_present()) {
        return -1;
    }

    nyxfs_disk_header_t header;
    if (ata_read_sectors(NYXFS_DISK_LBA, 1, &header) != 0) {
        return -1;
    }
    if (header.magic != NYXFS_DISK_MAGIC ||
        header.version != NYXFS_DISK_VERSION ||
        header.entry_count > NYXFS_MAX_NODES ||
        header.data_bytes > NYXFS_MAX_DATA) {
        return -1;
    }

    nyxfs_disk_entry_t *entries = (nyxfs_disk_entry_t *)kmalloc(
        NYXFS_MAX_NODES * sizeof(nyxfs_disk_entry_t));
    if (!entries) {
        return -1;
    }
    if (ata_read_sectors(NYXFS_DISK_LBA + 1, NYXFS_TABLE_SECTORS, entries) != 0) {
        kfree(entries);
        return -1;
    }

    uint8_t *payload = NULL;
    if (header.data_sectors > 0) {
        payload = (uint8_t *)kmalloc(header.data_sectors * ATA_SECTOR_SIZE);
        if (!payload) {
            kfree(entries);
            return -1;
        }
        uint32_t read = 0;
        while (read < header.data_sectors) {
            uint8_t chunk = (uint8_t)((header.data_sectors - read > 64) ? 64 : (header.data_sectors - read));
            if (ata_read_sectors(NYXFS_DISK_LBA + 1 + NYXFS_TABLE_SECTORS + read,
                                 chunk, payload + read * ATA_SECTOR_SIZE) != 0) {
                kfree(payload);
                kfree(entries);
                return -1;
            }
            read += chunk;
        }
    }

    size_t restored = 0;
    for (uint32_t i = 0; i < header.entry_count; i++) {
        nyxfs_disk_entry_t *e = &entries[i];
        e->path[NYXFS_MAX_PATH - 1] = '\0';
        if (e->path[0] != '/') {
            continue;
        }
        if (e->type == NYXFS_DIR) {
            if (find_node_idx(e->path) < 0) {
                (void)nyxfs_create(e->path, NYXFS_DIR);
            }
            restored++;
        } else if (e->type == NYXFS_FILE &&
                   payload &&
                   (uint64_t)e->offset + e->size <= header.data_bytes) {
            if (nyxfs_write(e->path, (const char *)(payload + e->offset), e->size) == 0) {
                restored++;
            }
        }
    }

    if (payload) {
        kfree(payload);
    }
    kfree(entries);

    g_loaded_from_disk = 1;
    g_restored_count   = restored;
    return 0;
}

int nyxfs_was_loaded_from_disk(void) {
    return g_loaded_from_disk;
}

size_t nyxfs_get_restored_count(void) {
    return g_restored_count;
}

static void seed_embedded_elf(void) {
    if (find_node_idx("/bin") < 0) {
        (void)nyxfs_create("/bin", NYXFS_DIR);
    }
    size_t s1 = (size_t)(embedded_hello_elf_end - embedded_hello_elf_start);
    size_t s2 = (size_t)(embedded_sysstat_elf_end - embedded_sysstat_elf_start);
    size_t s3 = (size_t)(embedded_nyxcat_elf_end - embedded_nyxcat_elf_start);
    if (s1 > 0) (void)nyxfs_write("/bin/hello.elf",   (const char *)embedded_hello_elf_start,   s1);
    if (s2 > 0) (void)nyxfs_write("/bin/sysstat.elf", (const char *)embedded_sysstat_elf_start, s2);
    if (s3 > 0) (void)nyxfs_write("/bin/nyxcat.elf",  (const char *)embedded_nyxcat_elf_start,  s3);
}

int nyxfs_init(void) {
    g_loaded_from_disk = 0;
    g_restored_count   = 0;

    for (size_t i = 0; i < NYXFS_MAX_NODES; i++) {
        g_nodes[i].type    = NYXFS_FREE;
        g_nodes[i].path[0] = '\0';
        g_nodes[i].data    = NULL;
        g_nodes[i].size    = 0;
    }

    static const char nyx_conf[] =
        "# Nyx OS v3.1 Privacy & Desktop Policy\n"
        "telemetry=disabled\n"
        "ambient_authority=false\n"
        "privacy_profile=strict\n"
        "default_caps=CAP_NONE\n"
        "ui_theme=crimson\n"
        "wallpaper=glow\n"
        "sound=enabled\n";

    static const char motd[] =
        "Welcome to Nyx OS v3.1 (CrixxLabs/nyx) - privacy by capability.\n";

    static const char readme[] =
        "NyxFS persists to ATA disk (run 'sync'). Live ISO uses RAM disk.\nTry: exec /bin/hello.elf\n";

    int ok = 1;
    if (ata_is_present() && nyxfs_load_from_disk() == 0) {
        /* Persisted image loaded cleanly - keep user edits across reboots! */
        seed_embedded_elf();
        return 0;
    }

    /* Fresh disk or no disk attached: populate defaults */
    ok &= (nyxfs_create("/etc", NYXFS_DIR) == 0);
    ok &= (nyxfs_create("/home", NYXFS_DIR) == 0);
    ok &= (nyxfs_create("/home/user", NYXFS_DIR) == 0);
    ok &= (nyxfs_write("/etc/nyx.conf", nyx_conf, fs_strlen(nyx_conf)) == 0);
    ok &= (nyxfs_write("/etc/motd", motd, fs_strlen(motd)) == 0);
    ok &= (nyxfs_write("/home/user/readme.txt", readme, fs_strlen(readme)) == 0);
    seed_embedded_elf();

    /* Format blank disk immediately so subsequent boots restore cleanly */
    if (ata_is_present()) {
        (void)nyxfs_sync();
    }

    return ok ? 0 : -1;
}
