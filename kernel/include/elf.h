#ifndef NYX_ELF_H
#define NYX_ELF_H

#include <stdint.h>

/* ELF64 header constants */
#define EI_NIDENT     16
#define EI_CLASS      4
#define EI_DATA       5

#define ELFMAG0       0x7F
#define ELFMAG1       'E'
#define ELFMAG2       'L'
#define ELFMAG3       'F'

#define ELFCLASS64    2
#define ELFDATA2LSB   1

#define ET_EXEC       2
#define EM_X86_64     62

#define PT_LOAD       1
#define PF_X          0x1
#define PF_W          0x2
#define PF_R          0x4

typedef struct {
    uint8_t  e_ident[EI_NIDENT];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed)) Elf64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} __attribute__((packed)) Elf64_Phdr;

/* Loads a standalone ELF64 executable from NyxFS into user-space pages and
 * spawns it as a Ring 3 task with the given capability mask.
 * Returns PID (>= 1) on success, -1 on error. */
int elf_load_and_spawn(const char *path, uint64_t caps);
int elf_load_and_spawn_args(const char *path, uint64_t caps, const char *cmdline);

#endif /* NYX_ELF_H */
