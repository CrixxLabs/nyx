#ifndef NYX_PERF_H
#define NYX_PERF_H

#include <stdint.h>

/* Fixed 128-bucket histograms, 250 us per bucket (last bucket 127 = >= 31750 us overflow) */
#define PERF_BUCKETS      128U
#define PERF_BUCKET_US    250U

/* Calibrates TSC against PIT (call after sti). */
void perf_init(void);

/* High-resolution monotonic clock helpers (TSC-backed with PIT fallback). */
uint64_t perf_now_tsc(void);
uint64_t perf_now_us(void);
uint64_t perf_tsc_to_us(uint64_t delta_tsc);
uint64_t perf_tsc_per_us(void);

/* Timestamp input IRQ (mouse/keyboard) for input-to-present latency tracking. */
void perf_mark_input_irq(void);

/* Record frame metrics (composite time, VRAM present time, damaged pixels, missed budget). */
void perf_record_frame(uint64_t comp_us, uint64_t present_us, uint64_t dirty_px, uint32_t missed);

/* Accumulate idle CPU time spent in hlt during current 1-second window. */
void perf_add_idle_us(uint64_t idle_us);

/* Called from desktop loop; emits one PERF line per second via async COM1 ring buffer. */
void perf_tick(void);

/* Deterministic 10-second window drag replay (debug builds only via NYX_DEBUG_PERF). */
#ifdef NYX_DEBUG_PERF
void perf_drag_start(int start_x, int start_y);
int  perf_drag_active(void);
int  perf_drag_step(int *out_x, int *out_y);
#else
static inline void perf_drag_start(int start_x, int start_y) { (void)start_x; (void)start_y; }
static inline int  perf_drag_active(void) { return 0; }
static inline int  perf_drag_step(int *out_x, int *out_y) { (void)out_x; (void)out_y; return 0; }
#endif

#endif /* NYX_PERF_H */
