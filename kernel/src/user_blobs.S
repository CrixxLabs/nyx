/*
 * Self-contained, position-independent Ring 3 user-space program blobs.
 * Each blob lives within a single 4 KiB page copied to a VMM_FLAG_USER mapping.
 * All data references are strictly RIP-relative; zero kernel addresses are used.
 *
 * Syscall ABI:
 *   %rax = number (0=EXIT, 1=WRITE, 2=GET_TICKS, 3=FS_READ, 4=YIELD, 5=GET_CAPS)
 *   %rdi = arg1, %rsi = arg2, %rdx = arg3
 */

.section .rodata

/* --------------------------------------------------------------------------
 * user_hello: granted CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ
 * -------------------------------------------------------------------------- */
.global user_hello_blob_start
.global user_hello_blob_end
.align 16
user_hello_blob_start:
    subq $160, %rsp

    /* 1. Print greeting via SYS_WRITE */
    movq $1, %rax
    leaq uh_msg_hi(%rip), %rdi
    movq $(uh_msg_hi_end - uh_msg_hi), %rsi
    syscall

    /* 2. Query uptime ticks via SYS_GET_TICKS */
    movq $2, %rax
    syscall
    movq %rax, %r12                 /* Save ticks */

    /* Print label */
    movq $1, %rax
    leaq uh_msg_ticks(%rip), %rdi
    movq $(uh_msg_ticks_end - uh_msg_ticks), %rsi
    syscall

    /* Convert ticks (%r12) to ASCII decimal at rsp[128..159] */
    leaq 158(%rsp), %rsi
    movb $'\n', 1(%rsi)
    movq $1, %r13                   /* Length includes '\n' */
    movq %r12, %rax
    movq $10, %r14
    testq %rax, %rax
    jnz .Luh_div_loop
    movb $'0', (%rsi)
    decq %rsi
    incq %r13
    jmp .Luh_print_ticks
.Luh_div_loop:
    xorq %rdx, %rdx
    divq %r14
    addb $'0', %dl
    movb %dl, (%rsi)
    decq %rsi
    incq %r13
    testq %rax, %rax
    jnz .Luh_div_loop
.Luh_print_ticks:
    incq %rsi
    movq %rsi, %rdi
    movq %r13, %rsi
    movq $1, %rax
    syscall

    /* 3. Read /etc/motd via SYS_FS_READ into rsp[0..127] */
    movq $3, %rax
    leaq uh_path_motd(%rip), %rdi
    movq %rsp, %rsi
    movq $128, %rdx
    syscall
    testq %rax, %rax
    jle .Luh_exit
    movq %rax, %r12                 /* Save byte count */

    movq $1, %rax
    leaq uh_msg_motd(%rip), %rdi
    movq $(uh_msg_motd_end - uh_msg_motd), %rsi
    syscall

    movq $1, %rax
    movq %rsp, %rdi
    movq %r12, %rsi
    syscall

.Luh_exit:
    movq $0, %rax
    xorq %rdi, %rdi
    syscall
1:  jmp 1b

uh_msg_hi:
    .ascii "  [user_hello] Running in Ring 3 (CPL=3)!\n"
uh_msg_hi_end:
uh_msg_ticks:
    .ascii "  [user_hello] PIT uptime ticks: "
uh_msg_ticks_end:
uh_msg_motd:
    .ascii "  [user_hello] /etc/motd: "
uh_msg_motd_end:
uh_path_motd:
    .asciz "/etc/motd"
user_hello_blob_end:

/* --------------------------------------------------------------------------
 * user_rogue: granted CAP_CONSOLE ONLY (deliberately violates CAP_FS_READ)
 * -------------------------------------------------------------------------- */
.global user_rogue_blob_start
.global user_rogue_blob_end
.align 16
user_rogue_blob_start:
    subq $144, %rsp

    /* 1. Announce Ring 3 execution */
    movq $1, %rax
    leaq ur_msg_start(%rip), %rdi
    movq $(ur_msg_start_end - ur_msg_start), %rsi
    syscall

    /* 2. Announce unauthorized read attempt */
    movq $1, %rax
    leaq ur_msg_try(%rip), %rdi
    movq $(ur_msg_try_end - ur_msg_try), %rsi
    syscall

    /* 3. Attempt SYS_FS_READ("/etc/nyx.conf", buf, 128) without CAP_FS_READ */
    movq $3, %rax
    leaq ur_path_conf(%rip), %rdi
    movq %rsp, %rsi
    movq $128, %rdx
    syscall

    /* 4. Check kernel return value (expect -EPERM = -1) */
    testq %rax, %rax
    js .Lur_denied

    movq $1, %rax
    leaq ur_msg_fail(%rip), %rdi
    movq $(ur_msg_fail_end - ur_msg_fail), %rsi
    syscall
    jmp .Lur_exit

.Lur_denied:
    movq $1, %rax
    leaq ur_msg_denied(%rip), %rdi
    movq $(ur_msg_denied_end - ur_msg_denied), %rsi
    syscall

.Lur_exit:
    movq $0, %rax
    movq $1, %rdi
    syscall
2:  jmp 2b

ur_msg_start:
    .ascii "  [user_rogue] Running in Ring 3 (CAP_CONSOLE only).\n"
ur_msg_start_end:
ur_msg_try:
    .ascii "  [user_rogue] Attempting SYS_FS_READ(\"/etc/nyx.conf\")...\n"
ur_msg_try_end:
ur_msg_denied:
    .ascii "  [user_rogue] Denied by kernel (-EPERM). Exiting cleanly.\n"
ur_msg_denied_end:
ur_msg_fail:
    .ascii "  [user_rogue] ERROR: Read unexpectedly succeeded!\n"
ur_msg_fail_end:
ur_path_conf:
    .asciz "/etc/nyx.conf"
user_rogue_blob_end:

/* --------------------------------------------------------------------------
 * user_net_rogue: granted CAP_CONSOLE ONLY (violates CAP_NET)
 * -------------------------------------------------------------------------- */
.global user_net_rogue_blob_start
.global user_net_rogue_blob_end
.align 16
user_net_rogue_blob_start:
    movq $1, %rax
    leaq un_msg_start(%rip), %rdi
    movq $(un_msg_start_end - un_msg_start), %rsi
    syscall

    /* Attempt SYS_NET_PING(10.0.2.2 = 0x0A000202) without CAP_NET */
    movq $6, %rax
    movq $0x0A000202, %rdi
    syscall

    testq %rax, %rax
    js .Lun_denied

    movq $1, %rax
    leaq un_msg_fail(%rip), %rdi
    movq $(un_msg_fail_end - un_msg_fail), %rsi
    syscall
    jmp .Lun_exit

.Lun_denied:
    movq $1, %rax
    leaq un_msg_denied(%rip), %rdi
    movq $(un_msg_denied_end - un_msg_denied), %rsi
    syscall

.Lun_exit:
    movq $0, %rax
    movq $1, %rdi
    syscall
3:  jmp 3b

un_msg_start:
    .ascii "  [net_rogue] Ring 3 attempting SYS_NET_PING(10.0.2.2)...\n"
un_msg_start_end:
un_msg_denied:
    .ascii "  [net_rogue] Blocked by kernel (-EPERM). Exiting cleanly.\n"
un_msg_denied_end:
un_msg_fail:
    .ascii "  [net_rogue] ERROR: Network ping unexpectedly succeeded!\n"
un_msg_fail_end:
user_net_rogue_blob_end:

.section .note.GNU-stack,"",@progbits
