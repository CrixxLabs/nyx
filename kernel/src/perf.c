#include "perf.h"
#include "idt.h"
#include "serial.h"

static uint64_t g_tsc_per_us = 2000; /* Safe fallback until calibrated (2 GHz) */

typedef struct perf_hist {
    uint32_t bins[PERF_BUCKETS];
    uint32_t count;
    uint64_t sum_us;
    uint64_t max_us;
} perf_hist_t;

static perf_hist_t g_comp_hist;
static perf_hist_t g_pres_hist;
static perf_hist_t g_inp_hist;

static uint32_t g_frames      = 0;
static uint32_t g_missed      = 0;
static uint64_t g_dirty_px    = 0;
static uint64_t g_idle_us     = 0;
static uint64_t g_win_start_us = 0;

static volatile uint64_t g_pending_input_us = 0;

static inline uint64_t rdtsc(void) {
    uint32_t lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

uint64_t perf_now_tsc(void) {
    return rdtsc();
}

uint64_t perf_tsc_to_us(uint64_t delta_tsc) {
    if (g_tsc_per_us == 0) return 0;
    return delta_tsc / g_tsc_per_us;
}

uint64_t perf_tsc_per_us(void) {
    return g_tsc_per_us;
}

uint64_t perf_now_us(void) {
    return perf_tsc_to_us(rdtsc());
}

static void hist_reset(perf_hist_t *h) {
    for (uint32_t i = 0; i < PERF_BUCKETS; i++) h->bins[i] = 0;
    h->count  = 0;
    h->sum_us = 0;
    h->max_us = 0;
}

static void hist_add(perf_hist_t *h, uint64_t us) {
    uint32_t idx = (uint32_t)(us / PERF_BUCKET_US);
    if (idx >= PERF_BUCKETS) idx = PERF_BUCKETS - 1;
    h->bins[idx]++;
    h->count++;
    h->sum_us += us;
    if (us > h->max_us) h->max_us = us;
}

static uint64_t hist_percentile_us(const perf_hist_t *h, uint32_t pct) {
    if (h->count == 0) return 0;
    uint32_t target = (h->count * pct + 99U) / 100U;
    if (target == 0) target = 1;
    uint32_t acc = 0;
    for (uint32_t i = 0; i < PERF_BUCKETS; i++) {
        acc += h->bins[i];
        if (acc >= target) {
            return (uint64_t)i * PERF_BUCKET_US;
        }
    }
    return (uint64_t)(PERF_BUCKETS - 1) * PERF_BUCKET_US;
}

static void buf_append(char *dst, int cap, int *pos, const char *s) {
    while (s && *s && *pos + 1 < cap) {
        dst[(*pos)++] = *s++;
    }
    dst[*pos] = '\0';
}

static void buf_append_dec(char *dst, int cap, int *pos, uint64_t val) {
    char tmp[21];
    int n = 0;
    if (val == 0) {
        if (*pos + 1 < cap) dst[(*pos)++] = '0';
        dst[*pos] = '\0';
        return;
    }
    while (val > 0 && n < 20) {
        tmp[n++] = (char)('0' + (val % 10));
        val /= 10;
    }
    while (n > 0 && *pos + 1 < cap) {
        dst[(*pos)++] = tmp[--n];
    }
    dst[*pos] = '\0';
}

void perf_init(void) {
    /* Calibrate TSC rate against 10 PIT ticks (100 ms @ 100 Hz) */
    uint64_t t0 = pit_get_ticks();
    while (pit_get_ticks() == t0) {
        __asm__ volatile ("pause");
    }
    uint64_t start_tick = pit_get_ticks();
    uint64_t start_tsc  = rdtsc();
    while (pit_get_ticks() - start_tick < 10) {
        __asm__ volatile ("pause");
    }
    uint64_t end_tsc = rdtsc();
    uint64_t delta   = end_tsc - start_tsc;
    uint64_t per_us  = delta / 100000ULL;
    if (per_us >= 100 && per_us <= 20000) {
        g_tsc_per_us = per_us;
    }

    hist_reset(&g_comp_hist);
    hist_reset(&g_pres_hist);
    hist_reset(&g_inp_hist);
    g_frames       = 0;
    g_missed       = 0;
    g_dirty_px     = 0;
    g_idle_us      = 0;
    g_win_start_us = perf_now_us();

    serial_print("[OK] perf telemetry online (tsc_per_us=");
    serial_print_dec(g_tsc_per_us);
    serial_print(", 128x250us histograms)\n");
}

void perf_mark_input_irq(void) {
    if (g_pending_input_us == 0) {
        g_pending_input_us = perf_now_us();
    }
}

void perf_record_frame(uint64_t comp_us, uint64_t present_us, uint64_t dirty_px, uint32_t missed) {
    hist_add(&g_comp_hist, comp_us);
    hist_add(&g_pres_hist, present_us);
    g_frames++;
    g_missed   += missed;
    g_dirty_px += dirty_px;

    uint64_t inp = g_pending_input_us;
    if (inp != 0) {
        uint64_t now = perf_now_us();
        g_pending_input_us = 0;
        if (now >= inp) {
            hist_add(&g_inp_hist, now - inp);
        }
    }
}

void perf_add_idle_us(uint64_t idle_us) {
    g_idle_us += idle_us;
}

void perf_tick(void) {
    /* Pump async COM1 ring buffer non-blockingly each loop iteration */
    serial_tx_pump(32);

    uint64_t now = perf_now_us();
    if (g_win_start_us == 0) {
        g_win_start_us = now;
        return;
    }
    uint64_t elapsed = now - g_win_start_us;
    if (elapsed < 1000000ULL) {
        return;
    }

    uint64_t comp_avg = (g_comp_hist.count > 0) ? (g_comp_hist.sum_us / g_comp_hist.count) : 0;
    uint64_t comp_p95 = hist_percentile_us(&g_comp_hist, 95);
    uint64_t comp_p99 = hist_percentile_us(&g_comp_hist, 99);
    uint64_t comp_max = g_comp_hist.max_us;
    uint64_t pres_p99 = hist_percentile_us(&g_pres_hist, 99);
    uint64_t inp_p95_ms = hist_percentile_us(&g_inp_hist, 95) / 1000ULL;
    uint64_t idle_pct = (elapsed > 0) ? ((g_idle_us * 100ULL) / elapsed) : 0;
    if (idle_pct > 100) idle_pct = 100;

    char line[256];
    int pos = 0;
    line[0] = '\0';
    buf_append(line, (int)sizeof(line), &pos, "PERF frames=");
    buf_append_dec(line, (int)sizeof(line), &pos, g_frames);
    buf_append(line, (int)sizeof(line), &pos, " comp_us_avg=");
    buf_append_dec(line, (int)sizeof(line), &pos, comp_avg);
    buf_append(line, (int)sizeof(line), &pos, " p95=");
    buf_append_dec(line, (int)sizeof(line), &pos, comp_p95);
    buf_append(line, (int)sizeof(line), &pos, " p99=");
    buf_append_dec(line, (int)sizeof(line), &pos, comp_p99);
    buf_append(line, (int)sizeof(line), &pos, " max=");
    buf_append_dec(line, (int)sizeof(line), &pos, comp_max);
    buf_append(line, (int)sizeof(line), &pos, " present_us_p99=");
    buf_append_dec(line, (int)sizeof(line), &pos, pres_p99);
    buf_append(line, (int)sizeof(line), &pos, " input_ms_p95=");
    buf_append_dec(line, (int)sizeof(line), &pos, inp_p95_ms);
    buf_append(line, (int)sizeof(line), &pos, " dirty_px=");
    buf_append_dec(line, (int)sizeof(line), &pos, g_dirty_px);
    buf_append(line, (int)sizeof(line), &pos, " missed=");
    buf_append_dec(line, (int)sizeof(line), &pos, g_missed);
    buf_append(line, (int)sizeof(line), &pos, " idle_pct=");
    buf_append_dec(line, (int)sizeof(line), &pos, idle_pct);
    buf_append(line, (int)sizeof(line), &pos, "\n");

    serial_async_write(line);

    hist_reset(&g_comp_hist);
    hist_reset(&g_pres_hist);
    hist_reset(&g_inp_hist);
    g_frames       = 0;
    g_missed       = 0;
    g_dirty_px     = 0;
    g_idle_us      = 0;
    g_win_start_us = now;
}

#ifdef NYX_DEBUG_PERF
static int      g_drag_on       = 0;
static uint64_t g_drag_start_us = 0;
static int      g_drag_base_x   = 260;
static int      g_drag_base_y   = 140;

void perf_drag_start(int start_x, int start_y) {
    g_drag_on       = 1;
    g_drag_start_us = perf_now_us();
    g_drag_base_x   = start_x;
    g_drag_base_y   = start_y;
    serial_async_write("[PERF] perfdrag started (10s deterministic window drag)\n");
}

int perf_drag_active(void) {
    return g_drag_on;
}

int perf_drag_step(int *out_x, int *out_y) {
    if (!g_drag_on) return 0;
    uint64_t elapsed_ms = (perf_now_us() - g_drag_start_us) / 1000ULL;
    if (elapsed_ms >= 10000ULL) {
        g_drag_on = 0;
        serial_async_write("[PERF] perfdrag complete (10s)\n");
        return 0;
    }

    /* Deterministic smooth Lissajous/triangle wave path (no FPU) */
    uint32_t tx = (uint32_t)((elapsed_ms / 8ULL) % 600U);
    int dx = (tx < 300U) ? (int)tx : (int)(600U - tx);
    uint32_t ty = (uint32_t)((elapsed_ms / 12ULL) % 240U);
    int dy = (ty < 120U) ? (int)ty : (int)(240U - ty);

    if (out_x) *out_x = g_drag_base_x + dx - 120;
    if (out_y) *out_y = g_drag_base_y + dy - 40;
    return 1;
}
#endif
