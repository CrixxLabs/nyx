/*
 * Embeds standalone C ELF64 userland apps compiled with libnyx
 * so NyxFS seeds /bin/hello.elf, /bin/sysstat.elf, and /bin/nyxcat.elf on boot.
 */

.section .rodata

.align 16
.global embedded_hello_elf_start
.global embedded_hello_elf_end
embedded_hello_elf_start:
    .incbin "build/user/hello.elf"
embedded_hello_elf_end:

.align 16
.global embedded_sysstat_elf_start
.global embedded_sysstat_elf_end
embedded_sysstat_elf_start:
    .incbin "build/user/sysstat.elf"
embedded_sysstat_elf_end:

.align 16
.global embedded_nyxcat_elf_start
.global embedded_nyxcat_elf_end
embedded_nyxcat_elf_start:
    .incbin "build/user/nyxcat.elf"
embedded_nyxcat_elf_end:

.align 16
.global embedded_mallory_elf_start
.global embedded_mallory_elf_end
embedded_mallory_elf_start:
    .incbin "build/user/mallory.elf"
embedded_mallory_elf_end:

.section .note.GNU-stack,"",@progbits
