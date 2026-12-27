#ifndef NYX_SPRING_H
#define NYX_SPRING_H

#include <stdint.h>

/* FPU-free critically damped spring in 16.16 fixed point (stepped at 120 Hz). */
typedef struct {
    int32_t pos;
    int32_t vel;
} spring_t;

static inline int32_t spring_from_int(int v) {
    return (int32_t)((int64_t)v << 16);
}

static inline int spring_to_int(const spring_t *s) {
    return (int)((s->pos + 32768) >> 16);
}

static inline void spring_init(spring_t *s, int initial) {
    s->pos = spring_from_int(initial);
    s->vel = 0;
}

static inline void spring_step(spring_t *s, int32_t target) {
    int64_t acc = 400LL * (target - s->pos) - 40LL * s->vel; /* critically damped */
    s->vel += (int32_t)(acc / 120);
    s->pos += s->vel / 120;
}

static inline int spring_is_active(spring_t *s, int32_t target) {
    int32_t dp = target - s->pos;
    if (dp < 0) dp = -dp;
    int32_t dv = s->vel;
    if (dv < 0) dv = -dv;
    if (dp <= 2048 && dv <= 8192) {
        s->pos = target;
        s->vel = 0;
        return 0;
    }
    return 1;
}

#endif /* NYX_SPRING_H */
