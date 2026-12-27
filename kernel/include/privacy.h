#ifndef NYX_PRIVACY_H
#define NYX_PRIVACY_H

#include <stdint.h>

/* 3-Layer Ghost Mode Kill-Switch */
void     ghost_mode_set(int on);
int      ghost_mode_enabled(void);
uint64_t ghost_dropped_packets(void);
void     ghost_record_drop(void);

/* Non-Blocking Live Permission Request Queue (zero deadlock!) */
#define PERM_QUEUE_MAX 4

typedef struct perm_req {
    int      pending;
    int      pid;
    char     task_name[24];
    uint64_t requested_cap;
    char     reason[48];
    int      ghost_blocked; /* 1 = non-grantable notice because Ghost Mode is ON */
} perm_req_t;

void privacy_set_desktop_mode(int enabled);
int  privacy_is_desktop_mode(void);

/* Called from capability gate on denial; never blocks! */
void perm_enqueue(int pid, const char *task_name, uint64_t cap,
                  const char *reason, int ghost_blocked);

/* Peek front pending request (NULL if none). */
const perm_req_t *perm_peek(void);

/* Actions invoked by floating Permission Request modal buttons */
void perm_resolve_allow_once(void);
void perm_resolve_allow_session(void);
void perm_resolve_deny(void);

/* Consumes a one-shot grant matching (pid, cap), returning 1 if permitted. */
int  perm_consume_once(int pid, uint64_t cap);

/* Demo trigger for interactive modal testing (independent of boot selftest) */
void perm_trigger_demo(void);

#endif /* NYX_PRIVACY_H */
