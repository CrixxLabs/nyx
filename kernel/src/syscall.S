.section .bss
.align 8
g_saved_user_rsp:
    .quad 0

.global g_kernel_syscall_rsp
g_kernel_syscall_rsp:
    .quad 0

.section .text
.extern syscall_dispatch
.extern syscall_kill_bad_return_rip

/*
 * Fast x86_64 SYSCALL entry stub.
 * On entry (AC=0, DF=0, IF=0, TF=0 via IA32_FMASK=0x40700):
 *   %rax = syscall number
 *   %rdi = arg1, %rsi = arg2, %rdx = arg3
 *   %rcx = user RIP, %r11 = user RFLAGS, %rsp = user RSP
 *
 * NOTE: Single-CPU save slot (g_saved_user_rsp); SMP will use swapgs/per-CPU GS.
 */
.global syscall_entry
syscall_entry:
    movq %rsp, g_saved_user_rsp(%rip)
    movq g_kernel_syscall_rsp(%rip), %rsp

    /* Save user frame on the current task's OWN kernel stack (4 pushes = 32B, 16B aligned) */
    pushq g_saved_user_rsp(%rip)
    pushq %rcx
    pushq %r11
    pushq %rbp

    /* Re-order arguments for int64_t syscall_dispatch(num, arg1, arg2, arg3) */
    movq %rdx, %rcx
    movq %rsi, %rdx
    movq %rdi, %rsi
    movq %rax, %rdi

    cld
    call syscall_dispatch

    popq %rbp
    popq %r11
    popq %rcx

    /* Validate return RIP (%rcx) is canonical user address (< 0x0000800000000000) */
    movq %rcx, %r10
    shrq $47, %r10
    testq %r10, %r10
    jnz .Lbad_sysret_rip

    popq %rsp
    sysretq

.Lbad_sysret_rip:
    movq %rcx, %rdi
    call syscall_kill_bad_return_rip
    ud2

.section .note.GNU-stack,"",@progbits
