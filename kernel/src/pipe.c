#include <stdint.h>
#include <stddef.h>
#include "pipe.h"

typedef struct nyx_pipe {
    int    used;
    int    read_open;
    int    write_open;
    size_t head;
    size_t tail;
    size_t count;
    char   buf[PIPE_BUF_SIZE];
} nyx_pipe_t;

static nyx_pipe_t g_pipes[PIPE_MAX_COUNT];

int pipe_alloc(void) {
    for (int i = 0; i < PIPE_MAX_COUNT; i++) {
        if (!g_pipes[i].used) {
            g_pipes[i].used       = 1;
            g_pipes[i].read_open  = 1;
            g_pipes[i].write_open = 1;
            g_pipes[i].head       = 0;
            g_pipes[i].tail       = 0;
            g_pipes[i].count      = 0;
            return i;
        }
    }
    return -1;
}

int64_t pipe_write(int id, const char *buf, size_t len) {
    if (id < 0 || id >= PIPE_MAX_COUNT || !g_pipes[id].used || !g_pipes[id].write_open || !buf) {
        return -1;
    }
    nyx_pipe_t *p = &g_pipes[id];
    size_t written = 0;
    while (written < len && p->count < PIPE_BUF_SIZE) {
        p->buf[p->head] = buf[written++];
        p->head = (p->head + 1) % PIPE_BUF_SIZE;
        p->count++;
    }
    return (int64_t)written;
}

int64_t pipe_read(int id, char *buf, size_t max_len) {
    if (id < 0 || id >= PIPE_MAX_COUNT || !g_pipes[id].used || !g_pipes[id].read_open || !buf) {
        return -1;
    }
    nyx_pipe_t *p = &g_pipes[id];
    if (p->count == 0) {
        return p->write_open ? -2 : 0; /* 0 = clean EOF */
    }
    size_t read_n = 0;
    while (read_n < max_len && p->count > 0) {
        buf[read_n++] = p->buf[p->tail];
        p->tail = (p->tail + 1) % PIPE_BUF_SIZE;
        p->count--;
    }
    return (int64_t)read_n;
}

void pipe_close_write(int id) {
    if (id >= 0 && id < PIPE_MAX_COUNT && g_pipes[id].used) {
        g_pipes[id].write_open = 0;
    }
}

void pipe_close_read(int id) {
    if (id >= 0 && id < PIPE_MAX_COUNT && g_pipes[id].used) {
        g_pipes[id].read_open = 0;
    }
}

void pipe_free(int id) {
    if (id >= 0 && id < PIPE_MAX_COUNT) {
        g_pipes[id].used       = 0;
        g_pipes[id].read_open  = 0;
        g_pipes[id].write_open = 0;
        g_pipes[id].head       = 0;
        g_pipes[id].tail       = 0;
        g_pipes[id].count      = 0;
    }
}

int pipe_selftest(void) {
    int id = pipe_alloc();
    if (id < 0) return -1;

    /* Force wrap-around near the end of the 4096-byte ring buffer */
    char fill[3800];
    for (size_t i = 0; i < sizeof(fill); i++) fill[i] = 'X';
    if (pipe_write(id, fill, sizeof(fill)) != (int64_t)sizeof(fill)) { pipe_free(id); return -2; }

    char drain[3800];
    if (pipe_read(id, drain, sizeof(drain)) != (int64_t)sizeof(drain)) { pipe_free(id); return -3; }

    /* Now head=3800, tail=3800: writing 500 bytes wraps past 4096! */
    char msg[500];
    for (size_t i = 0; i < sizeof(msg); i++) msg[i] = (char)('A' + (i % 26));
    if (pipe_write(id, msg, sizeof(msg)) != (int64_t)sizeof(msg)) { pipe_free(id); return -4; }
    pipe_close_write(id);

    char out[500];
    if (pipe_read(id, out, sizeof(out)) != (int64_t)sizeof(out)) { pipe_free(id); return -5; }
    for (size_t i = 0; i < sizeof(msg); i++) {
        if (out[i] != msg[i]) { pipe_free(id); return -6; }
    }

    /* EOF check */
    if (pipe_read(id, out, 16) != 0) { pipe_free(id); return -7; }
    pipe_free(id);
    return 0;
}
