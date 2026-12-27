# HyperKernel_A71

Custom Linux `4.14` kernel for **Samsung Galaxy A71 4G (`SM-A715F` / `a71` / `sm7150`)**, built from `pascua28/android_kernel_samsung_sm7150` (`seventeen`) for **Project Hyper Lite+** (`HyperOS 3.0`, Android 16) and standalone use.

## Phase 1 Baseline Features (`v1.0-hyper-a71`)
- **Compiler**: Google Clang (`clang-r639965` / LLVM 24) with **ThinLTO** (`CONFIG_LTO_CLANG=y`)
- **Filesystem**: Native **EROFS** (`CONFIG_EROFS_FS=y`, `CONFIG_EROFS_FS_PCPU_KTHREAD_HIPRI=y`) + F2FS compression
- **Networking**: **TCP BBR** (default congestion control), `fq_codel`, **WireGuard**
- **Memory & I/O**: **ZRAM** with **ZSTD**, **BFQ** + **mq-deadline** + **Kyber** I/O schedulers
- **Root & Stealth**: In-tree **KernelSU + SuSFS** (inactive until Manager app is installed) + optional `susfs4ksu-lkm` module
- **Cleanups**: Reduced kernel debug overhead (`SCHED_DEBUG`, `SCHEDSTATS`, `NTFS_DEBUG` disabled)
- **TrustZone safe**: No CPU/GPU frequency or voltage overclocking

## Installation (Standalone)
1. Download `HyperKernel-a71-<tag>-AnyKernel3.zip` from [**Releases**](https://github.com/stick199/HyperKernel_A71/releases).
2. Flash via **TWRP** or **OrangeFox Recovery** (back up `boot` and `dtbo` first).
3. Reboot to system.

## Credits
- **pascua28** — `PrimeKernel` (`android_kernel_samsung_sm7150`) base
- **LineageOS** & **Haky86** — Galaxy A71 device bring-up
- **KernelSU** / **SuSFS** / **osm0sis (AnyKernel3)**

Maintained by **[@stick199](https://github.com/stick199)** under **GPLv2** (Linux kernel license).
