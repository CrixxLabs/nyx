# Nyx OS Threat Model (`v4.1`)

**Project:** `CrixxLabs/nyx`  
**Scope:** Bare-metal x86_64 OS security architecture, active mitigations, honest limitations, and explicit non-goals.

---

## 1. Security Goals & Enforced Protections

Nyx OS enforces a **default-deny, capability-based** security boundary between Ring 0 (kernel) and Ring 3 (userland processes):

| Layer | Mechanism | Enforcement |
| :--- | :--- | :--- |
| **Address Space Isolation** | Per-process `CR3` (4-level PML4) | Every Ring 3 task gets its own lower-half page tables (`0..255`). Reading higher-half kernel addresses (`0xffffffff80000000+`) triggers `#PF` and terminates **only** the offending task. |
| **Ring Boundary Hardening** | `CR0.WP`, `IA32_EFER.NXE`, `CR4.SMEP`, `CR4.SMAP`, `CR4.UMIP` | CPUID-gated so older CPUs never `#GP`. Kernel cannot execute user pages (`SMEP`), cannot dereference user pointers without explicit `STAC`/`CLAC` (`SMAP`), and enforces read-only pages in Ring 0 (`WP`). |
| **W^X Page Tables** | `hardening_audit_wx()` + ELF `PT_LOAD` flags | Non-`PF_X` ELF segments and all user stacks are mapped with `VMM_FLAG_NX`. Kernel `.text` is linked read+execute only (`FLAGS(5)`). |
| **SYSCALL Boundary** | `IA32_FMASK=0x00040700` (`AC\|DF\|IF\|TF`) + canonical `RCX` check | Prevents user-controlled `AC` (SMAP bypass), `DF`, `IF`, or `TF` on kernel entry. Blocks `SYSRET` to non-canonical or higher-half return RIPs. |
| **User Pointer Validation** | `copy_from_user()` / `copy_to_user()` / `copy_cstr_from_user()` | Every Ring 3 pointer passed into a syscall is bounds-checked against `[1, 0x0000800000000000)`, verified mapped with `VMM_FLAG_USER` (and `VMM_FLAG_WRITE` for writes), and accessed under `STAC`/`CLAC`. |
| **Memory Hygiene** | `pmm_free_page()` volatile zeroing + Heap head/tail canaries | Freed 4 KiB physical frames are wiped via `crypto_memzero()` before reuse. Kernel heap allocations carry head + tail canaries verified on `kmalloc()` and `kfree()`. |
| **Capability Gate** | Explicit per-task bitmask (`CAP_NONE` default) | All sensitive syscalls (`SYS_WRITE`, `SYS_GET_TICKS`, `SYS_FS_READ`, `SYS_NET_PING`, `SYS_NET_UDP_SEND`) fail closed with `-EPERM` and emit dual COM1/console `[DENY]` logs. |
| **3-Layer + Hardware Ghost Mode** | Scheduler + Syscall + E1000 MMIO + PCI Bus Master | Enabling Ghost Mode: (1) revokes `CAP_NET` from all non-`ADMIN` tasks, (2) rejects `SYS_NET_*` with `-EPERM`, (3) drops outbound frames in `e1000_send_raw()`, and (4) clears E1000 `RCTL.EN`, `TCTL.EN`, and PCI Command Register `Bus Master` bit (silencing DMA). |
| **Unspoofable Privacy UI** | Kernel-driven Active Privacy Pill + Top-layer Permission Sheet | The top menu bar pill is computed directly from live kernel task capability bits (never app self-reporting); clicking it revokes the grant immediately. The Permission Request sheet dims the whole desktop on a compositor-owned top layer and ignores clicks for the first **500 ms** (anti-clickjacking). `While Open` grants auto-revoke on task exit. |
| **Authenticated Vault** | `NYXVLT01` (ChaCha20 + HMAC-SHA256 + 2048-round PBKDF2-style KDF) | Encrypt-then-MAC with fresh nonce per save, constant-time tag comparison, boot-time known-answer self-tests (SHA-256, HMAC-SHA256, ChaCha20), and `crypto_memzero()` key wiping. |

---

## 2. Hostile Regression Proof (`/bin/mallory.elf`)

Nyx ships a standalone `libnyx` Ring 3 adversarial binary (`/bin/mallory.elf`):

- `mallory mem` — attempts to dereference `0xffffffff80000000`. Must trigger `#PF` and kill **only** `mallory`, keeping the kernel shell and desktop responsive.
- `mallory vault` — attempts `SYS_FS_READ("/etc/vault.bin")` without `CAP_FS_READ`. Must return `-EPERM`, emit `[DENY]`, and enqueue the unspoofable Permission Request sheet in desktop mode.
- `mallory beacon` — sends 3 outbound UDP beacon packets to `10.0.2.2:9999`. Must be blocked when `CAP_NET` is absent or Ghost Mode is ON, leaving the host QEMU `filter-dump` pcap silent (24-byte pcap header only).

---

## 3. What Nyx Does NOT Defend Against (Honest Limitations)

1. **DMA attacks without an IOMMU:** Nyx disables PCI Bus Master on the E1000 during Ghost Mode, but has no VT-d / AMD-Vi IOMMU driver to isolate arbitrary malicious PCI hardware.
2. **Physical, cold-boot, & firmware attacks:** No TPM measured boot, UEFI Secure Boot signing, or DRAM encryption.
3. **BIOS / Bootloader integrity:** Relies on Limine loading the unmodified `nyx.elf` from disk/ISO without cryptographic signature verification.
4. **In-kernel UI & network parsers:** The Obsidian Glass compositor, font rasterizer, HTTP/1.0 client, and `NyxFS v2` driver currently execute in Ring 0. A memory corruption bug in those parsers would compromise the kernel (future microkernel isolation is planned beyond `v4.1`).
5. **Short PIN offline brute force:** Vault KDF uses 2048 rounds of HMAC-SHA256 (tuned for QEMU speed). A short numeric PIN stored in `/etc/vault.bin` is vulnerable to offline brute force if an attacker copies `nyx_disk.img`. Use a long passphrase for real secrets.
6. **Entropy quality in QEMU:** Without hardware `RDRAND`, entropy falls back to `RDTSC + PIT` jitter, which is **best-effort and not a certified hardware TRNG**.
7. **Side-channel attacks:** No mitigations yet for Spectre, Meltdown (`KPTI`), MDS, or cache-timing side channels.

---

## 4. Explicit Non-Goals

To keep the attack surface and footprint minimal (`< 300 MB` idle RAM, compact ISO, auditable codebase):

- **No JavaScript / full web browser engine** (only minimalist HTTP/1.0 HTML-to-text in `Nyx Web`).
- **No loadable kernel modules (LKMs) or third-party Ring 0 driver ABI.**
- **No complex TLS/X.509/font-shaping parsers in Ring 0.**
- **No telemetry, cloud accounts, or ambient network activity on boot.**
