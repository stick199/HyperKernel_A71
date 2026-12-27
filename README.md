# HyperKernel_A71

Custom Linux `4.14` kernel for **Samsung Galaxy A71 4G (`SM-A715F` / `a71` / `sm7150`)**, built from `pascua28/android_kernel_samsung_sm7150` (`seventeen`) for **Project Hyper Lite+** (`HyperOS 3.0`, Android 16) and standalone use.

## Features (`v1.1-hyper-a71`)
- **Compiler**: Google Clang (`clang-r639965` / LLVM 24) with **ThinLTO** (`CONFIG_LTO_CLANG=y`)
- **Filesystem**: Native **EROFS** (`CONFIG_EROFS_FS=y`, `CONFIG_EROFS_FS_PCPU_KTHREAD_HIPRI=y`) + F2FS compression
- **Qualcomm Sound Control** (Bolero RX/TX + WCD937x + TAS2562):
  - `/sys/kernel/sound_control/headphone_gain` (`<L> <R>`, `-20..+20` dB)
  - `/sys/kernel/sound_control/mic_gain` (`-20..+20` dB)
  - `/sys/kernel/sound_control/speaker_gain` (`-10..+6` step offset, clamped safely to hardware max)
  - `/sys/kernel/sound_control/high_perf_mode` (`0`/`1` — forces WCD937x `LOHIFI` headphone power mode)
- **KCAL Display Calibration** (Qualcomm DRM/SDE DSPP):
  - `/sys/devices/platform/kcal_ctrl.0/{kcal,kcal_min,kcal_enable,kcal_invert,kcal_hue,kcal_sat,kcal_val,kcal_cont}`
  - `/sys/module/msm_drm/parameters/kcal_{red,green,blue,hue,sat,val,cont}`
- **Boeffla Wakelock Blocker**:
  - `/sys/class/misc/boeffla_wakelock_blocker/{wakelock_blocker,wakelock_blocker_default,version,debug}`
- **USB Fast Charge & Samsung Bypass Charging**:
  - `/sys/kernel/fast_charge/force_fast_charge` (default `1` = 900 mA PC USB, AICL & thermal limits stay active)
  - `/sys/kernel/fast_charge/usb_charge_level` (`500..1500` mA)
  - Native Samsung bypass / battery limit: `/sys/class/power_supply/battery/batt_slate_mode` & `store_mode`
- **Scheduler & Smoothness**: Tuned `schedutil` (`up_rate_limit_us=500`, `down_rate_limit_us=20000`) + `CONFIG_WQ_POWER_EFFICIENT_DEFAULT=y`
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
- **Lord Boeffla** (Wakelock Blocker), **savoca** (KCAL concept), **faux123** (Sound Control concept), **Yank555** (Fast Charge concept)
- **KernelSU** / **SuSFS** / **osm0sis (AnyKernel3)**

Maintained by **[@stick199](https://github.com/stick199)** under **GPLv2** (Linux kernel license).
