#include "privacy.h"
#include "sched.h"
#include "caps.h"
#include "net.h"
#include "idt.h"
#include "serial.h"

static int      g_ghost_on      = 0;
static uint64_t g_ghost_drops   = 0;
static int      g_desktop_mode  = 0;

static perm_req_t g_queue[PERM_QUEUE_MAX];

typedef struct once_grant {
    int      active;
    int      pid;
    uint64_t cap;
} once_grant_t;

static once_grant_t g_once[4];

static void p_copy(char *dst, const char *src, int cap) {
    int i = 0;
    while (src && src[i] != '\0' && i + 1 < cap) { dst[i] = src[i]; i++; }
    if (cap > 0) dst[i] = '\0';
}

static void p_append(char *dst, int cap, const char *s) {
    int i = 0;
    while (i < cap && dst[i] != '\0') i++;
    int j = 0;
    while (s && s[j] != '\0' && i + 1 < cap) { dst[i++] = s[j++]; }
    if (cap > 0) dst[i] = '\0';
}

/* --------------------------------------------------------------------------
 * 3-Layer Ghost Mode (+ E1000 RX/TX & PCI Bus Master hardware silence)
 * -------------------------------------------------------------------------- */

void ghost_mode_set(int on) {
    int next = on ? 1 : 0;
    if (next == g_ghost_on) return;
    g_ghost_on = next;

    if (g_ghost_on) {
        /* Layer 1: Scheduler-wide immediate CAP_NET revocation on all non-ADMIN tasks */
        task_revoke_cap_all(CAP_NET);
        /* Layer 3b: Disable E1000 RX/TX & PCI Command Register Bus Master bit */
        net_set_ghost_hw(1);
        serial_print("[GHOST] Ghost Mode ENABLED - CAP_NET revoked on user tasks, E1000 TX/RX + BusMaster disabled\n");
    } else {
        net_set_ghost_hw(0);
        /* Do NOT silently re-grant CAP_NET to revoked rogue tasks! */
        serial_print("[GHOST] Ghost Mode DISABLED (revoked task CAP_NET bits stay cleared)\n");
    }
}

int ghost_mode_enabled(void) {
    return g_ghost_on;
}

uint64_t ghost_dropped_packets(void) {
    return g_ghost_drops;
}

void ghost_record_drop(void) {
    g_ghost_drops++;
}

/* --------------------------------------------------------------------------
 * Non-Blocking Live Permission Request Queue (with 500 ms Anti-Clickjack)
 * -------------------------------------------------------------------------- */

void privacy_set_desktop_mode(int enabled) {
    g_desktop_mode = enabled ? 1 : 0;
}

int privacy_is_desktop_mode(void) {
    return g_desktop_mode;
}

void perm_enqueue(int pid, const char *task_name, uint64_t cap,
                  const char *reason, int ghost_blocked) {
    if (!g_desktop_mode) return;

    /* Deduplicate per (pid, cap) so looping tasks never spam modals */
    for (int i = 0; i < PERM_QUEUE_MAX; i++) {
        if (g_queue[i].pending &&
            g_queue[i].pid == pid &&
            g_queue[i].requested_cap == cap) {
            return;
        }
    }

    for (int i = 0; i < PERM_QUEUE_MAX; i++) {
        if (!g_queue[i].pending) {
            g_queue[i].pending       = 1;
            g_queue[i].pid           = pid;
            g_queue[i].requested_cap = cap;
            g_queue[i].ghost_blocked = ghost_blocked ? 1 : 0;
            g_queue[i].enqueued_tick = pit_get_ticks();
            p_copy(g_queue[i].task_name, task_name ? task_name : "task", (int)sizeof(g_queue[i].task_name));
            p_copy(g_queue[i].reason, reason ? reason : "syscall", (int)sizeof(g_queue[i].reason));
            return;
        }
    }
}

const perm_req_t *perm_peek(void) {
    for (int i = 0; i < PERM_QUEUE_MAX; i++) {
        if (g_queue[i].pending) return &g_queue[i];
    }
    return 0;
}

static perm_req_t *peek_mut(void) {
    for (int i = 0; i < PERM_QUEUE_MAX; i++) {
        if (g_queue[i].pending) return &g_queue[i];
    }
    return 0;
}

int perm_is_guard_active(uint64_t *out_remaining_ms) {
    const perm_req_t *r = perm_peek();
    if (!r) return 0;
    uint64_t elapsed = pit_get_ticks() - r->enqueued_tick;
    if (elapsed < PERM_GUARD_TICKS) {
        if (out_remaining_ms) *out_remaining_ms = (PERM_GUARD_TICKS - elapsed) * 10ULL;
        return 1;
    }
    if (out_remaining_ms) *out_remaining_ms = 0;
    return 0;
}

int perm_consume_once(int pid, uint64_t cap) {
    for (int i = 0; i < 4; i++) {
        if (g_once[i].active && g_once[i].pid == pid && g_once[i].cap == cap) {
            g_once[i].active = 0;
            return 1;
        }
    }
    return 0;
}

void perm_revoke_pid_grants(int pid) {
    for (int i = 0; i < 4; i++) {
        if (g_once[i].active && g_once[i].pid == pid) {
            g_once[i].active = 0;
        }
    }
    for (int i = 0; i < PERM_QUEUE_MAX; i++) {
        if (g_queue[i].pending && g_queue[i].pid == pid) {
            g_queue[i].pending = 0;
        }
    }
}

void perm_resolve_allow_once(void) {
    if (perm_is_guard_active(0)) return;
    perm_req_t *r = peek_mut();
    if (!r) return;
    if (!r->ghost_blocked && !ghost_mode_enabled()) {
        for (int i = 0; i < 4; i++) {
            if (!g_once[i].active) {
                g_once[i].active = 1;
                g_once[i].pid    = r->pid;
                g_once[i].cap    = r->requested_cap;
                break;
            }
        }
        serial_print("[PERM] Allow Once pid=");
        serial_print_dec((uint64_t)r->pid);
        serial_print(" cap=");
        serial_print(caps_bit_name(r->requested_cap));
        serial_print("\n");
    }
    r->pending = 0;
}

void perm_resolve_allow_session(void) {
    if (perm_is_guard_active(0)) return;
    perm_req_t *r = peek_mut();
    if (!r) return;
    if (!r->ghost_blocked && !ghost_mode_enabled()) {
        (void)task_grant_cap(r->pid, r->requested_cap);
        serial_print("[PERM] While Open (granted) pid=");
        serial_print_dec((uint64_t)r->pid);
        serial_print(" cap=");
        serial_print(caps_bit_name(r->requested_cap));
        serial_print("\n");
    }
    r->pending = 0;
}

void perm_resolve_deny(void) {
    if (perm_is_guard_active(0)) return;
    perm_req_t *r = peek_mut();
    if (!r) return;
    serial_print("[PERM] Denied pid=");
    serial_print_dec((uint64_t)r->pid);
    serial_print(" cap=");
    serial_print(caps_bit_name(r->requested_cap));
    serial_print("\n");
    r->pending = 0;
}

int perm_get_active_pill(char *buf, size_t max_len, int *out_pid, uint64_t *out_cap) {
    if (!buf || max_len == 0) return 0;
    buf[0] = '\0';

    for (size_t i = 1; i < MAX_TASKS; i++) {
        const task_t *t = sched_get_task_slot(i);
        if (!t || !t->is_user) continue;
        if (t->state != TASK_RUNNING && t->state != TASK_READY && t->state != TASK_SLEEPING) continue;
        if (t->caps & CAP_NET) {
            p_copy(buf, t->name, (int)max_len);
            p_append(buf, (int)max_len, " - NET");
            if (out_pid) *out_pid = (int)t->id;
            if (out_cap) *out_cap = CAP_NET;
            return 1;
        }
        if (t->caps & CAP_FS_WRITE) {
            p_copy(buf, t->name, (int)max_len);
            p_append(buf, (int)max_len, " - FSW");
            if (out_pid) *out_pid = (int)t->id;
            if (out_cap) *out_cap = CAP_FS_WRITE;
            return 1;
        }
    }
    return 0;
}

void perm_trigger_demo(void) {
    perm_enqueue(99, "demo_probe", CAP_NET, "SYS_NET_PING (10.0.2.2)",
                 ghost_mode_enabled());
}
