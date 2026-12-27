#include "nyxfs.h"
#include "ata.h"
#include "heap.h"
#include "framebuffer.h"
#include "serial.h"

/* On-disk layout starting at 1 MiB offset (LBA 2048+) */
#define NYXFS_DISK_LBA       2048U
#define NYXFS_DISK_MAGIC_V1  0x4E59584653303031ULL /* "NYXFS001" */
#define NYXFS_DISK_MAGIC_V2  0x4E59584653303032ULL /* "NYXFS002" */
#define NYXFS_DISK_VERSION_1 1U
#define NYXFS_DISK_VERSION_2 2U
#define NYXFS_V1_MAX_NODES   64U
#define NYXFS_V1_MAX_PATH    64U
#define NYXFS_V1_TABLE_SECS  16U /* 64 * 128 B */
#define NYXFS_V2_TABLE_SECS  24U /* 96 * 128 B */
#define NYXFS_MAX_DATA       (64U * 1024U)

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
    char     path[NYXFS_V1_MAX_PATH];
    uint8_t  pad[128 - 16 - NYXFS_V1_MAX_PATH];
} __attribute__((packed)) nyxfs_v1_entry_t;

typedef struct {
    uint32_t type;
    uint32_t size;
    uint32_t offset;
    int32_t  parent_idx;
    char     path[NYXFS_MAX_PATH];
    uint8_t  pad[128 - 16 - NYXFS_MAX_PATH];
} __attribute__((packed)) nyxfs_v2_entry_t;

extern void *memcpy(void *restrict dest, const void *restrict src, size_t n);
extern void *memset(void *s, int c, size_t n);

extern const uint8_t embedded_hello_elf_start[];
extern const uint8_t embedded_hello_elf_end[];
extern const uint8_t embedded_sysstat_elf_start[];
extern const uint8_t embedded_sysstat_elf_end[];
extern const uint8_t embedded_nyxcat_elf_start[];
extern const uint8_t embedded_nyxcat_elf_end[];
extern const uint8_t embedded_mallory_elf_start[];
extern const uint8_t embedded_mallory_elf_end[];

static nyxfs_node_t g_nodes[NYXFS_MAX_NODES];
static int          g_loaded_from_disk = 0;
static int          g_migrated_v1      = 0;
static size_t       g_restored_count   = 0;

static size_t fs_strlen(const char *s) {
    size_t n = 0;
    while (s && s[n] != '\0') n++;
    return n;
}

static int fs_streq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++; b++;
    }
    return (*a == '\0' && *b == '\0');
}

static int fs_starts(const char *s, const char *p) {
    if (!s || !p) return 0;
    while (*p) {
        if (*s != *p) return 0;
        s++; p++;
    }
    return 1;
}

static void fs_copy_path(char *dst, const char *src) {
    size_t i = 0;
    while (i + 1 < NYXFS_MAX_PATH && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int is_seeded_bin_path(const char *path) {
    return (fs_streq(path, "/bin/hello.elf") ||
            fs_streq(path, "/bin/sysstat.elf") ||
            fs_streq(path, "/bin/nyxcat.elf") ||
            fs_streq(path, "/bin/mallory.elf"));
}

static void get_parent_path(const char *path, char out[NYXFS_MAX_PATH]) {
    if (!path || fs_streq(path, "/")) {
        out[0] = '/'; out[1] = '\0';
        return;
    }
    int last_slash = 0;
    for (int i = 0; path[i] != '\0'; i++) {
        if (path[i] == '/') last_slash = i;
    }
    if (last_slash == 0) {
        out[0] = '/'; out[1] = '\0';
        return;
    }
    for (int i = 0; i < last_slash && i + 1 < NYXFS_MAX_PATH; i++) {
        out[i] = path[i];
    }
    out[last_slash] = '\0';
}

/* --------------------------------------------------------------------------
 * Strict Path Normalizer
 * Handles leading '/', relative cwd, '.', '..', duplicate '//', trailing '/'.
 * -------------------------------------------------------------------------- */

int nyxfs_resolve_path(const char *cwd, const char *input, char *out, size_t out_sz) {
    if (!out || out_sz < 2) return -1;
    if (!input || input[0] == '\0') {
        if (!cwd || cwd[0] != '/') { out[0] = '/'; out[1] = '\0'; return 0; }
        size_t l = fs_strlen(cwd);
        if (l >= out_sz) return -1;
        memcpy(out, cwd, l + 1);
        return 0;
    }

    char raw[NYXFS_MAX_PATH * 2];
    size_t rp = 0;
    if (input[0] == '/') {
        raw[rp++] = '/';
    } else {
        const char *base = (cwd && cwd[0] == '/') ? cwd : "/";
        for (size_t i = 0; base[i] != '\0' && rp + 2 < sizeof(raw); i++) {
            raw[rp++] = base[i];
        }
        if (rp == 0 || raw[rp - 1] != '/') raw[rp++] = '/';
    }
    for (size_t i = 0; input[i] != '\0'; i++) {
        if (rp + 1 >= sizeof(raw)) return -1;
        raw[rp++] = input[i];
    }
    raw[rp] = '\0';

    /* Split segments, resolving '.' and '..' cleanly */
    char segs[16][32];
    int depth = 0;
    size_t i = 0;
    while (raw[i] != '\0') {
        while (raw[i] == '/') i++;
        if (raw[i] == '\0') break;

        char part[32];
        size_t pi = 0;
        while (raw[i] != '\0' && raw[i] != '/') {
            if (pi + 1 >= sizeof(part)) return -1;
            part[pi++] = raw[i++];
        }
        part[pi] = '\0';

        if (fs_streq(part, ".")) {
            continue;
        } else if (fs_streq(part, "..")) {
            if (depth > 0) depth--;
        } else {
            if (depth >= 16) return -1;
            size_t pl = fs_strlen(part);
            memcpy(segs[depth], part, pl + 1);
            depth++;
        }
    }

    if (depth == 0) {
        out[0] = '/'; out[1] = '\0';
        return 0;
    }

    size_t op = 0;
    for (int d = 0; d < depth; d++) {
        if (op + 1 >= out_sz) return -1;
        out[op++] = '/';
        for (size_t k = 0; segs[d][k] != '\0'; k++) {
            if (op + 1 >= out_sz) return -1;
            out[op++] = segs[d][k];
        }
    }
    out[op] = '\0';
    return 0;
}

static int find_node_idx(const char *path) {
    if (!path || path[0] != '/') return -1;
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        if (g_nodes[i].type != NYXFS_FREE && fs_streq(g_nodes[i].path, path)) {
            return i;
        }
    }
    return -1;
}

static int alloc_node_slot(void) {
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        if (g_nodes[i].type == NYXFS_FREE) return i;
    }
    return -1;
}

static void refresh_parents(void) {
    char par[NYXFS_MAX_PATH];
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        if (g_nodes[i].type == NYXFS_FREE) continue;
        get_parent_path(g_nodes[i].path, par);
        g_nodes[i].parent_idx = fs_streq(par, "/") ? -1 : find_node_idx(par);
    }
}

int nyxfs_exists(const char *path) {
    if (!path) return 0;
    if (fs_streq(path, "/")) return 1;
    return (find_node_idx(path) >= 0) ? 1 : 0;
}

int nyxfs_is_dir(const char *path) {
    if (!path) return 0;
    if (fs_streq(path, "/")) return 1;
    int idx = find_node_idx(path);
    return (idx >= 0 && g_nodes[idx].type == NYXFS_DIR) ? 1 : 0;
}

static void ensure_parent_dirs(const char *path) {
    char par[NYXFS_MAX_PATH];
    get_parent_path(path, par);
    if (fs_streq(par, "/")) return;
    if (find_node_idx(par) < 0) {
        ensure_parent_dirs(par);
        (void)nyxfs_create(par, NYXFS_DIR);
    }
}

int nyxfs_create(const char *path, nyxfs_type_t type) {
    if (!path || path[0] != '/' || fs_streq(path, "/") || fs_strlen(path) >= NYXFS_MAX_PATH) {
        return -1;
    }
    if (type != NYXFS_FILE && type != NYXFS_DIR) return -1;
    if (find_node_idx(path) >= 0) return -1;

    char par[NYXFS_MAX_PATH];
    get_parent_path(path, par);
    if (!fs_streq(par, "/")) {
        int pidx = find_node_idx(par);
        if (pidx < 0 || g_nodes[pidx].type != NYXFS_DIR) {
            return -1; /* Parent missing or is a file */
        }
    }

    int slot = alloc_node_slot();
    if (slot < 0) return -1;

    g_nodes[slot].type       = type;
    g_nodes[slot].parent_idx = fs_streq(par, "/") ? -1 : find_node_idx(par);
    fs_copy_path(g_nodes[slot].path, path);
    g_nodes[slot].data       = NULL;
    g_nodes[slot].size       = 0;
    return 0;
}

int nyxfs_mkdir(const char *path) {
    if (!path || path[0] != '/' || fs_streq(path, "/")) return -1;
    if (find_node_idx(path) >= 0) return -1;
    return nyxfs_create(path, NYXFS_DIR);
}

static int dir_has_children(const char *dir_path) {
    char prefix[NYXFS_MAX_PATH + 2];
    size_t dl = fs_strlen(dir_path);
    memcpy(prefix, dir_path, dl);
    if (dl == 0 || prefix[dl - 1] != '/') prefix[dl++] = '/';
    prefix[dl] = '\0';

    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        if (g_nodes[i].type == NYXFS_FREE) continue;
        if (fs_starts(g_nodes[i].path, prefix)) return 1;
    }
    return 0;
}

int nyxfs_listdir(const char *dir_path, int *out_indices, size_t max_out) {
    if (!dir_path || !out_indices || max_out == 0) return 0;
    char norm[NYXFS_MAX_PATH];
    if (nyxfs_resolve_path("/", dir_path, norm, sizeof(norm)) != 0) return -1;
    if (!nyxfs_is_dir(norm)) return -1;

    int is_root = fs_streq(norm, "/");
    size_t dl = fs_strlen(norm);
    size_t found = 0;

    for (int i = 0; i < NYXFS_MAX_NODES && found < max_out; i++) {
        if (g_nodes[i].type == NYXFS_FREE) continue;
        const char *p = g_nodes[i].path;
        if (is_root) {
            /* Direct child of '/' has no slash after index 0 */
            int slash = 0;
            for (size_t k = 1; p[k] != '\0'; k++) {
                if (p[k] == '/') { slash = 1; break; }
            }
            if (!slash) out_indices[found++] = i;
        } else {
            if (fs_starts(p, norm) && p[dl] == '/') {
                int slash = 0;
                for (size_t k = dl + 1; p[k] != '\0'; k++) {
                    if (p[k] == '/') { slash = 1; break; }
                }
                if (!slash) out_indices[found++] = i;
            }
        }
    }
    return (int)found;
}

int nyxfs_write(const char *path, const char *data, size_t len) {
    if (!path || path[0] != '/' || fs_streq(path, "/") || fs_strlen(path) >= NYXFS_MAX_PATH) {
        return -1;
    }

    int idx = find_node_idx(path);
    if (idx < 0) {
        if (nyxfs_create(path, NYXFS_FILE) != 0) return -1;
        idx = find_node_idx(path);
        if (idx < 0) return -1;
    }
    if (g_nodes[idx].type != NYXFS_FILE) return -1;

    char *new_buf = NULL;
    if (len > 0) {
        new_buf = (char *)kmalloc(len + 1);
        if (!new_buf) return -1;
        if (data) memcpy(new_buf, data, len);
        new_buf[len] = '\0';
    }
    if (g_nodes[idx].data) kfree(g_nodes[idx].data);
    g_nodes[idx].data = new_buf;
    g_nodes[idx].size = len;
    return 0;
}

int64_t nyxfs_read(const char *path, char *buf, size_t max_len) {
    if (!path || !buf || max_len == 0) return -1;
    int idx = find_node_idx(path);
    if (idx < 0 || g_nodes[idx].type != NYXFS_FILE) return -1;

    size_t to_copy = g_nodes[idx].size;
    if (to_copy >= max_len) to_copy = max_len - 1;
    if (to_copy > 0 && g_nodes[idx].data) memcpy(buf, g_nodes[idx].data, to_copy);
    buf[to_copy] = '\0';
    return (int64_t)to_copy;
}

int64_t nyxfs_read_raw(const char *path, void *buf, size_t max_len) {
    if (!path || !buf || max_len == 0) return -1;
    int idx = find_node_idx(path);
    if (idx < 0 || g_nodes[idx].type != NYXFS_FILE) return -1;
    size_t size = g_nodes[idx].size;
    if (size > max_len) return -1;
    if (size > 0 && g_nodes[idx].data) memcpy(buf, g_nodes[idx].data, size);
    return (int64_t)size;
}

int nyxfs_rmdir(const char *path) {
    if (!path || fs_streq(path, "/")) return -1;
    int idx = find_node_idx(path);
    if (idx < 0 || g_nodes[idx].type != NYXFS_DIR) return -1;
    if (dir_has_children(path)) return -2; /* Non-empty */
    g_nodes[idx].type    = NYXFS_FREE;
    g_nodes[idx].path[0] = '\0';
    g_nodes[idx].data    = NULL;
    g_nodes[idx].size    = 0;
    return 0;
}

int nyxfs_rm(const char *path, int recursive) {
    if (!path || fs_streq(path, "/")) return -1;
    int idx = find_node_idx(path);
    if (idx < 0) return -1;

    if (g_nodes[idx].type == NYXFS_DIR) {
        if (!recursive) return nyxfs_rmdir(path);
        char prefix[NYXFS_MAX_PATH + 2];
        size_t dl = fs_strlen(path);
        memcpy(prefix, path, dl);
        prefix[dl++] = '/';
        prefix[dl] = '\0';
        for (int i = 0; i < NYXFS_MAX_NODES; i++) {
            if (g_nodes[i].type == NYXFS_FREE) continue;
            if (fs_starts(g_nodes[i].path, prefix)) {
                if (g_nodes[i].data) kfree(g_nodes[i].data);
                g_nodes[i].type = NYXFS_FREE;
                g_nodes[i].path[0] = '\0';
                g_nodes[i].data = NULL;
                g_nodes[i].size = 0;
            }
        }
    }

    if (g_nodes[idx].data) kfree(g_nodes[idx].data);
    g_nodes[idx].type    = NYXFS_FREE;
    g_nodes[idx].path[0] = '\0';
    g_nodes[idx].data    = NULL;
    g_nodes[idx].size    = 0;
    return 0;
}

int nyxfs_delete(const char *path) {
    return nyxfs_rm(path, 0);
}

const nyxfs_node_t *nyxfs_get_node(size_t index) {
    if (index >= NYXFS_MAX_NODES) return NULL;
    return &g_nodes[index];
}

void nyxfs_list(void) {
    fb_set_colors(NYX_COLOR_CRIMSON, NYX_COLOR_OBSIDIAN);
    fb_print("  TYPE  SIZE      PATH\n");
    fb_set_colors(NYX_COLOR_TEXT, NYX_COLOR_OBSIDIAN);
    serial_print("  TYPE  SIZE      PATH\n");

    for (size_t i = 0; i < NYXFS_MAX_NODES; i++) {
        if (g_nodes[i].type == NYXFS_FREE) continue;
        const char *type_str = (g_nodes[i].type == NYXFS_DIR) ? "DIR " : "FILE";
        fb_print("  "); fb_print(type_str); fb_print("  ");
        fb_print_dec(g_nodes[i].size); fb_print(" B      ");
        fb_print(g_nodes[i].path); fb_print("\n");
        serial_print("  "); serial_print(type_str); serial_print("  ");
        serial_print_dec(g_nodes[i].size); serial_print(" B      ");
        serial_print(g_nodes[i].path); serial_print("\n");
    }
}

/* --------------------------------------------------------------------------
 * Persistent ATA Backing (NYXFS002 + Backward-Compatible NYXFS001 Migration)
 * -------------------------------------------------------------------------- */

int nyxfs_sync(void) {
    if (!ata_is_present()) return -1;
    refresh_parents();

    nyxfs_disk_header_t header;
    memset(&header, 0, sizeof(header));
    header.magic   = NYXFS_DISK_MAGIC_V2;
    header.version = NYXFS_DISK_VERSION_2;

    nyxfs_v2_entry_t *entries = (nyxfs_v2_entry_t *)kmalloc(
        NYXFS_MAX_NODES * sizeof(nyxfs_v2_entry_t));
    if (!entries) return -1;
    memset(entries, 0, NYXFS_MAX_NODES * sizeof(nyxfs_v2_entry_t));

    uint32_t data_bytes = 0, count = 0;
    for (int i = 0; i < NYXFS_MAX_NODES; i++) {
        if (g_nodes[i].type == NYXFS_FREE || is_seeded_bin_path(g_nodes[i].path)) continue;
        if (g_nodes[i].type == NYXFS_FILE &&
            (uint64_t)data_bytes + g_nodes[i].size > NYXFS_MAX_DATA) {
            kfree(entries);
            return -1;
        }
        entries[count].type       = (uint32_t)g_nodes[i].type;
        entries[count].size       = (uint32_t)g_nodes[i].size;
        entries[count].offset     = data_bytes;
        entries[count].parent_idx = g_nodes[i].parent_idx;
        fs_copy_path(entries[count].path, g_nodes[i].path);
        if (g_nodes[i].type == NYXFS_FILE) data_bytes += (uint32_t)g_nodes[i].size;
        count++;
    }

    uint32_t data_sectors = (data_bytes + ATA_SECTOR_SIZE - 1) / ATA_SECTOR_SIZE;
    header.entry_count  = count;
    header.data_bytes   = data_bytes;
    header.data_sectors = data_sectors;

    uint8_t *payload = NULL;
    if (data_sectors > 0) {
        payload = (uint8_t *)kmalloc(data_sectors * ATA_SECTOR_SIZE);
        if (!payload) { kfree(entries); return -1; }
        memset(payload, 0, data_sectors * ATA_SECTOR_SIZE);
        uint32_t offset = 0;
        for (int i = 0; i < NYXFS_MAX_NODES; i++) {
            if (g_nodes[i].type == NYXFS_FREE || is_seeded_bin_path(g_nodes[i].path)) continue;
            if (g_nodes[i].type == NYXFS_FILE && g_nodes[i].size > 0 && g_nodes[i].data) {
                memcpy(payload + offset, g_nodes[i].data, g_nodes[i].size);
                offset += (uint32_t)g_nodes[i].size;
            }
        }
    }

    int rc = 0;
    if (ata_write_sectors(NYXFS_DISK_LBA, 1, &header) != 0) rc = -1;
    else if (ata_write_sectors(NYXFS_DISK_LBA + 1, NYXFS_V2_TABLE_SECS, entries) != 0) rc = -1;
    else if (data_sectors > 0) {
        uint32_t written = 0;
        while (written < data_sectors) {
            uint8_t chunk = (uint8_t)((data_sectors - written > 64) ? 64 : (data_sectors - written));
            if (ata_write_sectors(NYXFS_DISK_LBA + 1 + NYXFS_V2_TABLE_SECS + written,
                                  chunk, payload + written * ATA_SECTOR_SIZE) != 0) {
                rc = -1; break;
            }
            written += chunk;
        }
    }

    if (payload) kfree(payload);
    kfree(entries);
    return rc;
}

static int nyxfs_load_from_disk(void) {
    if (!ata_is_present()) return -1;

    nyxfs_disk_header_t header;
    if (ata_read_sectors(NYXFS_DISK_LBA, 1, &header) != 0) return -1;

    int is_v2 = (header.magic == NYXFS_DISK_MAGIC_V2 && header.version == NYXFS_DISK_VERSION_2);
    int is_v1 = (header.magic == NYXFS_DISK_MAGIC_V1 && header.version == NYXFS_DISK_VERSION_1);
    if (!is_v2 && !is_v1) return -1;
    if (header.data_bytes > NYXFS_MAX_DATA) return -1;
    if (is_v2 && header.entry_count > NYXFS_MAX_NODES) return -1;
    if (is_v1 && header.entry_count > NYXFS_V1_MAX_NODES) return -1;

    uint32_t tbl_secs = is_v2 ? NYXFS_V2_TABLE_SECS : NYXFS_V1_TABLE_SECS;
    uint8_t *tbl_raw = (uint8_t *)kmalloc(tbl_secs * ATA_SECTOR_SIZE);
    if (!tbl_raw) return -1;
    if (ata_read_sectors(NYXFS_DISK_LBA + 1, (uint8_t)tbl_secs, tbl_raw) != 0) {
        kfree(tbl_raw); return -1;
    }

    uint8_t *payload = NULL;
    if (header.data_sectors > 0) {
        payload = (uint8_t *)kmalloc(header.data_sectors * ATA_SECTOR_SIZE);
        if (!payload) { kfree(tbl_raw); return -1; }
        uint32_t read = 0;
        while (read < header.data_sectors) {
            uint8_t chunk = (uint8_t)((header.data_sectors - read > 64) ? 64 : (header.data_sectors - read));
            if (ata_read_sectors(NYXFS_DISK_LBA + 1 + tbl_secs + read,
                                 chunk, payload + read * ATA_SECTOR_SIZE) != 0) {
                kfree(payload); kfree(tbl_raw); return -1;
            }
            read += chunk;
        }
    }

    size_t restored = 0;
    /* Pass 1: directories first (ensures parents exist before files) */
    for (uint32_t i = 0; i < header.entry_count; i++) {
        const char *path = is_v2 ? ((nyxfs_v2_entry_t *)tbl_raw)[i].path
                                 : ((nyxfs_v1_entry_t *)tbl_raw)[i].path;
        uint32_t type = is_v2 ? ((nyxfs_v2_entry_t *)tbl_raw)[i].type
                              : ((nyxfs_v1_entry_t *)tbl_raw)[i].type;
        if (type == NYXFS_DIR && path[0] == '/') {
            ensure_parent_dirs(path);
            if (find_node_idx(path) < 0) (void)nyxfs_create(path, NYXFS_DIR);
            restored++;
        }
    }
    /* Pass 2: files */
    for (uint32_t i = 0; i < header.entry_count; i++) {
        uint32_t type = is_v2 ? ((nyxfs_v2_entry_t *)tbl_raw)[i].type
                              : ((nyxfs_v1_entry_t *)tbl_raw)[i].type;
        uint32_t size = is_v2 ? ((nyxfs_v2_entry_t *)tbl_raw)[i].size
                              : ((nyxfs_v1_entry_t *)tbl_raw)[i].size;
        uint32_t off  = is_v2 ? ((nyxfs_v2_entry_t *)tbl_raw)[i].offset
                              : ((nyxfs_v1_entry_t *)tbl_raw)[i].offset;
        const char *path = is_v2 ? ((nyxfs_v2_entry_t *)tbl_raw)[i].path
                                 : ((nyxfs_v1_entry_t *)tbl_raw)[i].path;
        if (type == NYXFS_FILE && path[0] == '/' && payload &&
            (uint64_t)off + size <= header.data_bytes) {
            ensure_parent_dirs(path);
            if (nyxfs_write(path, (const char *)(payload + off), size) == 0) restored++;
        }
    }

    if (payload) kfree(payload);
    kfree(tbl_raw);

    refresh_parents();
    g_loaded_from_disk = 1;
    g_restored_count   = restored;
    if (is_v1) {
        g_migrated_v1 = 1;
        /* Safely upgrade disk image in-place to NYXFS002 preserving all user files */
        (void)nyxfs_sync();
    }
    return 0;
}

int nyxfs_was_loaded_from_disk(void) { return g_loaded_from_disk; }
int nyxfs_was_migrated_v1(void)      { return g_migrated_v1; }
size_t nyxfs_get_restored_count(void){ return g_restored_count; }
const char *nyxfs_format_name(void)  { return "NYXFS002"; }

static void seed_embedded_elf(void) {
    if (find_node_idx("/bin") < 0) (void)nyxfs_create("/bin", NYXFS_DIR);
    size_t s1 = (size_t)(embedded_hello_elf_end - embedded_hello_elf_start);
    size_t s2 = (size_t)(embedded_sysstat_elf_end - embedded_sysstat_elf_start);
    size_t s3 = (size_t)(embedded_nyxcat_elf_end - embedded_nyxcat_elf_start);
    size_t s4 = (size_t)(embedded_mallory_elf_end - embedded_mallory_elf_start);
    if (s1 > 0) (void)nyxfs_write("/bin/hello.elf",   (const char *)embedded_hello_elf_start,   s1);
    if (s2 > 0) (void)nyxfs_write("/bin/sysstat.elf", (const char *)embedded_sysstat_elf_start, s2);
    if (s3 > 0) (void)nyxfs_write("/bin/nyxcat.elf",  (const char *)embedded_nyxcat_elf_start,  s3);
    if (s4 > 0) (void)nyxfs_write("/bin/mallory.elf", (const char *)embedded_mallory_elf_start, s4);
}

int nyxfs_init(void) {
    g_loaded_from_disk = 0;
    g_migrated_v1      = 0;
    g_restored_count   = 0;

    for (size_t i = 0; i < NYXFS_MAX_NODES; i++) {
        g_nodes[i].type       = NYXFS_FREE;
        g_nodes[i].parent_idx = -1;
        g_nodes[i].path[0]    = '\0';
        g_nodes[i].data       = NULL;
        g_nodes[i].size       = 0;
    }

    static const char nyx_conf[] =
        "# Nyx OS v4.1 Privacy & Desktop Policy\n"
        "telemetry=disabled\n"
        "ambient_authority=false\n"
        "privacy_profile=strict\n"
        "default_caps=CAP_NONE\n"
        "ui_theme=crimson\n"
        "wallpaper=glow\n"
        "sound=enabled\n"
        "net_gate=1\n";

    static const char motd[] =
        "Welcome to Nyx OS v4.1 (CrixxLabs/nyx) - Hardening & Unspoofable Privacy.\n";

    static const char readme[] =
        "NyxFS v2 (NYXFS002) supports nested dirs! Try: pwd, cd, mkdir, tree, ls /etc | wc\n";

    if (ata_is_present() && nyxfs_load_from_disk() == 0) {
        seed_embedded_elf();
        return 0;
    }

    int ok = 1;
    ok &= (nyxfs_create("/etc", NYXFS_DIR) == 0);
    ok &= (nyxfs_create("/home", NYXFS_DIR) == 0);
    ok &= (nyxfs_create("/home/user", NYXFS_DIR) == 0);
    ok &= (nyxfs_write("/etc/nyx.conf", nyx_conf, fs_strlen(nyx_conf)) == 0);
    ok &= (nyxfs_write("/etc/motd", motd, fs_strlen(motd)) == 0);
    ok &= (nyxfs_write("/home/user/readme.txt", readme, fs_strlen(readme)) == 0);
    seed_embedded_elf();

    if (ata_is_present()) (void)nyxfs_sync();
    return ok ? 0 : -1;
}
