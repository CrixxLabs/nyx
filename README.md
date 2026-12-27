# Nyx OS — v4.2.1 (macOS-Grade Liquid Glass, Launchpad, Control Center, App Store & DNS Fix)

> **Privacy by Capability. Isolation by Hardware. Speed by Minimalism.**
> A standalone, bare-metal, 64-bit, privacy-first operating system engineered from scratch in C and x86_64 Assembly on the Limine boot protocol by **CrixxLabs**.

**`x86_64 Bare Metal`** · **`macOS-Grade Liquid Glass`** · **`Launchpad & App Store`** · **`5 Procedural Wallpapers`** · **`WC/PAT Verified`** · **`16.16 Springs`** · **`Zero Warnings (-Wall -Wextra -Werror)`**

---

## What's New in `v4.2.1` — Liquid Glass Desktop Polish, Launchpad, App Store & DNS Fix

- **macOS-Style Menu Bar (`wm.c`, `icons.c`)**:
  - Unboxed frosted top bar (`gfx_frosted_rect`) using cached quarter-res wallpaper blur.
  - Left Nyx diamond emblem opens an Apple-style **System Menu** (`About Nyx`, `System Settings...`, `App Store...`, `Lock Screen`, `Safe CLI`, `Restart`, `Shut Down`), paired with bold active app title and muted `File` / `Edit` / `View` dropdowns (hover highlight only on hover/open).
  - Calm monochrome right icons: subtle Ghost shield (amber glow only when ON), Network signal bars, Search magnifying glass (`Ctrl+Space`), Control Center two-slider toggle, and `HH:MM` clock.
- **Bento Control Center Popover (`wm.c`)**:
  - `spring_t` slide-down frosted glass popover with a **2x2 connectivity card** (`Net`, `Ghost`, `Caps`, `CLI`), stacked **Appearance** (`Light` / `Dark` instant toggle) & **Lock Screen** cards, interactive **Glass Intensity** slider (`Subtle` / `Balanced` / `Frosted`), animated **Sound Effects** toggle switch, live free RAM readout, and `System Settings...` link.
- **Launchpad App Drawer (`launchpad.c`)**:
  - Full-screen cached quarter-res blurred backdrop (`Super` key or Dock `Apps` button), `spring_t` open/close, spacious 5x3 grid preserving all existing dock icon glyphs, capability dots, search pill, pagination dots, arrow/Enter/Esc navigation, and zero-lag single-tile hover redraw.
- **Native `Nyx App Store` (`appstore.c`)**:
  - Local curated offline catalog (zero fake reviews/cloud) with 5 sidebar categories (`Discover`, `Productivity`, `Security`, `Developer`, `Installed`), honest `LOCAL`/`FS`/`NET` badges, working `Get` / `Open` / `Remove`, persisted to `/etc/appstore.conf`, and live sync with Launchpad & Spotlight.
- **5 Rich Procedural Wallpapers & Customization (`compositor.c`, `apps.c`, `config.c`)**:
  - `Liquid Sky`, `Sequoia Dusk`, `Obsidian Aurora`, `Sage Glass`, and `Graphite Minimal` cached at full res + quarter-res pre-blurred tile, with live thumbnails in **Settings -> Wallpaper**, **6 Apple-style accent swatches**, **Light/Dark Glass**, **Glass Intensity**, **Corner Style**, and **Dock Size / Magnification** persisted to `/etc/nyx.conf`.
  - Subtle titlebar capability dots replacing harsh solid red borders on network windows; **Nyx Web** updated with `nyx://home` start page, vector toolbar icons, HTTPS redirect card, and unclipped `NET` badge.
- **`net_udp_send()` IPv4 Header DNS Fix (`net.c`)**:
  - Fixed uninitialized stack bytes (`ip->tos`, `ip->flags_frag`, `ip->checksum`) in `net_udp_send()` that caused QEMU SLIRP to drop DNS packets, plus RFC 768 UDP checksum, gateway ARP priming, retries, and CNAME skipping. Verified live: **`dns example.com` -> `104.20.23.154`**.

## What Shipped in `v4.2` — Frame Pacing, Measured Smoothness & Cheap Liquid Glass

- **Non-Blocking Frame-Time Telemetry (`perf.c`, `serial.c`)**:
  - Fixed **`128 x 250 us` histograms** (zero sorting, zero dynamic allocation) tracking composite time, VRAM present time, input-to-present latency, dirty pixels, missed 16.6 ms budgets, and idle CPU %.
  - Emits one `PERF` line per second via an **asynchronous COM1 TX ring buffer** (`serial_async_write` / `serial_tx_pump`).
  - Debug-only (`DEBUG_PERF=1`) deterministic 10-second `perfdrag` replay command for apples-to-apples before/after measurement (excluded from release builds).
- **WC/PAT Framebuffer Audit & RAM-Only Dirty-Rect Pipeline (`hardening.c`, `compositor.c`)**:
  - Audits `IA32_PAT` (`0x277`) and leaf PTE covering the Limine GOP framebuffer (`FB PAT=0x0000010500070406 leaf=2M pte=0x00000000FD0010EB type=WC`). Enables `PA1=WC` automatically if a firmware leaves it uncached.
  - **Zero VRAM reads**, coalescing damage-rectangle list (`MAX_DAMAGE=16`), clipped wallpaper restore (`gfx_begin_frame_rect`), **`rep movsq` + `rep movsb`** contiguous span blit.
  - Division-free shift-based alpha blending, reciprocal-multiply separable blur, outer-band drop shadows, and solid high-contrast window bodies.
- **60 Hz / 120 Hz Frame Pacer, 200 Hz Mouse & 16.16 Springs (`wm.c`, `mouse.c`, `spring.h`)**:
  - **60 Hz** presentation pacing with **120 Hz** fixed-timestep FPU-free critically damped `spring_t` (`16.16` fixed-point) animation steps (driving smooth dock icon hover lift).
  - PS/2 mouse configured to **200 Hz** (`0xF3, 200`, verified ACK `0xFA`, clean 100 Hz fallback).
  - Renders **only** when dirty or animating; idle clock refresh narrowed to a 1 Hz topbar-only damage rect.

### Measured Before vs. After (`perfdrag` 10s Deterministic Window Drag, QEMU `-cpu qemu64,+smep,+smap`)

| Metric | Before (`v4.1` baseline) | After (`v4.2`) | Change |
| :--- | :--- | :--- | :--- |
| Composite avg (`comp_us_avg`) | `~50,000 us` (`47-56 ms`) | **`~9,000-11,200 us`** | **~5.0x faster** |
| Composite `p95` | `31,750+ us` (cap) | **`11,750-15,000 us`** | **>2.5x lower** |
| VRAM present `p99` | `2,250-3,250 us` | **`1,250-2,000 us`** (steady) | **~1.8x faster** |
| Missed 16.6 ms frames/s | `19-21 / 20` (100%) | **`0-2 / 49`** (96-100% hit) | **~95% fewer misses** |
| Drag FPS | `~19-21 FPS` | **`~47-50 FPS`** *(100 Hz PIT `hlt` quantum)* | **~2.5x higher FPS** |
| CPU idle during drag | `0%` | **`40-54%`** | **+47% headroom** |
| Idle desktop (`dirty_px` / `idle_pct`) | `5 frames/s`, `5,120,000 px`, `75%` idle | **`1 frame/s`**, **`43,712 px`**, **`99%` idle** | **117x fewer idle px** |

*(Honest note: because the PIT timer wakes `hlt` at 100 Hz / 10 ms granularity, a frame taking ~9 ms sleeps until the next 10 ms boundary (~50 FPS). Moving wakeups to a higher-frequency APIC/HPET timer in a future pass will lock straight onto 60.0 FPS.)*

## What Shipped in `v4.1` — Hardening, Unspoofable Privacy & "Mallory" Proof

> Full security boundary analysis, honest limitations, and non-goals: **[`docs/THREAT_MODEL.md`](docs/THREAT_MODEL.md)**

- **Ring Boundary Hardening (`kernel/arch/x86_64/hardening.c`)**:
  - CPUID-gated **`CR0.WP`**, **`IA32_EFER.NXE`**, **`CR4.SMEP`**, **`CR4.SMAP`**, and **`CR4.UMIP`** (zero `#GP` on older CPUs).
  - **`W^X` Page-Table Audit** (`hardening_audit_wx()`) + `VMM_FLAG_NX` enforced on all non-`PF_X` ELF segments and user stacks (`user_wx=0, ktext_wx=0`).
  - **SYSCALL Boundary Safety**: `IA32_FMASK=0x00040700` clears `AC | DF | IF | TF` on entry; canonical return-`RIP` (`%rcx`) validation before `SYSRET`; every Ring 3 pointer passes through `copy_from_user()` / `copy_to_user()` / `copy_cstr_from_user()` with mapped user-page checks and `STAC`/`CLAC`.
  - **Ring 3 Fault Isolation (`idt.c`)**: CPU exceptions from `CPL=3` terminate **only** the offending user task instead of halting the kernel or desktop.
- **Memory Hygiene & Hardware Ghost Mode (`pmm.c`, `heap.c`, `net.c`, `pci.c`)**:
  - `pmm_free_page()` wipes every freed 4 KiB frame via volatile `crypto_memzero()` before returning it to the pool.
  - Kernel heap allocations carry **head + tail canaries** verified on `kmalloc()` and `kfree()` with loud `[FATAL][HEAP]` COM1 reporting.
  - **Ghost Mode** now also clears Intel E1000 **`RCTL.EN`**, **`TCTL.EN`**, and the **PCI Command Register `Bus Master` bit** (silencing DMA) and restores them cleanly on disable.
- **Active Privacy Pill & Unspoofable Permission Sheet (`privacy.c`, `wm.c`)**:
  - Top menu bar capsule driven directly by live kernel capability state (e.g. `mallory - NET`); clicking revokes that grant immediately.
  - Permission Request sheet dims the desktop on a compositor-owned top layer and enforces a **500 ms (`50` PIT tick) anti-clickjack guard** ignoring premature clicks. `While Open` grants auto-revoke on task exit/kill.
- **Hostile Regression App (`/bin/mallory.elf`, `user/mallory.c`)**:
  - Verified in QEMU with `-cpu qemu64,+smep,+smap` and host `-object filter-dump` pcap capture:
    - `mallory mem` -> `#PF` at `cr2=0xFFFFFFFF80000000`, killed **only** `mallory`, `nyx>` shell stayed alive.
    - `mallory vault` -> `-EPERM` (`[DENY] missing=CAP_FS_READ`).
    - `mallory beacon` & `ghost on` + `mallory beacon grant-net` -> 3/3 UDP beacons blocked, pcap remained **`24` bytes** (empty header only).

## What Shipped in `v4.0` — Liquid Glass & Interactive Capability Privacy

- **Freestanding Crypto Core & Authenticated `Nyx Vault` (`crypto.c`, `NYXVLT01`)**:
  - Pure freestanding **SHA-256** (FIPS 180-4), **HMAC-SHA256** (RFC 2104), **ChaCha20** (RFC 8439), and **PBKDF2-HMAC-SHA256** (2048 rounds, 16-byte salt), plus volatile `crypto_memzero()` and constant-time MAC comparison.
  - Boot-time **Known-Answer Self-Tests (KAT)** verified every boot on COM1 (`SHA-256`, `HMAC-SHA256`, `ChaCha20`).
  - **Nyx Vault** seals `/etc/vault.bin` with Encrypt-then-MAC (`NYXVLT01`, fresh nonce per save); wrong passphrase fails HMAC verification and zeroes key material.
  - *Honest Entropy Note:* Combines `RDRAND` (when exposed by CPUID) with `RDTSC`, PIT ticks, and jitter. In QEMU without `RDRAND`, entropy is `RDTSC+PIT` (best-effort, not a hardware TRNG).
- **`NyxFS v2` Hierarchical Directories & Safe Migration (`nyxfs.c`, `NYXFS002`)**:
  - Strict path normalizer `nyxfs_resolve_path()` handling `/`, relative `cwd`, `.`, `..` (clamped at `/`), `//`, and trailing slashes.
  - True directory operations (`mkdir`, `rmdir`, `rm -r`, `listdir` direct children only, `pwd`, `cd`, `tree`) plus **Files** app folder navigation (`Up` button + click-to-enter).
  - **Backward-Compatible Migration:** Automatically detects legacy `NYXFS001` disks, creates intermediate parent dirs, preserves `/etc/nyx.conf`, `/etc/user.conf`, and `/etc/nyx.setup_done`, and upgrades in-place to `NYXFS002`.
- **Kernel Ring-Buffer Pipes & Shell Pipelines (`pipe.c`, `shell.c`)**:
  - Fixed pool of `8` bounded `4096`-byte circular ring-buffer pipes with clean wrap-around and EOF handling (verified at boot via `pipe_selftest()`).
  - Multi-stage shell pipelines (`|`) supporting `wc`, `grep`/`find [-i]`, `head [n]`, `tail [n]`, and `sort` (e.g., `ls /etc | wc`, `apps | find net`, `cat /etc/nyx.conf | grep theme`).
  - *Scope Note:* These are **kernel ring-buffer pipes + internal shell pipelines** (full POSIX CoW `fork()`/`execve()` remains scoped for `v4.1+`).
- **3-Layer Ghost Mode Kill-Switch & Non-Blocking Permission Modals (`privacy.c`, `caps.c`, `net.c`)**:
  - **Layer 1 (Scheduler):** Immediately revokes `CAP_NET` from all non-`ADMIN` tasks (never silently auto-re-granted on `ghost off`).
  - **Layer 2 (Syscall Gate):** Denies `SYS_NET_*` immediately with `-EPERM` and `[DENY] ghost_mode=ON`.
  - **Layer 3 (E1000 Driver):** Drops outbound frames in `e1000_send_raw()` and increments `ghost_dropped_packets()`.
  - **Non-Blocking Permission Request Modal:** Failed syscalls still return `-EPERM` immediately (zero deadlock!); in interactive desktop mode they enqueue deduplicated floating modals with **Allow Once**, **Allow Session**, and **Deny** (or non-grantable `Blocked by Ghost Mode`). Trigger anytime with `cap-test` or **Privacy & Tasks -> Test Prompt**.
- **Liquid Glass UI, Adaptive Menu Bar & Qubes Trust Dots (`wm.c`)**:
  - Solid high-contrast content panes paired with translucent frosted chrome (menu bar, dock, Control Center, Spotlight, modals).
  - Dynamic **Adaptive Menu Bar** left side (`NYX` + active app + wired **`File` / `Edit` / `View`** dropdowns) and non-overlapping right status pills (`Search`, `Ghost`, `NET`/`OFF`, `CAPS`, `RAM`, `Clock`, `CLI`, `PWR`).
  - **Qubes-Style Titlebar Trust Dots:** **Emerald** (`LOCAL`), **Ice Cyan** (`FS`), **Crimson** (`NET`, shifting dynamically to **Amber** `GHOST` when Ghost Mode is ON).
- **Spotlight Universal Launcher (`Ctrl+Space`, `spotlight.c`)**:
  - Searches all **15 native apps**, live **`NyxFS v2` files & dirs**, all **7 Settings Hub tabs**, quick system commands, and a **safe recursive-descent inline integer math evaluator** (`+ - * / %`, parentheses, depth cap `<= 16`, divide-by-zero handling).

## What Shipped in `v3.2` — Boot Splash, Fluid Ergonomics & Security Essentials

- **Obsidian Glass Boot Splash (`splash.c`)**: Centered glowing **NYX** diamond emblem on pure `#08080C` with an animated progress bar and stage captions (`Initializing paging...`, `Starting capability core...`, `Mounting NyxFS...`, `Launching Obsidian Glass...`), ~1.1s total, cleanly skipped in **Safe Mode / CLI** boot.
- **macOS + Windows UI Fluidity & Control Center (`wm.c`, `keyboard.c`)**:
  - **Window Snapping**: Drag a window to the left/right screen edge (or press `Alt+Left` / `Alt+Right`) to snap cleanly to 50% half-screen with a translucent live preview; drag to top edge to maximize (respecting the top bar and dock).
  - **Dock Hover Tooltips**: Frosted pill tooltips showing full window titles on hover alongside active indicator bars.
  - **Top-Right Control Center Popover**: Click the `NET`/`CAPS`/RAM/clock cluster for quick toggles (**Sound**, **Lock Screen**, **Theme**, **Wallpaper**) plus live **RAM/Heap** bars.
- **Unified Settings Hub (2-Column, 7 Sidebar Tabs)**: Clean macOS/Windows-style layout (`System & Display`, `Account & Lock`, `Privacy & Caps`, `Network`, `Sound`, `Storage & Recovery`, `About`) with a persistent **`Save All Settings`** bar.
- **Security-First Essential Apps (Completing the 15-App Suite)**:
  - **Nyx Vault** (`CAP_FS_RW`, zero network): Offline PIN-gated secret notes persisted to `/etc/vault.dat` using a keyed XOR stream cipher *(full AES-GCM planned for `v4.0`)*.
  - **Nyx Viewer** (`CAP_FS_READ`): Read-only text & hex-dump file inspector across `NyxFS`.
  - **Nyx Backup** (`CAP_FS_RW`): One-click snapshot & restore of `/etc/nyx.conf` and `/etc/user.conf` inside `/etc/backup/`.

## What Shipped in `v3.1` — Standalone Live ISO & OOBE

- **Standalone Live ISO + Ramdisk Fallback**: Boots straight into the full desktop even with **zero ATA hard disk attached**, automatically mounting a seeded in-memory ramdisk (`/etc/nyx.conf`, `/etc/motd`, `/home/user/readme.txt`, `/bin/*.elf`).
- **Limine BIOS + UEFI Boot Menu**: Choose `Boot Nyx OS v3.1 (Obsidian Glass 2.5)` or `Boot Nyx OS v3.1 (Safe Mode / CLI)` (`cmdline: safe-cli`).
- **Windows-Style Guided Setup / Privacy-First OOBE (`setup.c`)**: Launches automatically if `/etc/nyx.setup_done` is missing (and relaunchable via `setup` / `installer` or **Settings**):
  1. **Welcome & Mode Select**: `Try Live (No Disk Changes)` vs `Install / Configure Disk` (auto-defaults based on `NYXFS001` ATA detection).
  2. **Offline Local Account**: Local username (`/etc/user.conf`) + optional local PIN/passphrase (zero cloud, zero email).
  3. **Privacy & Capability Profile**: `Strict` (`CAP_NONE`), `Balanced` (`CAP_FS_READ`), or `Developer` (`CAP_CONSOLE|CAP_CLOCK|CAP_FS_READ`), audio toggle, and locked `telemetry=disabled`.
  4. **Personalization**: Live theme (**Crimson / Ice Cyan / Emerald**) + **4 procedural wallpapers** previewed behind the wizard.
  5. **Finalize & Boot**: Writes `/etc/nyx.conf`, `/etc/user.conf`, and `/etc/nyx.setup_done`.
- **Obsidian Glass 2.5 Wallpapers & Compositor Fluidity**:
  - **4 cached procedural wallpapers** (`Obsidian Glow`, `Midnight Aurora`, `Cyber Grid`, `Deep Carbon`) persisted via `wallpaper=` in `/etc/nyx.conf`.
  - **Fast cursor backing-store overlay + dirty-rect VRAM blit** (`gfx_present_rect`) so cursor moves skip full-screen redraws and blur passes.
  - Titlebar **`-` (minimize)**, **`[]` (maximize/restore)**, **`x` (close)**, bottom-right **resize grips**, and subtle hover/focus polish.
- **Optional Local Lock Screen**: Setting a PIN in OOBE adds **`PWR -> Lock Screen`** (and `lock` shell command) with a blurred/dimmed overlay.
- **`v3.0.1` UI Fixes Carried Over**: 16 px clean gap between `Sound ON` pill and `Test Sound` in **Settings**; clean default `http://example.com` URL in **Nyx Web**.
- **App Launcher & Expanded 12-App Suite**: Dock **`Apps`** button opens a frosted drawer showing all 12 native apps with shortcut hints and capability badges.

---

## Live Demo & Visual Telemetry

> **Full Demo Recording:** [`docs/media/nyx-v3-demo.mp4`](docs/media/nyx-v3-demo.mp4) *(146.9 MiB local capture — attach via GitHub Releases / compressed MP4 for inline playback)*

| Obsidian Glass — Clean Boot & Terminal | Isolated `CR3` Matrix & Capability Gate |
| :---: | :---: |
| ![Nyx OS Obsidian Glass Desktop](docs/screenshots/desktop-hero.png) | ![Privacy & Tasks CR3 Isolation & CAP_NET](docs/screenshots/privacy-cr3-caps.png) |
| *Atmospheric mesh wallpaper, frosted 32 px top bar, floating dock, centered **Terminal**.* | *Per-process isolated `CR3` PML4s, active capability masks, live `NET STATS`, and `[DENY]` audit box.* |

| **Nyx Web** (`HTTP/1.0` + DNS) | **Files — NyxFS** (Persistent ATA Storage) |
| :---: | :---: |
| ![Nyx Web HTTP/1.0 Browser](docs/screenshots/nyx-web.png) | ![Files - NyxFS Browser](docs/screenshots/files-nyxfs.png) |
| *Minimalist `CAP_NET`-gated browser with Back/Reload/Go, auto-`http://`, and HTML-to-text reader.* | *Persistent `NYXFS001` browser with New File/Folder, Delete, Open in Pad, and Run in Term.* |

| **About Nyx** Telemetry Card | Live **Ice Cyan** Theme + `PWR` Menu |
| :---: | :---: |
| ![About Nyx System Telemetry](docs/screenshots/about-nyx.png) | ![Obsidian Glass Ice Cyan Theme & PWR Menu](docs/screenshots/theme-ice-cyan.png) |
| *Compact kernel image, physical RAM, kernel heap, CPUID, storage mode, and E1000 status.* | *Real-time accent switching (**Crimson / Ice Cyan / Emerald**), multi-window stacking, and **`PWR`** popup.* |

---

## Target Hardware & Footprint Invariants (`v4.2.1`)

| Artifact / Runtime Telemetry | Measured Value | Engineering Target |
| :--- | :--- | :--- |
| Kernel ELF (`build/nyx.elf`) | **`397K`** | Minimal freestanding higher-half ELF |
| Bootable ISO (`build/nyx.iso`) | **`4.4M`** (`2212` sectors) | Compact hybrid BIOS + UEFI Live ISO |
| Persistent Disk (`build/nyx_disk.img`) | **`8.0M`** (raw ATA IDE) | Survives reboots (`NYXFS002`, auto-migrates `NYXFS001`) |
| `build/user/hello.elf` | **`9.6K`** | Static freestanding Ring 3 C binary (`libnyx`) |
| `build/user/sysstat.elf` | **`9.5K`** | Static freestanding Ring 3 C binary (`libnyx`) |
| `build/user/nyxcat.elf` | **`9.3K`** | Static freestanding Ring 3 C binary (`libnyx`) |
| `build/user/mallory.elf` | **`11K`** | Hostile Ring 3 regression binary (`mem` / `vault` / `beacon`) |
| Idle Physical RAM (desktop) | **`~8 / 253 MB`** (`245 MB` free) | `< 300 MB` (hard ceiling `< 800 MB`) |
| Ghost Mode pcap check | **`24 bytes`** | Empty pcap header only (0 leaked frames) |
| Compiler Hygiene | **`0 warnings`** | `-std=gnu11 -O2 -Wall -Wextra -Werror` |

*(Tip: To replay the first-boot OOBE Setup Wizard on persistent disk, delete `build/nyx_disk.img` or run `setup` in Terminal.)*

---

## Layered Architecture

```text
+-------------------------------------------------------------------------+
|                    Ring 3 User Space (CPL=3, Isolated CR3)              |
|  /bin/hello.elf   /bin/sysstat.elf   /bin/nyxcat.elf   user_rogue       |
|  Static C ELF64 linked with libnyx (user/libnyx/)     net_rogue         |
+-------------------------------------------------------------------------+
|                    Obsidian Glass 2.5 Desktop Engine                    |
|  Setup/OOBE Wizard · Lock Screen · 4 Wallpapers · Fast Cursor Blit      |
|  Apps Drawer · 12 Native Apps · 3 Live Accent Themes · AA DejaVu Fonts  |
+-------------------------------------------------------------------------+
|                 Capability & Syscall Gate (SYSCALL / SYSRET)            |
|  STAR / LSTAR / SFMASK · Per-task TSS rsp0 · Optional COMPAT_POSIX      |
|  CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ | CAP_FS_WRITE | CAP_NET | ADMIN |
|  Unauthorized calls -> -EPERM + crimson [DENY] security audit log       |
+-------------------------------------------------------------------------+
|                       Nyx Micro-Monolithic Core (Ring 0)                |
|  GDT/TSS · IDT/PIC/PIT (100 Hz) · Preemptive Scheduler + task_kill()    |
|  PMM (4 KiB bitmap) · Kernel Heap (512 KiB) · 4-Level VMM (User PML4s)  |
|  NyxFS (64 nodes) -> ATA PIO (NYXFS001) or Live Ramdisk Fallback        |
|  PCI -> Intel E1000 -> ARP / IPv4 / ICMP / UDP / DNS / TCP / HTTP 1.0   |
|  Audio (PC Speaker + AC97 probe) · CPUID hw_probe · Config (/etc/*.conf)|
+-------------------------------------------------------------------------+
|         Limine v9.x Boot Menu (Desktop / Safe CLI) · x86_64 Bare Metal  |
+-------------------------------------------------------------------------+
```

---

## Native App Suite (`v3.2` — 15 Apps)

| # | App | Shortcut | Capability Badge | Summary |
| :-: | :--- | :---: | :---: | :--- |
| 0 | **Terminal** | `Ctrl+T` | `CAP_ADMIN` | Interactive shell with dual capture & `exec` runner |
| 1 | **Files — NyxFS** | `Ctrl+F` | `CAP_FS_RW` | New File, New Folder, Delete, Open in Pad, Run in Term |
| 2 | **Privacy & Tasks** | Dock | `CAP_ADMIN` | Isolated `CR3` matrix, **Kill PID**, `NET STATS`, `[DENY]` log |
| 3 | **Nyx Web** | `Ctrl+W` | `CAP_NET` | Back, Reload, Go, auto-`http://`, HTML-to-text reader |
| 4 | **Nyx Pad** | `Ctrl+E` | `CAP_FS_RW` | New, Open, Save (persists to `NYXFS001`), line/byte count |
| 5 | **Nyx Calc** | Dock | `CAP_NONE` | Offline integer calculator (`+ - * / C Backspace`) |
| 6 | **Settings** | Dock | `CAP_FS_RW` | 7-tab Unified Hub + persistent **Save All Settings** bar |
| 7 | **About Nyx** | Dock | `CAP_NONE` | `v3.2` telemetry card (disk mode, RAM/Heap bars, CPUID, E1000) |
| 8 | **Nyx Monitor** | Apps | `CAP_CLOCK` | Live RAM/Heap bars, uptime, disk mode, active task list |
| 9 | **Nyx Clock** | Apps | `CAP_CLOCK` | Live uptime clock, Stopwatch (Start/Pause/Reset), Timer + beep |
| 10 | **Nyx Draw** | Apps | `CAP_NONE` | Smooth 32bpp pixel sketch canvas with 5 color swatches |
| 11 | **Nyx Pkg** | Apps | `CAP_FS_READ` | Offline manager for bundled `/bin/*.elf` Ring 3 packages |
| 12 | **Nyx Vault** | Apps | `CAP_FS_RW` | Authenticated `NYXVLT01` vault (PBKDF2 + ChaCha20 + HMAC-SHA256) |
| 13 | **Nyx Viewer** | Apps | `CAP_FS_READ` | Read-only Text / Hex-dump file inspector for `NyxFS` |
| 14 | **Nyx Backup** | Apps | `CAP_FS_RW` | Snapshot & restore `/etc/nyx.conf` + `/etc/user.conf` |

### Window Management & Shortcuts
- `Ctrl+Space` (or top-bar `Search`) — Open **Spotlight** universal launcher (apps, files, Settings tabs, commands, math)
- `Alt+Left` / `Alt+Right` (or drag to left/right edge) — Snap focused window to 50% half-screen
- Drag to top edge (or titlebar `[]`) — Maximize / restore window
- `Alt+Tab` — Cycle visible windows · `Ctrl+T/F/W/E/Q` — Open/focus/close core apps
- Top-right `NET`/`CAPS`/RAM/clock — Toggle **Control Center** popover
- `ESC` or `CLI` — Return to text `nyx>` shell · `PWR` — Lock / Reboot / Halt

---

## Verified Boot Modes (`v3.1`)

### Mode 1: Standalone Live ISO-only (Zero Disk Attached)
```text
[OK] ATA disk not attached (RAM-only NyxFS mode)
[OK] NyxFS live ramdisk active (defaults + /bin/*.elf, no ATA disk)
[OK] Config loaded: user=user profile=strict theme=crimson wp=glow setup_done=no telemetry=disabled
[OK] CR3 isolation verified: pid1=0x00000000001AF000 != pid2=0x00000000001BB000
[DENY] pid=4 (net_rogue) syscall=SYS_NET_PING missing=CAP_NET
[OK] Entering Obsidian Glass 2.5 desktop (ESC or CLI returns)...
```

### Mode 2: Persistent ATA Disk (`NYXFS001`) Across Reboot
- **Boot 1**: `NyxFS restored from ATA disk (7 nodes)` -> `setup_done=no` -> OOBE wizard saves `/etc/nyx.conf`, `/etc/user.conf`, and `/etc/nyx.setup_done`.
- **Boot 2**: `NyxFS restored from ATA disk (9 nodes)` -> `setup_done=yes` -> boots straight into Obsidian Glass 2.5 with saved policy, theme, wallpaper, and user account.

---

## `libnyx` — Freestanding C Userland SDK

Any `.c` file placed under `user/` is automatically compiled against `user/libnyx/` and linked statically at `0x00900000` into `build/user/*.elf`:

```bash
make userland   # Build standalone /bin/*.elf targets only
```

## Shell Command Reference

| Category | Commands |
| :--- | :--- |
| **System & OOBE** | `help`, `gui`, `setup` / `installer`, `lock`, `apps`, `disk-status`, `sysinfo`, `hwinfo`, `posix-info`, `mem`, `uptime`, `clear`, `echo`, `test-heap`, `panic`, `reboot`, `halt` |
| **Audio** | `beep <freq> <ms>`, `sound-test` (3-note Nyx chord: `440/554/659 Hz`) |
| **Tasks & Privacy** | `ps` (includes `CR3` & `CAPS`), `caps`, `spawn-demo`, `run-user`, `test-privacy`, `test-net-privacy` |
| **NyxFS & Storage** | `ls`, `mkdir <path>`, `cat <path>`, `touch <path>`, `write <path> <text>`, `rm <path>`, `sync`, `disk-test` |
| **Programs** | `exec <path>` (e.g. `exec /bin/hello.elf`, `exec /bin/sysstat.elf`, `exec /bin/nyxcat.elf`) |
| **PCI & Network** | `lspci`, `ifconfig`, `netstat`, `ping <ip>`, `dns <domain>`, `curl <url>` / `http <url>` |

---

## Quick Start (WSL Ubuntu + QEMU on Windows 11)

```bash
# 1. Install toolchain inside WSL Ubuntu
sudo apt update && sudo apt install -y build-essential git xorriso qemu-system-x86

# 2. Build Nyx OS v3.1 release
cd /mnt/d/Nyx
make release
```

**Live ISO-only (no disk):**
```powershell
& 'C:\Program Files\qemu\qemu-system-x86_64.exe' `
  -drive file=d:\Nyx\build\nyx.iso,if=ide,bus=1,unit=0,media=cdrom,readonly=on `
  -m 256M -serial stdio -no-reboot -no-shutdown -name "Nyx OS v3.1 Live"
```

**Persistent Disk (`NYXFS001`):**
```powershell
& 'C:\Program Files\qemu\qemu-system-x86_64.exe' `
  -drive file=d:\Nyx\build\nyx.iso,if=ide,bus=1,unit=0,media=cdrom,readonly=on `
  -drive file=d:\Nyx\build\nyx_disk.img,format=raw,if=ide,bus=0,unit=0,media=disk `
  -netdev user,id=net0 -device e1000,netdev=net0 `
  -m 256M -serial stdio -no-reboot -no-shutdown -name "Nyx OS v3.1"
```

---

## License & Attribution

Released under the **MIT License**.
Built by **Arjun Ramesh** — **[CrixxLabs](https://github.com/CrixxLabs/nyx)**.
