#include "privacy.h"
#include "sched.h"
#include "caps.h"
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

/* --------------------------------------------------------------------------
 * 3-Layer Ghost Mode
 * -------------------------------------------------------------------------- */

void ghost_mode_set(int on) {
    int next = on ? 1 : 0;
    if (next == g_ghost_on) return;
    g_ghost_on = next;

    if (g_ghost_on) {
        /* Layer 1: Scheduler-wide immediate CAP_NET revocation on all non-ADMIN tasks */
        task_revoke_cap_all(CAP_NET);
        serial_print("[GHOST] Ghost Mode ENABLED - CAP_NET revoked on user tasks, E1000 TX blocked\n");
    } else {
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
 * Non-Blocking Live Permission Request Queue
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

int perm_consume_once(int pid, uint64_t cap) {
    for (int i = 0; i < 4; i++) {
        if (g_once[i].active && g_once[i].pid == pid && g_once[i].cap == cap) {
            g_once[i].active = 0;
            return 1;
        }
    }
    return 0;
}

void perm_resolve_allow_once(void) {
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
    perm_req_t *r = peek_mut();
    if (!r) return;
    if (!r->ghost_blocked && !ghost_mode_enabled()) {
        (void)task_grant_cap(r->pid, r->requested_cap);
        serial_print("[PERM] Allow Session pid=");
        serial_print_dec((uint64_t)r->pid);
        serial_print(" cap=");
        serial_print(caps_bit_name(r->requested_cap));
        serial_print("\n");
    }
    r->pending = 0;
}

void perm_resolve_deny(void) {
    perm_req_t *r = peek_mut();
    if (!r) return;
    serial_print("[PERM] Denied pid=");
    serial_print_dec((uint64_t)r->pid);
    serial_print(" cap=");
    serial_print(caps_bit_name(r->requested_cap));
    serial_print("\n");
    r->pending = 0;
}

void perm_trigger_demo(void) {
    perm_enqueue(99, "demo_probe", CAP_NET, "SYS_NET_PING (10.0.2.2)",
                 ghost_mode_enabled());
}
