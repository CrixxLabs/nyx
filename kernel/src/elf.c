#include "elf.h"
#include "nyxfs.h"
#include "heap.h"
#include "pmm.h"
#include "vmm.h"
#include "hardening.h"
#include "sched.h"

#define ELF_MAX_FILE_SIZE (64U * 1024U)
#define USER_ADDR_LIMIT   0x0000800000000000ULL

extern void *memcpy(void *restrict dest, const void *restrict src, size_t n);

static const char *path_basename(const char *path) {
    const char *base = path;
    while (*path) {
        if (*path == '/' && path[1] != '\0') {
            base = path + 1;
        }
        path++;
    }
    return base;
}

static int find_mapped_page(const user_page_map_t *maps, size_t count, uint64_t virt) {
    for (size_t i = 0; i < count; i++) {
        if (maps[i].virt == virt) {
            return (int)i;
        }
    }
    return -1;
}

static void cleanup_elf_maps(uint64_t user_pml4, user_page_map_t *maps, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (user_pml4 != 0) {
            vmm_unmap_page(user_pml4, maps[i].virt);
        }
        pmm_free_page((void *)maps[i].phys);
    }
    if (user_pml4 != 0) {
        vmm_destroy_user_pml4(user_pml4);
    }
}

int elf_load_and_spawn(const char *path, uint64_t caps) {
    return elf_load_and_spawn_args(path, caps, NULL);
}

int elf_load_and_spawn_args(const char *path, uint64_t caps, const char *cmdline) {
    if (!path) {
        return -1;
    }

    uint8_t *image = (uint8_t *)kmalloc(ELF_MAX_FILE_SIZE);
    if (!image) {
        return -1;
    }

    int64_t file_size = nyxfs_read_raw(path, image, ELF_MAX_FILE_SIZE);
    if (file_size < (int64_t)sizeof(Elf64_Ehdr)) {
        kfree(image);
        return -1;
    }

    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)image;
    if (eh->e_ident[0] != ELFMAG0 ||
        eh->e_ident[1] != ELFMAG1 ||
        eh->e_ident[2] != ELFMAG2 ||
        eh->e_ident[3] != ELFMAG3 ||
        eh->e_ident[EI_CLASS] != ELFCLASS64 ||
        eh->e_ident[EI_DATA]  != ELFDATA2LSB ||
        eh->e_type    != ET_EXEC ||
        eh->e_machine != EM_X86_64 ||
        eh->e_phentsize != sizeof(Elf64_Phdr) ||
        eh->e_phnum == 0 ||
        eh->e_entry == 0 ||
        eh->e_entry >= USER_ADDR_LIMIT) {
        kfree(image);
        return -1;
    }

    uint64_t ph_end = eh->e_phoff + ((uint64_t)eh->e_phnum * sizeof(Elf64_Phdr));
    if (ph_end < eh->e_phoff || ph_end > (uint64_t)file_size) {
        kfree(image);
        return -1;
    }

    /* Create isolated per-process CR3 PML4 sharing only upper-half kernel space */
    uint64_t pml4 = vmm_create_user_pml4();
    if (pml4 == 0) {
        kfree(image);
        return -1;
    }
    uint64_t hhdm = pmm_get_hhdm_offset();

    /* Reserve room for 2 user stack pages inside the task's tracking array */
    user_page_map_t maps[MAX_USER_MAP_PAGES];
    size_t map_count = 0;
    size_t max_seg_pages = MAX_USER_MAP_PAGES - USER_STACK_PAGES;

    const Elf64_Phdr *phdrs = (const Elf64_Phdr *)(image + eh->e_phoff);
    int loaded_any = 0;

    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        const Elf64_Phdr *ph = &phdrs[i];
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0) {
            continue;
        }
        if (ph->p_filesz > ph->p_memsz) {
            goto fail;
        }
        if (ph->p_offset + ph->p_filesz > (uint64_t)file_size) {
            goto fail;
        }
        uint64_t seg_end = ph->p_vaddr + ph->p_memsz;
        if (seg_end < ph->p_vaddr || seg_end >= USER_ADDR_LIMIT) {
            goto fail;
        }

        uint64_t page_start = ph->p_vaddr & ~(PAGE_SIZE - 1);
        uint64_t page_end   = (seg_end + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        uint64_t vmm_flags  = VMM_FLAG_PRESENT | VMM_FLAG_USER |
                              ((ph->p_flags & PF_W) ? VMM_FLAG_WRITE : 0) |
                              ((!(ph->p_flags & PF_X) && hardening_has_nx()) ? VMM_FLAG_NX : 0);

        for (uint64_t va = page_start; va < page_end; va += PAGE_SIZE) {
            int existing = find_mapped_page(maps, map_count, va);
            uint64_t phys = 0;

            if (existing >= 0) {
                phys = maps[existing].phys;
                if (ph->p_flags & PF_W) {
                    if (vmm_map_page(pml4, va, phys,
                                     VMM_FLAG_PRESENT | VMM_FLAG_USER | VMM_FLAG_WRITE) != 0) {
                        goto fail;
                    }
                }
            } else {
                if (map_count >= max_seg_pages) {
                    goto fail;
                }
                if (vmm_virt_to_phys(pml4, va) != 0) {
                    goto fail; /* Avoid colliding with an already mapped page */
                }
                void *page_phys = pmm_alloc_page(); /* Zeroed -> .bss auto-zeroed */
                if (!page_phys) {
                    goto fail;
                }
                phys = (uint64_t)page_phys;
                if (vmm_map_page(pml4, va, phys, vmm_flags) != 0) {
                    pmm_free_page(page_phys);
                    goto fail;
                }
                maps[map_count].virt = va;
                maps[map_count].phys = phys;
                map_count++;
            }

            /* Copy overlapping portion of segment file bytes into this page via HHDM */
            uint64_t seg_file_start = ph->p_vaddr;
            uint64_t seg_file_end   = ph->p_vaddr + ph->p_filesz;
            uint64_t copy_start = (va > seg_file_start) ? va : seg_file_start;
            uint64_t copy_end   = ((va + PAGE_SIZE) < seg_file_end) ? (va + PAGE_SIZE) : seg_file_end;

            if (copy_end > copy_start) {
                uint64_t dst_off = copy_start - va;
                uint64_t src_off = ph->p_offset + (copy_start - ph->p_vaddr);
                size_t   nbytes  = (size_t)(copy_end - copy_start);
                memcpy((void *)(phys + hhdm + dst_off), image + src_off, nbytes);
            }
        }

        loaded_any = 1;
    }

    if (!loaded_any) {
        goto fail;
    }

    uint64_t entry = eh->e_entry;
    kfree(image);

    int pid = task_create_user_mapped(path_basename(path), pml4, entry, maps, map_count, caps, cmdline);
    if (pid < 0) {
        cleanup_elf_maps(pml4, maps, map_count);
        return -1;
    }
    return pid;

fail:
    cleanup_elf_maps(pml4, maps, map_count);
    kfree(image);
    return -1;
}
