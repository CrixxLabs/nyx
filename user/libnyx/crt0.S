.section .text
.extern main
.global _start
_start:
    /* Align stack to 16 bytes, call main(), pass return code to SYS_EXIT (0) */
    andq $-16, %rsp
    call main
    movq %rax, %rdi
    movq $0, %rax
    syscall
1:  jmp 1b

.section .note.GNU-stack,"",@progbits
