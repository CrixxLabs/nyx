.section .text

/*
 * void switch_context(uint64_t *old_rsp, uint64_t new_rsp)
 *   %rdi = pointer to save current task's RSP
 *   %rsi = next task's saved RSP
 */
.global switch_context
switch_context:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    movq %rsp, (%rdi)
    movq %rsi, %rsp

    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp

    ret

/*
 * void enter_usermode(uint64_t user_rip, uint64_t user_rsp)
 *   %rdi = Ring 3 entry RIP
 *   %rsi = Ring 3 stack RSP
 *
 * Transitions from Ring 0 -> Ring 3 using IRETQ with IF=1.
 */
.global enter_usermode
enter_usermode:
    movw $0x1B, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs

    pushq $0x1B      /* User SS  (0x18 | 3) */
    pushq %rsi       /* User RSP */
    pushq $0x202     /* RFLAGS: IF=1, reserved bit 1=1 */
    pushq $0x23      /* User CS  (0x20 | 3) */
    pushq %rdi       /* User RIP */
    iretq

.section .note.GNU-stack,"",@progbits
