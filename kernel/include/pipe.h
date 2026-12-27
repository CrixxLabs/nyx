#ifndef NYX_PIPE_H
#define NYX_PIPE_H

#include <stdint.h>
#include <stddef.h>

#define PIPE_MAX_COUNT 8
#define PIPE_BUF_SIZE  4096

int     pipe_alloc(void);
int64_t pipe_write(int id, const char *buf, size_t len);
int64_t pipe_read(int id, char *buf, size_t max_len);
void    pipe_close_write(int id);
void    pipe_close_read(int id);
void    pipe_free(int id);

int     pipe_selftest(void);

#endif /* NYX_PIPE_H */
