# Nyx OS — v3.0 (Obsidian Glass 2.0)

> **Privacy by Capability. Isolation by Hardware. Speed by Minimalism.**
> A bare-metal, 64-bit, privacy-first operating system engineered from scratch in C and x86_64 Assembly on the Limine boot protocol by **CrixxLabs**.

**`x86_64 Bare Metal`** · **`Ring 3 CR3 Isolation`** · **`Zero Ambient Authority`** · **`218K Kernel ELF`** · **`8 / 254 MB Idle RAM`** · **`Obsidian Glass 2.0`** · **`Zero Warnings (-Wall -Wextra -Werror)`**

---

## Live Demo & Visual Telemetry

> **Full Demo Recording:** [`docs/media/nyx-v3-demo.mp4`](docs/media/nyx-v3-demo.mp4) *(146.9 MiB local capture — attach via GitHub Releases / compressed MP4 for inline playback)*

| Obsidian Glass 2.0 — Clean Boot & Terminal | Isolated `CR3` Matrix & Capability Gate |
| :---: | :---: |
| ![Nyx OS v3.0 Obsidian Glass Desktop](docs/screenshots/desktop-hero.png) | ![Privacy & Tasks CR3 Isolation & CAP_NET](docs/screenshots/privacy-cr3-caps.png) |
| *Atmospheric mesh wallpaper, frosted 32 px top bar, floating 8-icon dock, centered **Terminal**.* | *Per-process isolated `CR3` PML4s, active capability masks, live `NET STATS`, and `[DENY]` audit box.* |

| **Nyx Web** (`HTTP/1.0` + DNS) | **Files — NyxFS** (Persistent ATA Storage) |
| :---: | :---: |
| ![Nyx Web HTTP/1.0 Browser](docs/screenshots/nyx-web.png) | ![Files - NyxFS Browser](docs/screenshots/files-nyxfs.png) |
| *Minimalist `CAP_NET`-gated browser with URL bar, `Go` trigger, and HTML-to-text reading pane.* | *Persistent `NYXFS001` browser displaying `/etc/nyx.conf`, `/etc/motd`, and Ring 3 `/bin/*.elf` binaries.* |

| **About Nyx** Telemetry Card | Live **Ice Cyan** Theme + `PWR` Menu |
| :---: | :---: |
| ![About Nyx System Telemetry](docs/screenshots/about-nyx.png) | ![Obsidian Glass 2.0 Ice Cyan Theme & PWR Menu](docs/screenshots/theme-ice-cyan.png) |
| *`248 KiB` in-memory kernel, `8 / 254 MB` physical RAM, `28 / 512 KB` kernel heap, CPUID & E1000 status.* | *Real-time accent switching (**Crimson / Ice Cyan / Emerald**), multi-window stacking, and **`PWR`** popup.* |

---

## Target Hardware & Footprint Invariants

| Artifact / Runtime Telemetry | Measured Value | Engineering Target |
| :--- | :--- | :--- |
| Kernel ELF (`build/nyx.elf`) | **`218K`** (248 KiB in-memory) | Minimal freestanding higher-half ELF |
| Bootable ISO (`build/nyx.iso`) | **`4.2M`** (`2122` sectors) | Compact hybrid BIOS + UEFI image |
| Persistent Disk (`build/nyx_disk.img`) | **`8.0M`** (raw ATA IDE) | Survives reboots (`NYXFS001` @ LBA `2048+`) |
| `build/user/hello.elf` | **`9.6K`** | Static freestanding Ring 3 C binary (`libnyx`) |
| `build/user/sysstat.elf` | **`9.5K`** | Static freestanding Ring 3 C binary (`libnyx`) |
| `build/user/nyxcat.elf` | **`9.3K`** | Static freestanding Ring 3 C binary (`libnyx`) |
| Idle Physical RAM (desktop) | **`8 / 254 MB`** (`245 MB` free) | `< 300 MB` (hard ceiling `< 800 MB`) |
| Kernel Heap Usage (desktop) | **`28 / 512 KB`** | Zero leaks, 16-byte aligned free-list |
| Compiler Hygiene | **`0 warnings`** | `-std=gnu11 -O2 -Wall -Wextra -Werror` |

---

## Layered Architecture

```text
+-------------------------------------------------------------------------+
|                    Ring 3 User Space (CPL=3, Isolated CR3)              |
|  /bin/hello.elf   /bin/sysstat.elf   /bin/nyxcat.elf   user_rogue       |
|  Static C ELF64 linked with libnyx (user/libnyx/)     net_rogue         |
+-------------------------------------------------------------------------+
|                    Obsidian Glass 2.0 Desktop Engine                    |
|  Frosted Blur · Mesh Wallpaper · AA DejaVu Fonts · 3 Live Themes        |
|  Terminal · Files · Privacy & Tasks · Web · Pad · Calc · Set · About    |
+-------------------------------------------------------------------------+
|                 Capability & Syscall Gate (SYSCALL / SYSRET)            |
|  STAR / LSTAR / SFMASK · Per-task TSS rsp0 · Optional COMPAT_POSIX      |
|  CAP_CONSOLE | CAP_CLOCK | CAP_FS_READ | CAP_FS_WRITE | CAP_NET | ADMIN |
|  Unauthorized calls -> -EPERM + crimson [DENY] security audit log       |
+-------------------------------------------------------------------------+
|                       Nyx Micro-Monolithic Core (Ring 0)                |
|  GDT/TSS · IDT/PIC/PIT (100 Hz) · Preemptive Round-Robin Scheduler      |
|  PMM (4 KiB bitmap) · Kernel Heap (512 KiB) · 4-Level VMM (User PML4s)  |
|  NyxFS (64 nodes) -> ATA PIO (0x1F0, NYXFS001) · ELF64 PT_LOAD Loader   |
|  PCI (0xCF8/0xCFC) -> Intel E1000 -> ARP / IPv4 / ICMP / UDP / DNS / TCP|
|  HTTP/1.0 GET Client · Audio (PC Speaker + AC97 probe) · CPUID hw_probe |
+-------------------------------------------------------------------------+
|                Limine v9.x Boot Protocol · x86_64 Bare Metal            |
|          Higher-Half Mapping (0xffffffff80000000) · COM1 (0x3F8)        |
+-------------------------------------------------------------------------+
```

---

## Subsystem Matrix (`v0.1 -> v3.0`)

| Subsystem | Source | Status | Technical Summary |
| :--- | :--- | :---: | :--- |
| Boot & Console | `main.c`, `serial.c`, `framebuffer.c` | Complete | Limine `v9.x-binary`, higher-half x86_64, COM1 (`0x3F8`), 8x8 fallback font |
| CPU & Interrupts | `gdt.c`, `idt.c`, `isr.S` | Complete | 64-bit GDT + TSS (`0x28`), 256-vector IDT, 8259 PIC remap, 100 Hz PIT |
| Memory | `pmm.c`, `heap.c`, `vmm.c` | Complete | 4 KiB bitmap PMM, 512 KiB heap, 4-level paging, per-process user PML4s |
| Multitasking | `sched.c`, `switch.S` | Complete | Preemptive round-robin (20 ms quantum), safe `CR3` swap, dead-task reclaim |
| Syscalls & Caps | `syscall.c/.S`, `caps.c` | Complete | `SYSCALL`/`SYSRET`, zero ambient authority, bitmask enforcement, `[DENY]` log |
| POSIX-lite | `compat_posix.c` | Complete | Per-task `COMPAT_POSIX` translation layer, capabilities still enforced |
| Storage & VFS | `ata.c`, `nyxfs.c` | Complete | 28-bit LBA ATA PIO (`0x1F0`), 64-node VFS, persistent `NYXFS001` @ LBA `2048+` |
| ELF64 Loader | `elf.c`, `embedded_elf.S` | Complete | Parses `PT_LOAD` segments, zeroes `.bss`, spawns isolated Ring 3 tasks |
| Input | `keyboard.c`, `mouse.c` | Complete | PS/2 IRQ1 (Scancode Set 1 + GUI ring buffer + hotkeys) & IRQ12 3-byte mouse |
| PCI & Network | `pci.c`, `net.c`, `http.c` | Complete | Intel E1000 (`8086:100E`), ARP/IPv4/ICMP/UDP/DNS/TCP/HTTP 1.0 (`CAP_NET` gated) |
| Audio & Probe | `audio.c`, `hw_probe.c` | Complete | PC Speaker (PIT ch2), AC97 (`8086:2415`) detection, CPUID + AHCI/NVMe/xHCI scan |
| Desktop UI | `compositor.c`, `wm.c`, `apps.c`, `font_aa.c` | Complete | Frosted blur, AA DejaVu atlases, 3 live themes, minimize/resize, 8 native apps |

---

## Verified Boot Telemetry (`CR3` Isolation & `CAP_NET` Proof)

Captured verbatim from COM1 (`0x3F8`) on `Nyx OS v3.0`:

```text
=== NYX OS (CrixxLabs/nyx) v3.0 - Isolated CR3 + libnyx + Obsidian 2.0 ===
[OK] PMM online: 254 MiB free / 254 MiB usable (260220 KiB)
[OK] ATA PIO disk online (QEMU HARDDISK, 8 MiB)
[OK] NyxFS seeded (defaults + /bin/*.elf)
[OK] PCI bus online (6 devices detected)
[OK] Intel E1000 online (10.0.2.15, gw 10.0.2.2, CAP_NET gated)
[OK] Audio subsystem ready (PC Speaker (legacy PIT ch2))
[OK] Hardware probe: QEMU Virtual CPU version 2.5+ | CPUs=1 AHCI=0 NVMe=0 xHCI=0 Audio=0
[OK] CR3 isolation verified: pid1=0x00000000001AF000 != pid2=0x00000000001BB000
  [hello.elf] libnyx C app running in Ring 3 (PID 1, caps=0x0000000000000007, ticks=1)
  [hello.elf] /etc/motd: Welcome to Nyx OS (CrixxLabs/nyx) - privacy by capability.
  [sysstat.elf] PID=2  Ring 3 isolated CR3  CAPS=0x0000000000000007  uptime=10 ms
  [nyxcat.elf] /etc/nyx.conf (128 bytes):
# Nyx OS Default Privacy Policy
telemetry=disabled
ambient_authority=false
default_caps=CAP_NONE
ui_theme=crimson
sound=enabled
  [net_rogue] Ring 3 attempting SYS_NET_PING(10.0.2.2)...
[DENY] pid=4 (net_rogue) syscall=SYS_NET_PING missing=CAP_NET
  [net_rogue] Blocked by kernel (-EPERM). Exiting cleanly.
[OK] Entering Obsidian Glass 2.0 desktop (ESC or CLI returns)...
```

---

## `libnyx` — Freestanding C Userland SDK

Every `.c` file dropped into `user/` is automatically compiled against `user/libnyx/` and statically linked at `0x00900000` into `build/user/*.elf`:

```text
user/
  ├── libnyx/
  │   ├── nyx.h      # Syscall IDs, capability bitmasks, string/print declarations
  │   ├── crt0.S     # _start entry stub -> calls main() -> invokes SYS_EXIT
  │   ├── syscall.c  # SYS_EXIT, SYS_WRITE, SYS_GET_TICKS, SYS_FS_READ, SYS_YIELD, SYS_GET_CAPS, SYS_NET_PING, SYS_GET_PID
  │   └── string.c   # strlen, strcmp, memcpy, memset, print, print_dec, print_hex
  ├── hello.c        # -> /bin/hello.elf   (PID, caps, ticks, reads /etc/motd)
  ├── sysstat.c      # -> /bin/sysstat.elf (Ring 3 CR3 isolation & uptime)
  └── nyxcat.c       # -> /bin/nyxcat.elf  (reads /etc/nyx.conf via CAP_FS_READ)
```

```bash
make userland   # Build standalone /bin/*.elf targets only
```

---

## Shell Command Reference

| Category | Commands |
| :--- | :--- |
| **System** | `help`, `gui`, `sysinfo`, `hwinfo`, `posix-info`, `mem`, `uptime`, `clear`, `echo <text>`, `test-heap`, `panic`, `reboot`, `halt` |
| **Audio** | `beep <freq> <ms>`, `sound-test` (3-note Nyx startup chord: `440/554/659 Hz`) |
| **Tasks & Privacy** | `ps` (includes `CR3` & `CAPS`), `caps`, `spawn-demo`, `run-user`, `test-privacy`, `test-net-privacy` |
| **NyxFS & Storage** | `ls`, `cat <path>`, `touch <path>`, `write <path> <text>`, `rm <path>`, `sync`, `disk-test` |
| **Programs** | `exec <path>` (e.g. `exec /bin/hello.elf`, `exec /bin/sysstat.elf`, `exec /bin/nyxcat.elf`) |
| **PCI & Network** | `lspci`, `ifconfig`, `netstat`, `ping <ip>`, `dns <domain>`, `curl <url>` / `http <url>` |

## Obsidian Glass 2.0 Shortcuts

| Shortcut / Control | Action |
| :--- | :--- |
| `Alt+Tab` | Cycle focus across visible windows |
| `Ctrl+T` | Open / focus **Terminal** |
| `Ctrl+F` | Open / focus **Files — NyxFS** |
| `Ctrl+W` | Open / focus **Nyx Web** |
| `Ctrl+E` | Open / focus **Nyx Pad** (persistent text editor) |
| `Ctrl+Q` | Close currently focused window |
| Titlebar **`-`** / **`X`** | Minimize (keeps dock dot lit) / Close window |
| Bottom-right grip | Resize **Terminal**, **Files**, **Nyx Pad**, and **Nyx Web** |
| `ESC` or top-bar **`CLI`** | Return cleanly to the text `nyx>` shell |
| Top-bar **`PWR`** | Translucent popup menu with **Reboot** and **Halt OS** |
| **Settings** (`Set`) | Live **Crimson / Ice Cyan / Emerald** themes, audio toggle, **`Save Config`** |

---

## Quick Start (WSL Ubuntu + QEMU on Windows 11)

```bash
# 1. Install toolchain inside WSL Ubuntu
sudo apt update
sudo apt install -y build-essential git xorriso qemu-system-x86

# 2. Clean build (kernel ELF, libnyx userland, hybrid ISO, 8 MiB disk)
cd /mnt/d/Nyx
make release
```

Launch in QEMU (Windows PowerShell):

```powershell
& 'C:\Program Files\qemu\qemu-system-x86_64.exe' `
  -drive file=d:\Nyx\build\nyx.iso,if=ide,bus=1,unit=0,media=cdrom,readonly=on `
  -drive file=d:\Nyx\build\nyx_disk.img,format=raw,if=ide,bus=0,unit=0,media=disk `
  -netdev user,id=net0 -device e1000,netdev=net0 `
  -m 256M -serial stdio -no-reboot -no-shutdown `
  -name "Nyx OS v3.0 - Obsidian Glass 2.0"
```

---

## License & Attribution

Released under the **MIT License**.

Built by **Arjun Ramesh** — **[CrixxLabs](https://github.com/CrixxLabs/nyx)**.
