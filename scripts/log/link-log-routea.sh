#!/bin/bash
# Route A kernel with the Amethyst boot log linked in (M4-log + logger): BUILD ONLY, never touches the phone.
# 1. build-log.py compiles BootLog, BootLogStandins, AmethystCpuIdle, BootLogMonitor and (bsd recipe) BootCrashExport, gen-standins.py + build-stubs.py the remaining weak stand-ins, against the xnu build tree's recipe.
# 2. build-routea.sh builds the kernel with configs/bootlog.overlay (UFS_READ_ONLY=n, CONFIG_XNU_EXTRA_LD_ARCHIVES = those objects); the
#    xnu patch amethyst-boot-log-hook.patch (patches/xnu/series) calls amethyst_boot_log_start() after bsd_autoconf(). `unixnu build kernel`
#    prelinks the result, so there is no separate prelink step. SHENG_LOG=1 puts sheng-log=1 and SHENG_AKS=1 sheng-aks=1 in the boot args (the logger is inert without sheng-log=1; M4 args).
# Same seed as M4-log (seed-skipsetup.packed). Output never overwrites an existing image.
# log3: BootCrashExport.o (sheng-crash-export=10 streams the CrashReporter .ips files into the export region every 10 s) and
#       msgbuf=1048576 (the kernel's maximum, MAX_MSG_BSIZE; fills the 1 MiB message area, which held only the default 128 KiB).
# log4: + amethyst-exit-reason=1 (prints every userspace exit reason string, e.g. _objc_fatal's, to the msgbuf) and
#       amethyst-corpses=30 (corpses in flight, stock 5); both from patches/xnu/amethyst-exit-reason-corpses.patch, off without the args.
# log5: + sheng-cryptex-os=1 (patches/xnu/amethyst-cryptex-os-graft.patch: SystemOS System/usr shown at /private/preboot/Cryptexes/OS,
#       so /System/Cryptexes/OS resolves; no GPU add-on; each stage printed as amethyst-cryptex-os: ...), off without the arg.
# union1: LOG_EXTRA_OVERLAYS=$DEV/configs/union.overlay (SystemOS as union over /) with the log5 args minus sheng-cryptex-os.
# union2: union1 + amethyst-exc-log=1 (patches/xnu/amethyst-exc-log.patch: user hardware exceptions with ESR/FAR/PC/LR and image+offset).
# display1: LOG_EXTRA_OVERLAYS="$DEV/configs/union.overlay $DEV/configs/display.overlay" with union2's args plus the offline-legacy-*
#       display set and sheng-gpu-power=0 (PLAN-m5-display.md).
# display2: display1 + sheng-aks-nopasscode=1 (AppleKeyStore stand-in in the display archive: no passcode, unlocked since boot).
# display3: display2 + amethyst-home-once=3 (ShengHidInput NativeHidInput in the display archive; three synthetic Home presses after the
#       lock screen's frame stall; software only).
# display4: display3 with the press trigger fixed (gaps only between real frames, 15 s apart, 420 s fallback), amethyst-home-once=5.
# display5 (boot-m5-display5.img): display4 + sheng-smp=1 armcpu-spi-ipi=1 armcpu-self-ipi=1 (diag7's SMP) + sheng-fb-scan=0; sheng-fb-wc
#       is built in but off (not passed).
# display6 (boot-m5-display6.img): display5 + sheng-fb-wc=1 + amethyst-home-widget=10 (Home presses keyed on WidgetRenderer_Default).
#       EXTRA_KERNEL_ARGS overrides them; EXTRA_KERNEL_ARGS= (empty) gives log2's boot args.
# touch1a (boot-m5-touch1a.img): display6 + LOG_TOUCH=1: build-touch.py builds the touch archive and configs/touch.overlay force-loads it;
#       the display archive carries the patched NativeHidInput (0001 + 0002) and AmethystTouchHooks.cpp. No touch boot args: same args as
#       display6.
# touch1b (boot-m5-touch1b.img): touch1a's kernel (SKIP_KERNEL=1) + amethyst-touch-snapshot=1 (read-only GCC/TLMM; SE0 and SMMU only
#       if the QUP0 clocks read on). No code change.
# touch1c (boot-m5-touch1c.img): touch1b's kernel + amethyst-touch-snapshot=2 (adds the one QUP0 clock vote, GCC 0x152008 |= 0x7c0000).
# touch2b1/2b2 (boot-m5-touch2b1.img, boot-m5-touch2b2.img): 2a's args + amethyst-touch-goodix=1, amethyst-home-touch-gate=2; one kernel.
# touch2a1/2a2 (boot-m5-touch2a1.img, boot-m5-touch2a2.img): one kernel (LOG_TOUCH=1) with the 2a evidence/verdict code, the
#       amethyst-touch-nolog entry (BootLog.c) and the Home gate; args add amethyst-touch-loopback=1 amethyst-home-touch-gate=1.
#       2a1: LOG_SHENG_LOG=0 (sheng-log=0, no flash writes) + amethyst-touch-nolog=1. 2a2: SKIP_KERNEL=1, sheng-log=1.
# touch1d (boot-m5-touch1d.img): touch1c + amethyst-touch-dma-preflight=1 (retained 8 KiB DMA buffer, SMMU route planned read-only, no commit).
# Usage: UNIXNU_UNIQUE_CHIP_ID=<hex> scripts/log/link-log-routea.sh [out.img]   (default ~/unixnu/boot-m4-log5.img)
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); DEV=$(cd "$HERE/../.." && pwd)
OUT=${1:-$HOME/unixnu/boot-m4-log5.img}
python3 "$HERE/build-log.py"
python3 "$HERE/gen-standins.py"   # weak zero stand-ins for BootLog.c's optional probes that this board does not build
python3 "$HERE/build-stubs.py"
for o in BootLog BootLogStandins AmethystCpuIdle BootLogMonitor BootLogStubsGenerated BootCrashExport; do test -f "$HERE/$o.o"; done
if [ "${LOG_TOUCH:-0}" = 1 ]; then
  python3 "$HERE/build-touch.py"
  LOG_EXTRA_OVERLAYS="${LOG_EXTRA_OVERLAYS:+$LOG_EXTRA_OVERLAYS }$DEV/configs/touch.overlay"
fi
export EXTRA_OVERLAYS="$DEV/configs/bootlog.overlay${LOG_EXTRA_OVERLAYS:+ $LOG_EXTRA_OVERLAYS}" SHENG_LOG=${LOG_SHENG_LOG:-1} SHENG_AKS=1
export EXTRA_KERNEL_ARGS=${EXTRA_KERNEL_ARGS-msgbuf=1048576 sheng-crash-export=10 amethyst-exit-reason=1 amethyst-corpses=30 sheng-cryptex-os=1}
export DATA_RAMDISK=${DATA_RAMDISK:-$HOME/unixnu/seed/out/seed-skipsetup.packed} OUT_IMG=$OUT
exec "$DEV/scripts/build-routea.sh"
