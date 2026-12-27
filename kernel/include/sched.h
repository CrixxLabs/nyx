#ifndef NYX_SCHED_H
#define NYX_SCHED_H

#include <stdint.h>
#include <stddef.h>

#define MAX_TASKS          16
#define TASK_STACK_PAGES   2
#define USER_STACK_PAGES   2
#define MAX_USER_MAP_PAGES 16
#define SCHED_SLICE_TICKS  2

typedef enum {
    TASK_UNUSED = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_SLEEPING,
    TASK_DEAD
} task_state_t;

typedef enum {
    PERSONALITY_NYX_NATIVE = 0,
    PERSONALITY_COMPAT_POSIX
} task_personality_t;

typedef struct user_page_map {
    uint64_t virt;
    uint64_t phys;
} user_page_map_t;

typedef struct task {
    uint64_t           id;
    char               name[24];
    task_state_t       state;
    task_personality_t personality;
    uint64_t           pml4_phys;     /* Per-process CR3 physical address */
    uint64_t           rsp;
    uint64_t           stack_phys;
    uint64_t           stack_size;
    uint64_t           sleep_until_tick;
    uint64_t           run_ticks;
    uint64_t           switches;
    uint64_t           work_counter;
    uint64_t           caps;

    int                is_user;
    user_page_map_t    user_maps[MAX_USER_MAP_PAGES];
    size_t             user_map_count;
    uint64_t           user_rip;
    uint64_t           user_rsp;
    char               cmdline[32];

    void             (*entry)(void);
} task_t;

void sched_init(void);

int task_create(const char *name, void (*entry)(void));
int task_create_user(const char *name, const void *code_blob, size_t code_size, uint64_t caps);
int task_create_user_mapped(const char *name, uint64_t pml4_phys, uint64_t entry_rip,
                            const user_page_map_t *maps, size_t map_count,
                            uint64_t caps, const char *cmdline);

void task_sleep(uint64_t ticks);
void task_yield(void);
void task_exit(void);
int  task_kill(int pid);
void task_revoke_cap_all(uint64_t cap);
int  task_revoke_cap(int pid, uint64_t cap);
int  task_grant_cap(int pid, uint64_t cap);
void sched_on_tick(uint64_t current_tick);

void sched_inc_current_counter(void);
int sched_is_task_alive(int pid);
uint64_t sched_get_task_pml4(int pid);
const task_t *sched_get_current_task(void);
const task_t *sched_get_task_slot(size_t index);
const char *sched_state_name(task_state_t state);

#endif /* NYX_SCHED_H */
