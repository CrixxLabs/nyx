#ifndef NYX_NYXFS_H
#define NYX_NYXFS_H

#include <stdint.h>
#include <stddef.h>

#define NYXFS_MAX_NODES 96
#define NYXFS_MAX_PATH  96

typedef enum {
    NYXFS_FREE = 0,
    NYXFS_FILE,
    NYXFS_DIR
} nyxfs_type_t;

typedef struct nyxfs_node {
    nyxfs_type_t type;
    int32_t      parent_idx; /* -1 for direct children of '/' */
    char         path[NYXFS_MAX_PATH];
    char        *data;
    size_t       size;
} nyxfs_node_t;

int nyxfs_init(void);
void nyxfs_list(void);

/* Strict path normalization (handles '/', relative cwd, '.', '..', '//', trailing '/'). */
int nyxfs_resolve_path(const char *cwd, const char *input, char *out, size_t out_sz);

/* Core file & hierarchical directory ops */
int     nyxfs_is_dir(const char *path);
int     nyxfs_exists(const char *path);
int     nyxfs_mkdir(const char *path);
int     nyxfs_rmdir(const char *path);
int     nyxfs_rm(const char *path, int recursive);
int     nyxfs_listdir(const char *dir_path, int *out_indices, size_t max_out);

int64_t nyxfs_read(const char *path, char *buf, size_t max_len);
int64_t nyxfs_read_raw(const char *path, void *buf, size_t max_len);
int     nyxfs_write(const char *path, const char *data, size_t len);
int     nyxfs_create(const char *path, nyxfs_type_t type);
int     nyxfs_delete(const char *path);

/* Persistent ATA backing (LBA 2048+, supports NYXFS002 + seamless NYXFS001 migration). */
int    nyxfs_sync(void);
int    nyxfs_was_loaded_from_disk(void);
int    nyxfs_was_migrated_v1(void);
size_t nyxfs_get_restored_count(void);
const char *nyxfs_format_name(void);

const nyxfs_node_t *nyxfs_get_node(size_t index);

#endif /* NYX_NYXFS_H */
