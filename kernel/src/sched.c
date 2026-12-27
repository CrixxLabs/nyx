#include "sched.h"
#include "pmm.h"
#include "vmm.h"
#include "hardening.h"
#include "privacy.h"
#include "gdt.h"
#include "syscall.h"
#include "caps.h"
#include "idt.h"

#define USER_CODE_BASE      0x0000000000400000ULL
#define USER_STACK_BASE     0x0000000000800000ULL
#define ELF_USER_STACK_BASE 0x0000000000B00000ULL
#define USER_SLOT_STRIDE    0x0000000000010000ULL

extern void *memcpy(void *restrict dest, const void *restrict src, size_t n);
extern void switch_context(uint64_t *old_rsp, uint64_t new_rsp);
extern void enter_usermode(uint64_t user_rip, uint64_t user_rsp);

static task_t   g_tasks[MAX_TASKS];
static size_t   g_current_idx     = 0;
static uint64_t g_next_pid        = 1;
static uint64_t g_slice_remaining = SCHED_SLICE_TICKS;
static int      g_sched_enabled   = 0;

static inline uint64_t irq_save_disable(void) {
    uint64_t rflags;
    __asm__ volatile ("pushfq\n\tpopq %0\n\tcli" : "=r"(rflags) : : "memory");
    return rflags;
}

static inline void irq_restore(uint64_t rflags) {
    __asm__ volatile ("pushq %0\n\tpopfq" : : "r"(rflags) : "memory", "cc");
}

static void copy_name(char *dst, const char *src, size_t max_len) {
    size_t i = 0;
    if (!src) { dst[0] = '\0'; return; }
    while (i + 1 < max_len && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void update_kernel_stack_targets(const task_t *t) {
    if (t && t->stack_phys != 0) {
        uint64_t ktop = t->stack_phys + pmm_get_hhdm_offset() + t->stack_size;
        gdt_set_tss_rsp0(ktop);
        syscall_set_kernel_rsp(ktop);
    }
}

static void free_task_resources(task_t *t) {
    uint64_t k_pml4 = vmm_get_kernel_pml4();

    if (t->id > 0) {
        /* Auto-revoke any Allow Once / While Open grants when task exits/reclaims */
        perm_revoke_pid_grants((int)t->id);
        t->caps &= ~CAP_ALL_USER;
    }

    if (t->is_user && t->pml4_phys != 0) {
        /* 1. Unmap and free all leaf physical pages belonging to this process */
        for (size_t i = 0; i < t->user_map_count; i++) {
            if (t->user_maps[i].phys != 0) {
                vmm_unmap_page(t->pml4_phys, t->user_maps[i].virt);
                pmm_free_page((void *)t->user_maps[i].phys);
                t->user_maps[i].virt = 0;
                t->user_maps[i].phys = 0;
            }
        }
        t->user_map_count = 0;

        /* 2. Free lower-half intermediate page tables and the isolated PML4 itself */
        if (t->pml4_phys != k_pml4) {
            vmm_destroy_user_pml4(t->pml4_phys);
        }
        t->pml4_phys = 0;
    }

    if (t->stack_phys != 0) {
        for (size_t p = 0; p < TASK_STACK_PAGES; p++) {
            pmm_free_page((void *)(t->stack_phys + p * PAGE_SIZE));
        }
        t->stack_phys = 0;
        t->stack_size = 0;
    }
}

static size_t find_or_recycle_slot(void) {
    for (size_t i = 1; i < MAX_TASKS; i++) {
        if (g_tasks[i].state == TASK_UNUSED) return i;
    }
    for (size_t i = 1; i < MAX_TASKS; i++) {
        if (g_tasks[i].state == TASK_DEAD) {
            free_task_resources(&g_tasks[i]);
            g_tasks[i].state = TASK_UNUSED;
            return i;
        }
    }
    return MAX_TASKS;
}

static void setup_initial_kernel_frame(task_t *t, void (*trampoline)(void)) {
    uint64_t stack_top = t->stack_phys + pmm_get_hhdm_offset() + t->stack_size;
    uint64_t *sp = (uint64_t *)stack_top;

    *(--sp) = 0;
    *(--sp) = (uint64_t)trampoline;
    *(--sp) = 0; /* rbp */
    *(--sp) = 0; /* rbx */
    *(--sp) = 0; /* r12 */
    *(--sp) = 0; /* r13 */
    *(--sp) = 0; /* r14 */
    *(--sp) = 0; /* r15 */

    t->rsp = (uint64_t)sp;
}

static void task_entry_trampoline(void) {
    task_t *self = &g_tasks[g_current_idx];
    update_kernel_stack_targets(self);

    if (self->is_user) {
        enter_usermode(self->user_rip, self->user_rsp);
        task_exit();
    }

    __asm__ volatile ("sti");
    if (self->entry) self->entry();
    task_exit();
}

static void sched_pick_and_switch(void) {
    size_t old_idx  = g_current_idx;
    size_t next_idx = old_idx;

    for (size_t offset = 1; offset <= MAX_TASKS; offset++) {
        size_t candidate = (old_idx + offset) % MAX_TASKS;
        if (g_tasks[candidate].state == TASK_READY) {
            next_idx = candidate;
            break;
        }
    }

    if (next_idx == old_idx) {
        if (g_tasks[old_idx].state == TASK_READY) {
            g_tasks[old_idx].state = TASK_RUNNING;
        }
        return;
    }

    if (g_tasks[old_idx].state == TASK_RUNNING) {
        g_tasks[old_idx].state = TASK_READY;
    }

    uint64_t old_pml4 = g_tasks[old_idx].pml4_phys;
    uint64_t new_pml4 = g_tasks[next_idx].pml4_phys;

    g_current_idx = next_idx;
    g_tasks[next_idx].state = TASK_RUNNING;
    g_tasks[next_idx].switches++;
    g_slice_remaining = SCHED_SLICE_TICKS;

    /* Real hardware CR3 isolation: only flush TLB when address space changes */
    if (new_pml4 != 0 && new_pml4 != old_pml4) {
        vmm_switch_pml4(new_pml4);
    }

    update_kernel_stack_targets(&g_tasks[next_idx]);
    switch_context(&g_tasks[old_idx].rsp, g_tasks[next_idx].rsp);
}

void sched_init(void) {
    for (size_t i = 0; i < MAX_TASKS; i++) {
        g_tasks[i].id               = 0;
        g_tasks[i].name[0]          = '\0';
        g_tasks[i].state            = TASK_UNUSED;
        g_tasks[i].personality      = PERSONALITY_NYX_NATIVE;
        g_tasks[i].pml4_phys        = 0;
        g_tasks[i].rsp              = 0;
        g_tasks[i].stack_phys       = 0;
        g_tasks[i].stack_size       = 0;
        g_tasks[i].sleep_until_tick = 0;
        g_tasks[i].run_ticks        = 0;
        g_tasks[i].switches         = 0;
        g_tasks[i].work_counter     = 0;
        g_tasks[i].caps             = CAP_NONE;
        g_tasks[i].is_user          = 0;
        g_tasks[i].user_map_count   = 0;
        g_tasks[i].user_rip         = 0;
        g_tasks[i].user_rsp         = 0;
        g_tasks[i].cmdline[0]       = '\0';
        g_tasks[i].entry            = NULL;
    }

    g_tasks[0].id          = 0;
    copy_name(g_tasks[0].name, "idle/shell", sizeof(g_tasks[0].name));
    g_tasks[0].state       = TASK_RUNNING;
    g_tasks[0].personality = PERSONALITY_NYX_NATIVE;
    g_tasks[0].pml4_phys   = vmm_get_kernel_pml4();
    g_tasks[0].switches    = 1;
    g_tasks[0].caps        = CAP_ADMIN | CAP_ALL_USER;
    g_tasks[0].is_user     = 0;

    g_current_idx     = 0;
    g_next_pid        = 1;
    g_slice_remaining = SCHED_SLICE_TICKS;
    g_sched_enabled   = 1;
}

int task_create(const char *name, void (*entry)(void)) {
    if (!g_sched_enabled || !entry) return -1;

    uint64_t flags = irq_save_disable();
    size_t slot = find_or_recycle_slot();
    if (slot == MAX_TASKS) {
        irq_restore(flags);
        return -1;
    }

    void *stack_phys_ptr = pmm_alloc_pages(TASK_STACK_PAGES);
    if (!stack_phys_ptr) {
        irq_restore(flags);
        return -1;
    }

    task_t *t = &g_tasks[slot];
    uint64_t pid = g_next_pid++;
    t->id               = pid;
    copy_name(t->name, name, sizeof(t->name));
    t->state            = TASK_READY;
    t->personality      = PERSONALITY_NYX_NATIVE;
    t->pml4_phys        = vmm_get_kernel_pml4();
    t->stack_phys       = (uint64_t)stack_phys_ptr;
    t->stack_size       = (uint64_t)TASK_STACK_PAGES * PAGE_SIZE;
    t->sleep_until_tick = 0;
    t->run_ticks        = 0;
    t->switches         = 0;
    t->work_counter     = 0;
    t->caps             = CAP_ADMIN | CAP_ALL_USER;
    t->is_user          = 0;
    t->user_map_count   = 0;
    t->user_rip         = 0;
    t->user_rsp         = 0;
    t->cmdline[0]       = '\0';
    t->entry            = entry;

    setup_initial_kernel_frame(t, task_entry_trampoline);

    irq_restore(flags);
    return (int)pid;
}

int task_create_user(const char *name, const void *code_blob, size_t code_size, uint64_t caps) {
    if (!g_sched_enabled || !code_blob || code_size == 0 || code_size > PAGE_SIZE) {
        return -1;
    }

    uint64_t flags = irq_save_disable();
    size_t slot = find_or_recycle_slot();
    if (slot == MAX_TASKS) {
        irq_restore(flags);
        return -1;
    }

    uint64_t user_pml4 = vmm_create_user_pml4();
    if (user_pml4 == 0) {
        irq_restore(flags);
        return -1;
    }

    uint64_t code_virt  = USER_CODE_BASE;
    uint64_t stack_virt = USER_STACK_BASE;

    void *kstack_phys = pmm_alloc_pages(TASK_STACK_PAGES);
    void *ucode_phys  = pmm_alloc_page();
    void *ustack_phys = pmm_alloc_pages(USER_STACK_PAGES);
    if (!kstack_phys || !ucode_phys || !ustack_phys) {
        if (kstack_phys) {
            for (size_t p = 0; p < TASK_STACK_PAGES; p++) {
                pmm_free_page((void *)((uint64_t)kstack_phys + p * PAGE_SIZE));
            }
        }
        if (ucode_phys) pmm_free_page(ucode_phys);
        if (ustack_phys) {
            for (size_t p = 0; p < USER_STACK_PAGES; p++) {
                pmm_free_page((void *)((uint64_t)ustack_phys + p * PAGE_SIZE));
            }
        }
        vmm_destroy_user_pml4(user_pml4);
        irq_restore(flags);
        return -1;
    }

    memcpy((void *)((uint64_t)ucode_phys + pmm_get_hhdm_offset()), code_blob, code_size);

    if (vmm_map_page(user_pml4, code_virt, (uint64_t)ucode_phys,
                     VMM_FLAG_PRESENT | VMM_FLAG_USER) != 0) {
        goto fail_blob;
    }

    uint64_t stack_flags = VMM_FLAG_PRESENT | VMM_FLAG_WRITE | VMM_FLAG_USER |
                           (hardening_has_nx() ? VMM_FLAG_NX : 0);
    for (size_t p = 0; p < USER_STACK_PAGES; p++) {
        if (vmm_map_page(user_pml4,
                         stack_virt + p * PAGE_SIZE,
                         (uint64_t)ustack_phys + p * PAGE_SIZE,
                         stack_flags) != 0) {
            goto fail_blob;
        }
    }

    task_t *t = &g_tasks[slot];
    uint64_t pid = g_next_pid++;
    t->id               = pid;
    copy_name(t->name, name, sizeof(t->name));
    t->state            = TASK_READY;
    t->personality      = PERSONALITY_NYX_NATIVE;
    t->pml4_phys        = user_pml4;
    t->stack_phys       = (uint64_t)kstack_phys;
    t->stack_size       = (uint64_t)TASK_STACK_PAGES * PAGE_SIZE;
    t->sleep_until_tick = 0;
    t->run_ticks        = 0;
    t->switches         = 0;
    t->work_counter     = 0;
    t->caps             = caps;
    t->is_user          = 1;
    t->user_map_count   = 0;
    t->user_maps[t->user_map_count++] = (user_page_map_t){ code_virt, (uint64_t)ucode_phys };
    for (size_t p = 0; p < USER_STACK_PAGES; p++) {
        t->user_maps[t->user_map_count++] = (user_page_map_t){
            stack_virt + p * PAGE_SIZE,
            (uint64_t)ustack_phys + p * PAGE_SIZE
        };
    }
    t->user_rip         = code_virt;
    t->user_rsp         = stack_virt + ((uint64_t)USER_STACK_PAGES * PAGE_SIZE);
    t->entry            = NULL;

    setup_initial_kernel_frame(t, task_entry_trampoline);

    irq_restore(flags);
    return (int)pid;

fail_blob:
    vmm_destroy_user_pml4(user_pml4);
    for (size_t p = 0; p < USER_STACK_PAGES; p++) {
        pmm_free_page((void *)((uint64_t)ustack_phys + p * PAGE_SIZE));
    }
    pmm_free_page(ucode_phys);
    for (size_t p = 0; p < TASK_STACK_PAGES; p++) {
        pmm_free_page((void *)((uint64_t)kstack_phys + p * PAGE_SIZE));
    }
    irq_restore(flags);
    return -1;
}

int task_create_user_mapped(const char *name, uint64_t pml4_phys, uint64_t entry_rip,
                            const user_page_map_t *maps, size_t map_count,
                            uint64_t caps, const char *cmdline) {
    if (!g_sched_enabled || pml4_phys == 0 || !maps || map_count == 0 ||
        map_count + USER_STACK_PAGES > MAX_USER_MAP_PAGES) {
        return -1;
    }

    uint64_t flags = irq_save_disable();
    size_t slot = find_or_recycle_slot();
    if (slot == MAX_TASKS) {
        irq_restore(flags);
        return -1;
    }

    /* Every process has its own isolated CR3, so stack lives cleanly at ELF_USER_STACK_BASE */
    uint64_t stack_virt = ELF_USER_STACK_BASE;

    void *kstack_phys = pmm_alloc_pages(TASK_STACK_PAGES);
    void *ustack_phys = pmm_alloc_pages(USER_STACK_PAGES);
    if (!kstack_phys || !ustack_phys) {
        if (kstack_phys) {
            for (size_t p = 0; p < TASK_STACK_PAGES; p++) {
                pmm_free_page((void *)((uint64_t)kstack_phys + p * PAGE_SIZE));
            }
        }
        if (ustack_phys) {
            for (size_t p = 0; p < USER_STACK_PAGES; p++) {
                pmm_free_page((void *)((uint64_t)ustack_phys + p * PAGE_SIZE));
            }
        }
        irq_restore(flags);
        return -1;
    }

    uint64_t stack_flags = VMM_FLAG_PRESENT | VMM_FLAG_WRITE | VMM_FLAG_USER |
                           (hardening_has_nx() ? VMM_FLAG_NX : 0);
    for (size_t p = 0; p < USER_STACK_PAGES; p++) {
        if (vmm_map_page(pml4_phys,
                         stack_virt + p * PAGE_SIZE,
                         (uint64_t)ustack_phys + p * PAGE_SIZE,
                         stack_flags) != 0) {
            for (size_t q = 0; q < USER_STACK_PAGES; q++) {
                pmm_free_page((void *)((uint64_t)ustack_phys + q * PAGE_SIZE));
            }
            for (size_t q = 0; q < TASK_STACK_PAGES; q++) {
                pmm_free_page((void *)((uint64_t)kstack_phys + q * PAGE_SIZE));
            }
            irq_restore(flags);
            return -1;
        }
    }

    task_t *t = &g_tasks[slot];
    uint64_t pid = g_next_pid++;
    t->id               = pid;
    copy_name(t->name, name, sizeof(t->name));
    t->state            = TASK_READY;
    t->personality      = PERSONALITY_NYX_NATIVE;
    t->pml4_phys        = pml4_phys;
    t->stack_phys       = (uint64_t)kstack_phys;
    t->stack_size       = (uint64_t)TASK_STACK_PAGES * PAGE_SIZE;
    t->sleep_until_tick = 0;
    t->run_ticks        = 0;
    t->switches         = 0;
    t->work_counter     = 0;
    t->caps             = caps;
    t->is_user          = 1;
    t->user_map_count   = 0;
    for (size_t i = 0; i < map_count; i++) {
        t->user_maps[t->user_map_count++] = maps[i];
    }
    for (size_t p = 0; p < USER_STACK_PAGES; p++) {
        t->user_maps[t->user_map_count++] = (user_page_map_t){
            stack_virt + p * PAGE_SIZE,
            (uint64_t)ustack_phys + p * PAGE_SIZE
        };
    }
    t->user_rip         = entry_rip;
    t->user_rsp         = stack_virt + ((uint64_t)USER_STACK_PAGES * PAGE_SIZE);
    copy_name(t->cmdline, cmdline ? cmdline : "", sizeof(t->cmdline));
    t->entry            = NULL;

    setup_initial_kernel_frame(t, task_entry_trampoline);

    irq_restore(flags);
    return (int)pid;
}

void task_sleep(uint64_t ticks) {
    if (!g_sched_enabled || ticks == 0) {
        task_yield();
        return;
    }

    uint64_t flags = irq_save_disable();
    g_tasks[g_current_idx].sleep_until_tick = pit_get_ticks() + ticks;
    g_tasks[g_current_idx].state            = TASK_SLEEPING;
    sched_pick_and_switch();
    irq_restore(flags);
}

void task_yield(void) {
    if (!g_sched_enabled) return;
    uint64_t flags = irq_save_disable();
    sched_pick_and_switch();
    irq_restore(flags);
}

void task_exit(void) {
    __asm__ volatile ("cli");
    if (g_current_idx == 0) {
        for (;;) __asm__ volatile ("hlt");
    }

    g_tasks[g_current_idx].state = TASK_DEAD;
    if (g_tasks[g_current_idx].id > 0) {
        perm_revoke_pid_grants((int)g_tasks[g_current_idx].id);
        g_tasks[g_current_idx].caps &= ~CAP_ALL_USER;
    }
    for (;;) {
        sched_pick_and_switch();
        __asm__ volatile ("sti; hlt; cli");
    }
}

int task_kill(int pid) {
    if (!g_sched_enabled || pid <= 0) {
        return -1; /* Never kill Task 0 (idle/shell) */
    }
    uint64_t flags = irq_save_disable();
    for (size_t i = 1; i < MAX_TASKS; i++) {
        if ((int)g_tasks[i].id == pid &&
            g_tasks[i].state != TASK_UNUSED &&
            g_tasks[i].state != TASK_DEAD) {
            if (i == g_current_idx) {
                irq_restore(flags);
                return -1;
            }
            g_tasks[i].state = TASK_DEAD;
            perm_revoke_pid_grants(pid);
            g_tasks[i].caps &= ~CAP_ALL_USER;
            irq_restore(flags);
            return 0;
        }
    }
    irq_restore(flags);
    return -1;
}

void task_revoke_cap_all(uint64_t cap) {
    uint64_t flags = irq_save_disable();
    for (size_t i = 0; i < MAX_TASKS; i++) {
        if (g_tasks[i].state != TASK_UNUSED && !(g_tasks[i].caps & CAP_ADMIN)) {
            g_tasks[i].caps &= ~cap;
        }
    }
    irq_restore(flags);
}

int task_revoke_cap(int pid, uint64_t cap) {
    if (pid <= 0) return -1;
    uint64_t flags = irq_save_disable();
    for (size_t i = 1; i < MAX_TASKS; i++) {
        if ((int)g_tasks[i].id == pid && g_tasks[i].state != TASK_UNUSED &&
            !(g_tasks[i].caps & CAP_ADMIN)) {
            g_tasks[i].caps &= ~cap;
            irq_restore(flags);
            return 0;
        }
    }
    irq_restore(flags);
    return -1;
}

int task_grant_cap(int pid, uint64_t cap) {
    if (pid <= 0) return -1;
    uint64_t flags = irq_save_disable();
    for (size_t i = 0; i < MAX_TASKS; i++) {
        if ((int)g_tasks[i].id == pid && g_tasks[i].state != TASK_UNUSED) {
            g_tasks[i].caps |= (cap & ~CAP_ADMIN);
            irq_restore(flags);
            return 0;
        }
    }
    irq_restore(flags);
    return -1;
}

void sched_on_tick(uint64_t current_tick) {
    if (!g_sched_enabled) return;

    g_tasks[g_current_idx].run_ticks++;

    for (size_t i = 0; i < MAX_TASKS; i++) {
        if (g_tasks[i].state == TASK_SLEEPING &&
            current_tick >= g_tasks[i].sleep_until_tick) {
            g_tasks[i].state = TASK_READY;
            g_tasks[i].sleep_until_tick = 0;
        }
    }

    if (g_slice_remaining > 0) g_slice_remaining--;
    if (g_slice_remaining == 0 || g_tasks[g_current_idx].state != TASK_RUNNING) {
        g_slice_remaining = SCHED_SLICE_TICKS;
        sched_pick_and_switch();
    }
}

void sched_inc_current_counter(void) {
    g_tasks[g_current_idx].work_counter++;
}

int sched_is_task_alive(int pid) {
    if (pid < 0) return 0;
    for (size_t i = 0; i < MAX_TASKS; i++) {
        if ((int)g_tasks[i].id == pid &&
            g_tasks[i].state != TASK_UNUSED &&
            g_tasks[i].state != TASK_DEAD) {
            return 1;
        }
    }
    return 0;
}

uint64_t sched_get_task_pml4(int pid) {
    if (pid < 0) return 0;
    for (size_t i = 0; i < MAX_TASKS; i++) {
        if ((int)g_tasks[i].id == pid && g_tasks[i].state != TASK_UNUSED) {
            return g_tasks[i].pml4_phys;
        }
    }
    return 0;
}

const task_t *sched_get_current_task(void) {
    return &g_tasks[g_current_idx];
}

const task_t *sched_get_task_slot(size_t index) {
    if (index >= MAX_TASKS) return NULL;
    return &g_tasks[index];
}

const char *sched_state_name(task_state_t state) {
    switch (state) {
        case TASK_READY:    return "READY";
        case TASK_RUNNING:  return "RUNNING";
        case TASK_SLEEPING: return "SLEEPING";
        case TASK_DEAD:     return "DEAD";
        default:            return "UNUSED";
    }
}
