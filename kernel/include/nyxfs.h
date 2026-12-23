#ifndef NYX_NYXFS_H
#define NYX_NYXFS_H

#include <stdint.h>
#include <stddef.h>

#define NYXFS_MAX_NODES 64
#define NYXFS_MAX_PATH  64

typedef enum {
    NYXFS_FREE = 0,
    NYXFS_FILE,
    NYXFS_DIR
} nyxfs_type_t;

typedef struct nyxfs_node {
    nyxfs_type_t type;
    char         path[NYXFS_MAX_PATH];
    char        *data;
    size_t       size;
} nyxfs_node_t;

int nyxfs_init(void);
void nyxfs_list(void);
int64_t nyxfs_read(const char *path, char *buf, size_t max_len);
int64_t nyxfs_read_raw(const char *path, void *buf, size_t max_len);
int nyxfs_write(const char *path, const char *data, size_t len);
int nyxfs_create(const char *path, nyxfs_type_t type);
int nyxfs_delete(const char *path);

/* Persistent ATA backing (LBA 2048+). Returns 0 on success, -1 if no disk. */
int nyxfs_sync(void);
int nyxfs_was_loaded_from_disk(void);
size_t nyxfs_get_restored_count(void);

const nyxfs_node_t *nyxfs_get_node(size_t index);

#endif /* NYX_NYXFS_H */
