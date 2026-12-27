#ifndef NYX_HARDENING_H
#define NYX_HARDENING_H

#include <stdint.h>
#include <stddef.h>

/* IA32_FMASK bits cleared on SYSCALL entry: AC | DF | IF | TF */
#define HARDENING_FMASK ((1ULL << 18) | (1ULL << 10) | (1ULL << 9) | (1ULL << 8))

/* Canonical lower-half user address ceiling */
#define HARDENING_USER_LIMIT 0x0000800000000000ULL

/* Initializes CPU ring-boundary protections (CR0.WP, EFER.NXE, CR4.SMEP/SMAP/UMIP). */
void hardening_init(void);

int hardening_has_wp(void);
int hardening_has_nx(void);
int hardening_has_smep(void);
int hardening_has_smap(void);
int hardening_has_umip(void);

/* Audits 4-level page tables for W^X violations (writable + executable). */
int hardening_audit_wx(uint64_t pml4_phys, uint64_t *out_user_wx, uint64_t *out_ktext_wx);

/* Audits IA32_PAT + framebuffer PTEs and ensures Write-Combining (WC) is active. */
void hardening_fb_wc_audit(uint64_t fb_virt, uint64_t fb_bytes);

/* Logs boot hardening summary to COM1. */
void hardening_log_status(void);

/* Safe canonical user-pointer validation and SMAP-aware copy helpers. */
int hardening_is_canonical_user_rip(uint64_t rip);
int copy_from_user(void *kdst, uint64_t uaddr, size_t len);
int copy_to_user(uint64_t uaddr, const void *ksrc, size_t len);
int copy_cstr_from_user(char *kdst, size_t max_len, uint64_t uaddr);

#endif /* NYX_HARDENING_H */
