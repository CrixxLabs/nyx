# Nyx OS — v3.1 (Obsidian Glass 2.5)

> **Privacy by Capability. Isolation by Hardware. Speed by Minimalism.**
> A standalone, bare-metal, 64-bit, privacy-first operating system engineered from scratch in C and x86_64 Assembly on the Limine boot protocol by **CrixxLabs**.

**`x86_64 Bare Metal`** · **`Live ISO + Ramdisk`** · **`Guided Privacy-First OOBE`** · **`Ring 3 CR3 Isolation`** · **`253K Kernel ELF`** · **`4.2M Hybrid ISO`** · **`Obsidian Glass 2.5`** · **`Zero Warnings (-Wall -Wextra -Werror)`**

---

## What's New in `v3.1` — First-Level Standalone OS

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

## Target Hardware & Footprint Invariants (`v3.1`)

| Artifact / Runtime Telemetry | Measured Value | Engineering Target |
| :--- | :--- | :--- |
| Kernel ELF (`build/nyx.elf`) | **`253K`** | Minimal freestanding higher-half ELF |
| Bootable ISO (`build/nyx.iso`) | **`4.2M`** (`2140` sectors) | Compact hybrid BIOS + UEFI Live ISO |
| Persistent Disk (`build/nyx_disk.img`) | **`8.0M`** (raw ATA IDE) | Survives reboots (`NYXFS001` @ LBA `2048+`) |
| `build/user/hello.elf` | **`9.6K`** | Static freestanding Ring 3 C binary (`libnyx`) |
| `build/user/sysstat.elf` | **`9.5K`** | Static freestanding Ring 3 C binary (`libnyx`) |
| `build/user/nyxcat.elf` | **`9.3K`** | Static freestanding Ring 3 C binary (`libnyx`) |
| Idle Physical RAM (desktop) | **`~9 / 254 MB`** (`245 MB` free) | `< 300 MB` (hard ceiling `< 800 MB`) |
| Compiler Hygiene | **`0 warnings`** | `-std=gnu11 -O2 -Wall -Wextra -Werror` |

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

## Native App Suite (`v3.1` — 12 Apps)

| # | App | Shortcut | Capability Badge | Summary |
| :-: | :--- | :---: | :---: | :--- |
| 0 | **Terminal** | `Ctrl+T` | `CAP_ADMIN` | Interactive shell with dual capture & `exec` runner |
| 1 | **Files — NyxFS** | `Ctrl+F` | `CAP_FS_RW` | New File, New Folder, Delete, Open in Pad, Run in Term |
| 2 | **Privacy & Tasks** | Dock | `CAP_ADMIN` | Isolated `CR3` matrix, **Kill PID**, `NET STATS`, `[DENY]` log |
| 3 | **Nyx Web** | `Ctrl+W` | `CAP_NET` | Back, Reload, Go, auto-`http://`, HTML-to-text reader |
| 4 | **Nyx Pad** | `Ctrl+E` | `CAP_FS_RW` | New, Open, Save (persists to `NYXFS001`), line/byte count |
| 5 | **Nyx Calc** | Dock | `CAP_NONE` | Offline integer calculator (`+ - * / C Backspace`) |
| 6 | **Settings** | Dock | `CAP_FS_RW` | Themes, 4 wallpapers, audio, privacy policy, user/PIN, OOBE reset |
| 7 | **About Nyx** | Dock | `CAP_NONE` | `v3.1` telemetry card (disk mode, RAM/Heap bars, CPUID, E1000) |
| 8 | **Nyx Monitor** | Apps | `CAP_CLOCK` | Live RAM/Heap bars, uptime, disk mode, active task list |
| 9 | **Nyx Clock** | Apps | `CAP_CLOCK` | Live uptime clock, Stopwatch (Start/Pause/Reset), Timer + beep |
| 10 | **Nyx Draw** | Apps | `CAP_NONE` | Smooth 32bpp pixel sketch canvas with 5 color swatches |
| 11 | **Nyx Pkg** | Apps | `CAP_FS_READ` | Offline manager for bundled `/bin/*.elf` Ring 3 packages |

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
