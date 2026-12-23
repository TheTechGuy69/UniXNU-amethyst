#!/bin/bash
set -uo pipefail
# W5c (2026-12-22, PLAN-wifi.md 51, owner decisions 2026-12-22): G8d boot 2 exactly (branch w5c from 74a5cf8 = the commit G8d boot 2 was
# built from: no fb+140 change, no slot 354, no scanout samples, no bake; the same add-on, supplicant and arguments) + amethyst-w5c.patch.
# The only argument change: amethyst-webkit-lc=1 -> 7 (image A: + the WebKit GPU grant + [w5c] rows) or 15 (image B: + Safari's
# GPU-process switches in the global preferences file). Image A here, then build-w5c-b.sh (image B from A's kernel, SKIP_KERNEL=1).
# Proofs after each image: the command line is G8d boot 2's but for that one value; the kernel has the [w5c] strings and none of
# G8d boot 3/4's display power, sample or bake strings. Below: G8d boot 2's script with its log, image and exit names renamed.
export AMETHYST_W5C=1
W5C_IMG=${W5C_IMG:-a}
# A2/B2 (PLAN-wifi.md 51.11, owner approval 2026-12-22): the same arguments (7, 15) on the A2/B2 kernel (amethyst-w5c.patch now also lets
# WebKit's GPU binary map/unmap its AGXDeviceUserClient's memory and read hw.pagesize, + pass/driver-call/IOSurface rows). Image A2 here,
# then B2 from A2's kernel. A and B (boot-m5-w5c-a/b.img) are kept as they were.
# A3 (PLAN-wifi.md 51.12, owner approval 2026-12-22): A2 + bit 16 = the [w5n] network rows and the [g8s] region rows, rows only (the
# offline leads did not prove a cause, so no fix and no second image). One image, amethyst-webkit-lc=23.
# A4 (owner 2026-12-23): A2 + the icon seed (seed-icons) and [icn] rows (32) + A3's [w5n]/[g8s] rows (16) + bit 64 (HID 0004: the bottom
# edge band 16 px, sides 16 px in the bottom 120 pt; a [w5t] row per bottom-row tap) + bit 128 (no more Home presses once the owner touches
# after press 1) + bit 256 (the -816/silent rules rest while the brightness is at the lock fade's minimum) = 503. One image.
# A5 (owner overnight 2026-12-23): A4 + HID 0005: bit 512 digit keys (hold Volume Up, tap a tenth of the width: 1 2 3 4 5 6 7 8 9 0),
# bit 1024 Home on Volume Down held 0.6-5 s; without bit 2048 the bottom band is 48 px again (bit 64 = [w5t] rows only) = 2039.
# A6 (owner overnight 2 2026-12-23): A5 + bit 4096 the digit guide (GPU probe draws 1-0 over the columns while Volume Up is held) + bit 8192
# the [w5s] Wi-Fi security rows (WifiNet, router join proof) + HID 0006 ([w5t] rows only on the 123 row, no Volume Up row) = 14327.
# A7 (owner 2026-12-23, after A6's router row = WPA/WPA2 mixed, group TKIP): A6 + bit 16384 scan records up to 1024 element bytes + bit
# 32768 TKIP as a mixed network's group cipher only (pairwise CCMP, RSN only, never WEP or WPA1) + [w7j] join rows, with the A7 supplicant
# (CI 51140110026, CDHash 70cef011) in its own add-on dir ~/unixnu/gpu-addon-g8d2-w7 = 63479.
# A8 (owner 2026-12-23, after A7: router joined + DHCP lease, but no general default route ever, PLAN-wifi.md 51.15): A7 + bit 65536 the
# [w5r] routing-socket default-route rows + bit 131072 the fallback (20 s after a lease with no general default v4: ours via en0 to the
# lease router; never over iOS's one; removed on link down/NAK/lease end/another router), WifiNet's DHCP hand-over = 260087.
# A9 (owner 2026-12-23, after A8: route added, public HTTP/HTTPS answered, but en0 never primary): A8 + bit 524288 WifiNet taps en0's
# frames into BPF (IPConfiguration's router ARP ran to its 60 s timeout every time: no taps) = 784375. No CPU rows in A9.
case "$W5C_IMG" in a|a2) W5C_MODE=7;; b|b2) W5C_MODE=15; export SKIP_KERNEL=1;; a3) W5C_MODE=23;; icn|icn-cc) W5C_MODE=39;; a4) W5C_MODE=503; export AMETHYST_W5D=1;; a5) W5C_MODE=2039; export AMETHYST_W5D=1 AMETHYST_W5E=1;; a6) W5C_MODE=14327; export AMETHYST_W5D=1 AMETHYST_W5E=1 AMETHYST_W5F=1;; a7) W5C_MODE=63479; export AMETHYST_W5D=1 AMETHYST_W5E=1 AMETHYST_W5F=1;; a8) W5C_MODE=260087; export AMETHYST_W5D=1 AMETHYST_W5E=1 AMETHYST_W5F=1;; a9) W5C_MODE=784375; export AMETHYST_W5D=1 AMETHYST_W5E=1 AMETHYST_W5F=1;; *) echo "w5c exit=1 (W5C_IMG must be a, b, a2, b2, a3, a4, a5, a6, a7, a8, a9, icn or icn-cc)"; exit 1;; esac
# G8d boot 1 (2026-12-20, PLAN-gpu-G8.md §13.27, owner decisions 2026-12-19): G8c boot 2 + the changed area (damage hint, shadow audits,
# band copies after 100 clean audits; amethyst-damage=0 would turn it off), the bandwidth vote to row 7 (18.6 GB/s) at 300 s (70/65 C guard kept),
# the read-only G8d-0 survey [g8z], [g8k] pipeline-cache row, primer at 30 s UI first, cache export at 540 s (the add-on's
# NativeAdrenoMetal.cacheexport, AMETHYST_CACHE_EXPORT=1). The plugin: the owner's gpu-addon CI run with patches/plugin/g8d-plugin.patch,
# unpacked into ~/unixnu/gpu-addon-g8d. Stage g8d (boot 1 = perf/tearing + survey), fifo.
export AMETHYST_G8D=1
export AMETHYST_G8D2=1
# H1c (2026-12-19, PLAN-h1.md, owner-approved): H1b + the final unmount pass on the trail (amethyst-halt-final.patch), BootLog cap 48, the
# power button through a separate built-in Consumer Control device (ShengHidInput 0003, AMETHYST_H1C=1). Stage h1c.
export AMETHYST_H1C=1
# H1d (2026-12-19): + amethyst-halt-rootskip.patch, buttons back on report 2 (amethyst-buttons=1). Stage h1d.
export AMETHYST_H1D=1
# G8c (2026-12-19, PLAN-gpu-G8.md §13.19, owner-approved): + the original vsync sender / setDisplayRefreshProperties bound (the display builder's
# proofs; -820 = no image), [g8v] judge, volume-up swipe window [g8s], refresh at 60 Hz, RTC under the SPMI lock. Stage g8c; boot 2 = --present mbox.
export AMETHYST_G8C=1
# G8c boot 2 (2026-12-19, PLAN-gpu-G8.md §13.24, owner-approved): + amethyst-ca-env.patch (amethyst-ca-env=1: backboardd gets
# CA_FORCE_TIMER=1 -> QuartzCore registers for the framebuffer vsync), [g8m] swipe-window tag, amethyst-rtc=1 folded into amethyst-rtc-offset
# (command line). fifo. Stage g8c2.
export AMETHYST_G8C2=1
# H1b (2026-12-19, PLAN-h1.md, owner-approved): H1 + the shutdown trail (amethyst-halt-trail.patch), the shared SPMI lock, error-tolerant
# button polling, BootLog flush cap 24 (AMETHYST_H1B=1). Stage h1b, screen H1B. Same boot args as H1 otherwise.
export AMETHYST_H1B=1
# H1 (2026-12-17, PLAN-h1.md, owner-approved): W5 boot 2's image + amethyst-halt-root.patch (power-off/restart reach PSCI) + the SPMI-polled
# power/volume buttons (AmethystButtons.cpp, amethyst-buttons=1, AMETHYST_H1=1). amethyst-touch-pos=2 dropped (123 -> G8d), webkit-lc kept for the
# owner's Safari Feature Flags test. Stage h1, screen H1.
export AMETHYST_H1=1
# W5 boot 2 (2026-12-17, PLAN-wifi.md 48, owner-approved W5b-1..4): W5 boot 1 + the WebKit launch-constraint pass (amethyst-webkit-lc=1,
# patches/xnu/amethyst-webkit-lc.patch: exactly WebContent/Networking/GPU at their system paths, Apple's binary from the static trust cache),
# the Wi-Fi module's join trace (NW_JOIN_TRACE via AMETHYST_W5B=1), the "w5 internet" line on QUIC too, and the "123" probe
# (amethyst-touch-pos=2: positions of the first 64 presses, phase rows, kb probe rows + brightness maps). To fit the 1000-byte command line:
# amethyst-color=1 (M0 probe, done) and amethyst-exc-log=15 (G7f-2k icon diagnostics) dropped. Stage w5b, screen W5B.
export AMETHYST_W5B=1
# W5 boot 1 (2026-12-17, PLAN-wifi.md 45-46, owner-approved): the G8b-5 image line unchanged (fifo, KB-1 fix, thread dump) + WifiNet
# layer log (vendor/asteroids-wifi amethyst-w5, NW_LAYER_LOG via AMETHYST_W5=1): DNS, TCP/QUIC, ICMP, fragments, ARP replies, request
# results, link events, scan times; "w5 internet" and "w5 joined 300 s" lines. Stage w5 (Wi-Fi scope), screen W5.
export AMETHYST_W5=1
cd ~/unixnu/UniXNU-amethyst
export UNIXNU_UNIQUE_CHIP_ID=$(tr -d ' \n' < ~/unixnu/unique-chip-id.txt)
D=$PWD
export EXTRA_OVERLAYS="$D/configs/bootlog.overlay $D/configs/union.overlay $D/configs/display.overlay $D/configs/touch.overlay $D/configs/w4.overlay"
export SHENG_AKS=1 DATA_RAMDISK=$HOME/unixnu/seed3/out2/seed-skipsetup.packed FD=$HOME/unixnu/backups/uefi-d0/SILICIUM_UEFI.d0.fd
# Icons (PROBLEMS-gpu.md icons plan, owner 2026-12-22): icn = A2 (7) + the [icn] rows (32) = 39 on the NEW seed seed-icons (iconservicesagent
# no longer disabled); icn-cc the same on seed-icons-cc (+ CommCenter). The CI run's decrypted folder is ICN_SEED_DIR (default
# ~/unixnu/seed4/out); its seed-public.json gives the APFS volume UUID (random per run), set here by a last overlay, never assumed.
if [ "$W5C_IMG" = icn ] || [ "$W5C_IMG" = icn-cc ] || [ "$W5C_IMG" = a4 ] || [ "$W5C_IMG" = a5 ] || [ "$W5C_IMG" = a6 ] || { [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; }; then
  ICN_SEED_DIR=${ICN_SEED_DIR:-$HOME/unixnu/seed4/out}
  ICN_SEED=$ICN_SEED_DIR/seed-${W5C_IMG/icn/icons}.packed
  { [ "$W5C_IMG" = a4 ] || [ "$W5C_IMG" = a5 ] || [ "$W5C_IMG" = a6 ] || { [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; }; } && ICN_SEED=$ICN_SEED_DIR/seed-icons.packed
  ( cd "$ICN_SEED_DIR" && sha256sum -c --quiet SHA256SUMS ) || { echo "w5c exit=1 ($ICN_SEED_DIR/SHA256SUMS does not verify)"; exit 1; }
  ICN_UUID=$(python3 -c "import json,re,sys; u=json.load(open(sys.argv[1]))['volume_uuid']; assert re.fullmatch(r'[0-9A-F]{8}(-[0-9A-F]{4}){3}-[0-9A-F]{12}',u); print(u)" "$ICN_SEED_DIR/seed-public.json") \
    || { echo "w5c exit=1 (no volume UUID in $ICN_SEED_DIR/seed-public.json)"; exit 1; }
  [ "$ICN_UUID" != F701E8CC-EEE0-4117-9715-0FB629AE7C92 ] || { echo "w5c exit=1 (seed-public.json has the OLD seed's UUID)"; exit 1; }
  [ -s "$ICN_SEED" ] || { echo "w5c exit=1 (no $ICN_SEED)"; exit 1; }
  LC_ALL=C grep -aqF "com.apple.iconservices.iconservicesagent" "$ICN_SEED" && { echo "w5c exit=1 ($ICN_SEED still names iconservicesagent: disabled)"; exit 1; }
  printf '# generated by build-w5c.sh %s: the new seed volume UUID\nCONFIG_XNU_OWNER_DATA_VOLUME_UUID="%s"\n' "$W5C_IMG" "$ICN_UUID" > ~/unixnu/verify-w5c/icn-uuid.overlay
  export EXTRA_OVERLAYS="$EXTRA_OVERLAYS $HOME/unixnu/verify-w5c/icn-uuid.overlay" DATA_RAMDISK=$ICN_SEED
  echo "icons: seed $ICN_SEED $(sha256sum < "$ICN_SEED" | cut -c1-16) volume $ICN_UUID"
fi
# G8b-5 (2026-12-17, PLAN-gpu-G8 §13.17, owner-approved, the LAST G8b boot; kernel only, same add-on): G8b-4 + NativeAdreno ba74198 (busy by
# method + the latest call's method; the snapshot's fence read waits out a held driver lock; AMETHYST_G8B5=1 picks gpu-g8b5-pin.txt) + XNU
# amethyst-thread-dump.patch (each thread's state, block hint, user pc/lr, 6 frames) at -816, at an overdue swap and when backboardd or
# SpringBoard goes 5 s silent while the screen is pressed (10 dumps per boot). Stage g8b5, fifo.
# G8b-4 (2026-12-16, PLAN-gpu-G8 §13.15, owner-approved; kernel only, same add-on): G8b-3b + NativeAdreno b386ddd (turns on the one table:
# 8 ms quantum, the display's switch first, 50 ms fair bound; switch cost per process; recent submits + turn snapshot; AMETHYST_G8B4=1 picks
# scripts/log/gpu-g8b4-pin.txt) + the overdue row's own budget with the turn snapshot (also at -816). Stage g8b4, fifo (default until G8c).
# G8b-3b (2026-12-16, PLAN-gpu-G8 §13.12): NativeAdreno cbebefd (backboardd's submits never yield) + the display's validated-table pruning,
# refusal rows [g8r] and render-server reset + the overdue busy row. Stage g8b3b, mailbox. G8b-3 boot 2 = -803 (swap 816), Display Zoom freeze.
# G8b-3 (2026-12-16, PLAN-gpu-G8 §13.11, owner-approved; kernel only, the G8b-2 add-on and supplicant unchanged): G8b-2 + NativeAdreno
# 1987fd4 (busy instead of a timeout for a table switch that cannot wait = the KB-1 root cause, bounded 2 s without GPU progress / 5 s
# for one switch, switch reservation, busy per connection; AMETHYST_G8B3=1 picks scripts/log/gpu-g8b3-pin.txt) + the display's present
# policy (skip instead of wait, amethyst-present=mailbox for that boot, 60 Hz pacing, the expiry drop, [g8p]) + -810 (a lost device) +
# the -812 smoothness line (logged, outside the pass) + "g8b far" only with an FSR fault bit. Stage g8b3. amethyst-touch-pos dropped
# (log only; the command line was 1010 > 1000 bytes with amethyst-present; G8b-2's bottom-row taps were all clean).
# G8b-2 (2026-12-13, PLAN-gpu-G8 §13.8-13.9, owner-approved): G8b-1 + the G8b-2 add-on (one CI run: the KB-1 fix = refusing encoders
# instead of nil, the freeze probe = the frontend's waiter registry + the render server's watchdog FZ/FW/FB rows, the scanout check after the
# completion on frame 1, the per-frame timing word, a stale completion that keeps serving; patches/plugin/g8b2-plugin.patch +
# package/AsteroidsMetalPlugin.mm) merged with the W4 supplicant (make-w4-addon.py, AMETHYST_ADDON_BASE), + NativeAdreno 25a3360 (status rows
# from the first call: last call time, timeout selector; FAR record FSR/FAR; AMETHYST_G8B2=1 picks scripts/log/gpu-g8b2-pin.txt) + the
# probe's plugin text lines, the -816 UI-frozen rule and verdict, the [g8t] timing row. Stage g8b2.
# G8b-1 probe boot (2026-12-13, PLAN-gpu-G8 §13.7, owner-approved): G8a boot 4 (milestone g8a-gpu-presenter) + NativeAdreno 60f96ee (KB-1
# per-connection status log, b0 FAR buffer lookup; AMETHYST_G8B1=1 picks scripts/log/gpu-g8b1-pin.txt) + the probe's b0 fault row
# (CBFRSYNRA), [g8q] queue shape on a refused retirement, phase rows with t=, [g8i] frame interval per 60 s, and sheng-vsync=60 (the existing
# work-loop tick, measured only). Kernel + NativeAdreno only; the W4 add-on unchanged (no CI). Stage g8b1 (own image, log and report).
# G8a boot 4 (2026-12-12, PLAN-gpu-G8 §13.6): boot 3 (-802: 3 post-warm-up expiries under the swipe, GPU queueing) + an expiry is not a
# failure (late= when it completes, overdue after 1000 ms = -803, -808 any failure at 600 s), [g8x] rows per expiry with the render backlog,
# amethyst-touch-pos=2 (=1 + bottom-row phase rows, log only). Kernel only, same add-on. Boot 3's script: build-g8a-boot3.sh.
# G8a boot 3 (2026-12-12): boot 2 + the -807 coverage judge (sample floor 300 offers, <= 2% CPU copies after the warm-up); args unchanged.
# Boot 2 = -807 from the old 1000-offer floor on an idle UI (PLAN-gpu-G8 §13.4). Boot 2's script: build-g8a-boot2.sh.
# G8a boot 2 (2026-12-11): boot 1 (-802: 3 of the first 4 swaps expired while the plugin read the scanout back) + warm-up swaps 1..4
# (NGS_WARMUP_SWAPS), [g8w] rows, amethyst-stage=g8a (G8A's own status on the screen), quiet G3c..G5f. Boot 1's script: build-g8a-boot1.sh.
# G8a boot 1 (2026-12-11, PLAN-gpu-G8 §13): W4b + the G8 display archive (XNU_G8_PRESENTER=1: the hand-off presenter + the G8a judge) and
# sheng-fb-gpu=1 (backboardd's plugin blits each frame into the scanout through the GPU; the CPU copy only as the fallback).
# W4b (2026-12-11): W4 + WifiNet takes the iPadOS 17 856-byte join (fork), the add-on count 8 for amethyst-wifi=7, and amethyst-touch-pos=1
# (the touch-position log, log only). Same add-on, owner bundle and supplicant CDHash as W4 (no new CI run).
# W4 (PLAN-wifi.md 40-42, owner decisions W4-1..6): W3 + amethyst-wifi=7 (touch-build-w4: W3's path to the self-test scan, then en0 = sheng's
# WifiNet with the device tree's derived address, the control socket org.unixnu.wifi.control, the launch service AppleBCMWLANCoreFirmwareLoader
# that makes launchd's com.apple.wifiFirmwareLoader job start /usr/libexec/wifiFirmwareLoader = the supplicant from the add-on's wifi-bin;
# pass = connected 300 s). The kernel carries amethyst-wifi-w4.patch: the launch-constraint pass only for the CDHash in amethyst-wifi-lc, and
# the wifi-bin overlay. UNIXNU_WLAN_NODE=1: the ADT's wlan node and the derived address (/chosen mac-address-wifi0, /arm-io/wlan
# local-mac-address). The add-on and owner bundle: M1 + the supplicant (scripts/log/make-w4-addon.py from the owner's CI run), checked here.
# Everything else as W3 (gpu-w3-build, the W3 command line).
export UNIXNU_WLAN_NODE=1 XNU_G8_PRESENTER=1
# G8b-2: the owner's gpu-addon CI run, decrypted and unpacked into ADDON_BASE; then
#   AMETHYST_G8D2=1 AMETHYST_CACHE_EXPORT=1 AMETHYST_TRUST_BASE=g8d2 AMETHYST_ADDON_BASE=$ADDON_BASE python3 scripts/log/make-w4-addon.py ~/unixnu/w4-supplicant $W4
ADDON_BASE=$HOME/unixnu/gpu-addon-g8d2
W4=$HOME/unixnu/gpu-addon-g8d2-w4
{ [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; } && W4=$HOME/unixnu/gpu-addon-g8d2-w7   # A7: the A7 supplicant (TKIP group); A2-A6 keep the W4 one
PATCH_SHA=$(sha256sum patches/plugin/g8b2-plugin.patch | cut -d' ' -f1)
G8D_SHA=$(sha256sum patches/plugin/g8d-plugin.patch | cut -d' ' -f1)
G8D2_SHA=$(sha256sum patches/plugin/g8d2-plugin.patch | cut -d' ' -f1)
grep -qx "plugin-patch $G8D2_SHA g8d2-plugin.patch" "$ADDON_BASE/inputs.txt" 2>/dev/null || { echo "w5c exit=1 ($ADDON_BASE/inputs.txt does not record this tree's g8d2-plugin.patch $G8D2_SHA: not the G8d boot 2 CI run)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
grep -qx "plugin-patch $G8D_SHA g8d-plugin.patch" "$ADDON_BASE/inputs.txt" 2>/dev/null || { echo "w5c exit=1 ($ADDON_BASE/inputs.txt does not record this tree's g8d-plugin.patch $G8D_SHA: not the G8d CI run)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
grep -qx "plugin-patch $PATCH_SHA g8b2-plugin.patch" "$ADDON_BASE/inputs.txt" 2>/dev/null || { echo "w5c exit=1 ($ADDON_BASE/inputs.txt does not record this tree's g8b2-plugin.patch $PATCH_SHA: not this CI run)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
grep -qx "unixnu bd4766ae2cc27035a4c0f96360a5dd74a2e5b858" "$ADDON_BASE/inputs.txt" || { echo "w5c exit=1 (the CI run did not use UniXNU bd4766ae)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
[ -s "$W4/supplicant.cdhash" ] || { echo "w5c exit=1 (no $W4/supplicant.cdhash: run AMETHYST_G8D2=1 AMETHYST_CACHE_EXPORT=1 AMETHYST_TRUST_BASE=g8d2 AMETHYST_ADDON_BASE=$ADDON_BASE scripts/log/make-w4-addon.py ~/unixnu/w4-supplicant $W4 first)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
WIFI_LC=$(tr -d ' \n' < "$W4/supplicant.cdhash")
[[ "$WIFI_LC" =~ ^[0-9a-f]{40}$ ]] || { echo "w5c exit=1 (supplicant.cdhash is not 40 hex digits)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
if { [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; }; then [ "$WIFI_LC" = 70cef011d852b25c3447e8ae1b3bd4072dbd2f3c ] || { echo "w5c exit=1 (A7 supplicant is not CI 51140110026's 70cef011)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
else [ "$WIFI_LC" = 0f75763ceb280c4b05e9403e4fbcbd85cd8fc05c ] || { echo "w5c exit=1 (A2-A6 supplicant is not the W4 one 0f75763c)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }; fi
export GPU_ADDON=$W4/asteroids-metal-w4.addon OWNER_TRUST=$W4/owner-trust-w4.bundle
BASE="amethyst-ca-env=1 sheng-crash-export=10 amethyst-exit-reason=1 amethyst-corpses=30 offline-mobile-graphics-load=1 offline-legacy=1 offline-legacy-register=1 sheng-gpu-power=22 sheng-aks-nopasscode=1 amethyst-home-once=5 sheng-smp=1 armcpu-spi-ipi=1 armcpu-self-ipi=1 sheng-fb-scan=0 sheng-fb-wc=1 amethyst-home-widget=3 amethyst-touch=1 sheng-touch-hid=1 amethyst-buttons=1 amethyst-stage=g8d2 amethyst-present=fifo amethyst-wifi=7 sheng-fb-gpu=1 sheng-vsync=60 amethyst-wifi-lc=$WIFI_LC amethyst-webkit-lc=$W5C_MODE amethyst-log-preflush=1 amethyst-rt-normal=1 amethyst-gpu-guards=0 sheng-gpu-addon=1 sheng-gpu-irq=0 amethyst-gpu-live=1 amethyst-gpu-level=6 amethyst-gpu-clients=8 amethyst-gpu-hold=300 vm_compressor=2 amethyst-rtc-offset=0000000000-0000000000 amethyst-epoch=0000000000"
G8D2_BASE=$(grep '^BASE="' ~/unixnu/verify-g8d2/build-g8d2.sh | sed 's/^BASE="//; s/"$//; s/amethyst-webkit-lc=1/amethyst-webkit-lc=$W5C_MODE/')
G8D2_BASE=${G8D2_BASE//'$WIFI_LC'/$WIFI_LC}; G8D2_BASE=${G8D2_BASE//'$W5C_MODE'/$W5C_MODE}
[ "$BASE" = "$G8D2_BASE" ] || { echo "w5c exit=1 (the arguments are not G8d boot 2's with amethyst-webkit-lc=$W5C_MODE)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
[ -f ~/unixnu/boot-m5-w5c-$W5C_IMG.img ] && { echo "w5c exit=1 (boot-m5-w5c-$W5C_IMG.img exists; never overwritten)"; exit 1; }
case " $BASE " in *" sheng-no-lc"*) echo "w5c exit=1 (sheng-no-lc must not be set: W4-2)"; exit 1;; esac
# G8b-2: the GPU archive linked must be the one built from NativeAdreno 25a3360 with the G8b-2 probe (status log, FAR record, printer, -816).
A=~/unixnu/UniXNU-amethyst/scripts/log/gpu-w3-build/libAmethystGpuW3.a
SYMS=$(llvm-nm -g --defined-only -j "$A") || { echo "w5c exit=1 (cannot read $A)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
for sym in _native_adreno_status_log _native_adreno_far_buffer _native_adreno_vm_owner _amethyst_g8b_status _amethyst_g8b_frozen _native_adreno_busy _amethyst_g8b_devlost _native_adreno_turn_snapshot _native_adreno_turn_costs; do
  grep -qx "$sym" <<< "$SYMS" || { echo "w5c exit=1 (GPU archive lacks $sym: build-gpu-g8c.py first)" | tee ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
done
{
AMETHYST_G8D2=1 AMETHYST_CACHE_EXPORT=1 AMETHYST_TRUST_BASE=g8d2 python3 -I scripts/log/check-owner-trust.py --w4 "$GPU_ADDON" "$OWNER_TRUST" ~/unixnu/UniXNU/build/original-static-system-trust/original-static-system.bundle \
    "$ADDON_BASE/asteroids-metal.addon" "$ADDON_BASE/owner-trust.bundle" "$WIFI_LC" || { echo "w5c exit=1 (trust check)"; exit 1; }
AMETHYST_TRUST_BASE=g8d2 python3 -I scripts/log/check-owner-trust.py "$ADDON_BASE/asteroids-metal.addon" "$ADDON_BASE/owner-trust.bundle" \
    ~/unixnu/UniXNU/build/original-static-system-trust/original-static-system.bundle || { echo "w5c exit=1 (base add-on / AG7H constants)"; exit 1; }
echo "PASS G8b-3 GPU archive: status log with busy, FAR record, busy counters, g8b printer, -816 and -810 seconds"
SHENG_LOG=1 EXTRA_KERNEL_ARGS="$BASE" OUT_IMG=$HOME/unixnu/boot-m5-w5c-$W5C_IMG.img scripts/build-routea.sh 2>&1
echo "w5c exit=$?"
} > ~/unixnu/log-m5-w5c-$W5C_IMG-build.log 2>&1
# G8a: the linked display archive must be the G8 one (presenter + judge), built in this run from this tree's sources.
python3 - >> ~/unixnu/log-m5-w5c-$W5C_IMG-build.log 2>&1 <<'PY' || { echo "w5c exit=1 (display archive is not the G8 one)" >> ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
import hashlib, json, pathlib, sys
t = pathlib.Path.home() / 'unixnu/UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree'
r = json.loads((t / 'build/native-legacy-display/build-report.json').read_text())
a = t / 'build/native-legacy-display/libNativeLegacyDisplay.late.a'
assert r.get('gop_presenter') is True, 'gop_presenter is not true'
assert r.get('g8d') is True, 'g8d is not true (AMETHYST_G8D=1 not seen by the display build)'
assert r.get('g8d2') is True, 'g8d2 is not true (AMETHYST_G8D2=1 not seen by the display build)'
assert 229 in r['owned_entries'], 'slot 229 not owned'
assert r['bindings'].get('_native_legacy_vsync_notify') == '0xfffffff005796720' and r['bindings'].get('_native_legacy_set_refresh_properties') == '0xfffffff00579ebb8', 'G8c bindings'
assert hashlib.sha256(a.read_bytes()).hexdigest() == r['archive_sha256'], 'archive hash'
dev = pathlib.Path.home() / 'unixnu/UniXNU-amethyst/drivers/NativeMobileDisplay'
for name in ('NativeGOPPresenter.cpp', 'NativeGOPRow.h', 'NativeGOPSwap.h', 'NativeGOPGate.h', 'NativeGOPWire.h', 'NativeGOPTiming.h', 'NativeGOPPresent.h', 'NativeGOPVsync.h', 'NativeGOPDamage.h', 'NativeLegacyDisplay.cpp', 'NativeLegacyRequest.h'):
    k = [k for k in r['source_sha256'] if k.endswith('/' + name) or k == name]
    assert len(k) == 1, f'{name} not in the archive sources'
    assert r['source_sha256'][k[0]] == hashlib.sha256((dev / name).read_bytes()).hexdigest(), f'{name} differs from the device tree'
print('PASS G8 display archive: gop_presenter true, g8d true, g8d2 true (slot 229), G8c bindings, archive', r['archive_sha256'][:16])
PY
# H1b: the shutdown trail must be in the linked kernel (an attribute once made the platform rows unreachable and dropped them).
K=$HOME/unixnu/UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/mach.development.bcm2837.unstripped
for s in '[g8l] display power request %llu (%u): original slot 229 %#x' '[g8l] off: 28 rc=%d, 10 rc=%d in %llu us%s' '[g8l] on: 11 rc=%d, 29 rc=%d in %llu us' '[g8l] dsi0 hw %08x ctrl %08x' '[g8l] panel service %s' '[g8n] lookup %s err %d %s+%llu ms since press: %s%s' '[g8n] keyboard lookup watch %s' '[g8y] climb t=%u s voted: 763000 -> 895000 kHz at bw 7' '[g8k] export refused %d' '[g8y] hint %u fb+2a0:' '[g8y] hint %u +%u:' '[g8y] t=%u s damage=%s frames full=%llu' '[g8y] bw t=%u s raised: bw 5 -> 7 at 763000 kHz' '[g8z] t=%u s cpu d%u enable %u' '[g8z] t=%u s dpu intf%u engine %x' '[g8y] hint %u +256:' '[g8v] t=%u s hz=%u client=%u' '[g8m] swipe window 60 s:' 'amethyst-ca-env: %s gets %s rc %d (env %d)' 'g8c verdict=%d at %u s' 'AmethystButtons: volume up = G8c swipe-window mark' '[g8v] refresh properties published at %u Hz: %s' 'amethyst-halt: final unmount of the root %s (%s) skipped: mnt_flag 0x%x rdonly %d' 'amethyst-halt: %s %s (%s) rootfs %d system %d' 'amethyst-halt: final pass busy (%d), one retry in 1 s' 'amethyst-home: buttons device init=%u' 'amethyst-hid: dispatched keyboard %u' 'amethyst-halt: step %s howto 0x%x' 'amethyst-halt: step %s type %u rc %d' 'amethyst-halt: psci version 0x%llx' 'amethyst-halt: slow %s' 'Halt/Restart Timed Out' 'AmethystButtons: polling stopped'; do
  LC_ALL=C grep -aqF "$s" "$K" || { echo "w5c exit=1 (kernel lacks \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
done
echo "PASS G8d2 kernel strings (33)"
# W5c proofs on the linked kernel: the [w5c] strings are in, G8d boot 3/4's display power, samples and bake are not.
for s in '[w5c] gpu grant %u: pid %d AGXAccelerator at %s' '[w5c] gpu grant REFUSED pid %d %s at %s: %s' '[w5c] open pid %d %s %s type %u: %s 0x%x' \
    '[w5c] exit pid %d %s (%s) after %lld ms' '[w5c] exception pid %d %s: exc %d' '[w5c] jit copy pid %d %s: entry' \
    '[w5c] prefs %s: was %s, wrote %s' '[w5c] prefs REFUSED' '[w5c] prefs read %u: pid %d %s opened .GlobalPreferences.plist' '[w5c] prefs watch on'; do
  LC_ALL=C grep -aqF "$s" "$K" || { echo "w5c exit=1 (kernel lacks \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
done
for s in 'display power control on: fb+140' 'through slot 354' '[g8s] scanout' 'AMETHYST BAKE' 'amethyst-panel-sleep' 'lock mode display-only'; do
  LC_ALL=C grep -aqF "$s" "$K" && { echo "w5c exit=1 (kernel has G8d boot 3/4 code: \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
done
L=$HOME/unixnu/UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree/build/native-legacy-display/libNativeLegacyDisplay.late.a
for s in 'fb+140' 'slot 354' '[g8s] scanout'; do
  LC_ALL=C grep -aqF "$s" "$L" && { echo "w5c exit=1 (display archive has G8d boot 3/4 code: \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
done
if [ "$W5C_IMG" = a2 ] || [ "$W5C_IMG" = b2 ] || [ "$W5C_IMG" = a3 ] || [ "$W5C_IMG" = a4 ] || [ "$W5C_IMG" = a5 ] || [ "$W5C_IMG" = a6 ] || { [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; } || [ "$W5C_IMG" = icn ] || [ "$W5C_IMG" = icn-cc ]; then
  for s in '[w5c] gpu pass REFUSED pid %d (%s): %s' '[w5c] sysctl pass %u: pid %d hw.pagesize read' '[w5c] %s pass %u: pid %d AGXDeviceUserClient' \
      '[w5c] gpu call FAILED pid %d %s (method %u, sel %u)' '[w5c] gpu call first ok: pid %d %s (sel %u)%s' '[w5c] gpu submit %u: pid %d fence %llu' \
      '[w5c] gpu job finished: pid %d fence %llu' '[w5c] surface %u: pid %d %s IOSurfaceRootUserClient' '; gpu calls %llu submits %u finished waits %llu' \
      'AGXDeviceUserClient' 'IOSurfaceRootUserClient' 'hw.pagesize'; do
    LC_ALL=C grep -aqF "$s" "$K" || { echo "w5c exit=1 (A2/B2 kernel lacks \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  done
  echo "PASS W5c A2/B2 kernel strings (12)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log
fi
if [ "$W5C_IMG" = a3 ] || [ "$W5C_IMG" = a4 ] || [ "$W5C_IMG" = a5 ] || [ "$W5C_IMG" = a6 ] || { [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; }; then
  for s in '[w5n] path %u: pid %d %s%s: %s result %s policy %u' '[w5n] connect%s %u: pid %d %s%s%d %s v%d port %u: error %d%s' \
      '[w5n] udp %u: pid %d %s sends to port %u (v%d)' '[w5n] drop %u: pid %d %s%s%d %s %s port %u: policy %u' \
      '[w5n] sysctl net.necp.%s written by pid %d %s' '[w5n] link %s #%u %s%u: display offers %llu' '[w5n] link %s #%u +%u s: display offers' \
      'no matching interface (result not updated)' '; unscoped default v4 NONE' '[g8s] %s region %llx size %llx prot %x file offset %llx'; do
    LC_ALL=C grep -aqF "$s" "$K" || { echo "w5c exit=1 (A3 kernel lacks \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  done
  echo "PASS W5c A3 kernel strings (10)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log
fi
if [ "$W5C_IMG" = icn ] || [ "$W5C_IMG" = icn-cc ] || [ "$W5C_IMG" = a4 ] || [ "$W5C_IMG" = a5 ] || [ "$W5C_IMG" = a6 ] || { [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; }; then
  for s in '[icn] agent start %u: pid %d (%s) uid %d, parent pid %d %s' '[icn] agent exit pid %d after %lld ms' \
      '[icn] ask %u: pid %d %s asked launchd for %s' '[icn] agent pid %d message %u from pid %d %s' '[icn] rows on: the receive hook is live' \
      'com.apple.iconservices' "$ICN_UUID"; do
    LC_ALL=C grep -aqF "$s" "$K" || { echo "w5c exit=1 (icon kernel lacks \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  done
  echo "PASS W5c icon kernel strings (7, volume $ICN_UUID)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log
fi
if [ "$W5C_IMG" = a4 ] || [ "$W5C_IMG" = a5 ] || [ "$W5C_IMG" = a6 ] || { [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; }; then
  for s in 'amethyst-hid: [w5t] tap %u: down at x %d y %d pt, edge %s, moved max %d pt (at lift dx %d dy %d), down->up %llu ms' \
      'amethyst-hid: [w5t] on: bottom edge band 16 px' 'amethyst-home: [w5h] touch stop armed at Home press 1 (%u contacts before it)' \
      'amethyst-home: [w5h] touched after Home press %u (%u contacts since press 1): presses %u..%u skipped'; do
    LC_ALL=C grep -aqF "$s" "$K" || { echo "w5c exit=1 (A4 kernel lacks \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  done
  python3 - "$W5C_IMG" >> ~/unixnu/log-m5-w5c-$W5C_IMG-build.log 2>&1 <<'PY' || { echo "w5c exit=1 (display archive is not the $W5C_IMG one: HID 0004/0005)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
import json, pathlib, sys
t = pathlib.Path.home() / 'unixnu/UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree/build/native-legacy-display'
import hashlib
h = hashlib.sha256((t / 'ShengHidInput-patched/NativeHidInput.cpp').read_bytes()).hexdigest()
if sys.argv[1] in ('a6', 'a7', 'a8', 'a9'):
    assert h == 'c45024649da596f1a6dcbb90267c0793fd1628265334f9dcdc64ac76cdf85f37', f'patched HID {h[:16]} is not 0001-0006'
    print('PASS A6 HID: ShengHidInput 0001-0006 (c4502464)')
elif sys.argv[1] == 'a5':
    assert h == '24b2d5dc7bb45555d1c1ca39690cb77e5e6423d80255c3d860892b1ac49f2e1e', f'patched HID {h[:16]} is not 0001-0005'
    print('PASS A5 HID: ShengHidInput 0001-0005 (24b2d5dc)')
else:
    assert h == '40cf307cc93e2f91a1e1e1a7e2336b6c9cb44ab4c7595451506e06e7e391656c', f'patched HID {h[:16]} is not 0001-0004'
    print('PASS A4 HID: ShengHidInput 0001-0004 (40cf307c)')
PY
  llvm-nm -u "$A" | grep -x '_native_panel_stats' >/dev/null || { echo "w5c exit=1 (GPU archive lacks the lock-fade rest: no native_panel_stats import)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  echo "PASS W5c A4 strings (4: [w5t] tap/on, [w5h] armed/touched), HID 0001-0004, GPU -816 lock-fade rest" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log
fi
if [ "$W5C_IMG" = a5 ] || [ "$W5C_IMG" = a6 ] || { [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; }; then
  for s in 'amethyst-hid: [w5t] on: edge bands 48 px, a row per tap that starts in the bottom 120 pt' \
      'amethyst-hid: [w5d] on: hold volume up and tap for a digit (10 columns, 1 to 0 left to right), never logged' \
      'amethyst-hid: [w5v] on: hold volume down 0.6 s and let go = Home (not with power or volume up)' \
      'amethyst-hid: [w5v] volume down held %llu ms: Home press'; do
    LC_ALL=C grep -aqF "$s" "$K" || { echo "w5c exit=1 (A5 kernel lacks \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  done
  python3 -I ~/unixnu/UniXNU-amethyst/scripts/log/check-hid-digits.py ~/unixnu/UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree/build/native-legacy-display/ShengHidInput-patched/NativeHidInput.cpp \
    >> ~/unixnu/log-m5-w5c-$W5C_IMG-build.log 2>&1 || { echo "w5c exit=1 (check-hid-digits failed on the built HID source)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  echo "PASS W5c A5 strings (4: [w5t] 48 px, [w5d] on, [w5v] on/press), HID 0001-0005, check-hid-digits on the built source" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log
fi
if [ "$W5C_IMG" = a6 ] || { [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; }; then
  for s in 'AMETHYST GPU-CX: [w5g] on: digit guide 1-0 over 10 columns while volume up is held (panel rows %u-%u), never the digit tapped' \
      'wifi-net: [w5s] on: one security row per access point (first 16), numbers and hashes only' \
      'wifi-net: [w5s] ap %u security: rsn %s; wpa1 %s; wps %u rsnxe %u' \
      'amethyst-hid: [w5t] rows only for the 123 row outside the space bar (y >= 982 pt, x < 460 or > 1000 pt)'; do
    LC_ALL=C grep -aqF "$s" "$K" || { echo "w5c exit=1 (A6 kernel lacks \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  done
  llvm-nm -u "$A" | grep -x '_native_hid_digit_guide' >/dev/null || { echo "w5c exit=1 (GPU archive does not import native_hid_digit_guide)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  G6=$(mktemp -d) && cc -Wall -Wextra -Werror -I ~/unixnu/UniXNU-amethyst/scripts/log ~/unixnu/UniXNU-amethyst/scripts/log/check-digit-guide.c -o "$G6/g" && "$G6/g" >> ~/unixnu/log-m5-w5c-$W5C_IMG-build.log 2>&1 \
    || { echo "w5c exit=1 (check-digit-guide failed)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  python3 -I ~/unixnu/UniXNU-amethyst/scripts/log/check-wifi-security-rows.py ~/unixnu/UniXNU-amethyst/vendor/asteroids-wifi/package/WifiNet.cpp >> ~/unixnu/log-m5-w5c-$W5C_IMG-build.log 2>&1 \
    || { echo "w5c exit=1 (check-wifi-security-rows failed)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  echo "PASS W5c A6 strings (4: [w5g] on, [w5s] on/security, [w5t] 123 row), HID 0001-0006, guide flag import, check-digit-guide, check-wifi-security-rows" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log
fi
if { [ "$W5C_IMG" = a7 ] || [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; }; then
  for s in 'wifi-net: [w7] scan records: up to 1024 element bytes' \
      'wifi-net: [w7] mixed WPA/WPA2: TKIP allowed as the group cipher only (pairwise CCMP, RSN only)' \
      'wifi-net: [w7j] join %u: iOS request: %s, %s' 'wifi-net: [w7j] join %u: association at +%u ms: status %u (%s)' \
      'wifi-net: [w7j] join %u: association: no answer' 'wifi-net: [w7j] join %u: handshake at +%u ms: %s (module result %d)' \
      'wifi-net: [w7j] join %u: dhcp first request at +%u ms (type %u)' 'wifi-net: [w7j] join %u: dhcp lease at +%u ms'; do
    LC_ALL=C grep -aqF "$s" "$K" || { echo "w5c exit=1 (A7 kernel lacks \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  done
  echo "PASS W5c A7 strings (8: [w7] scan/TKIP group, [w7j] request/association/no answer/handshake/dhcp request/lease), supplicant 70cef011" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log
fi
if [ "$W5C_IMG" = a8 ] || [ "$W5C_IMG" = a9 ]; then
  for s in 'AMETHYST WIFI: [w5r] route %u: pid %d %s: %s default v%d, %s, gateway %s, error %d' \
      'AMETHYST WIFI: [w5r] check 20 s after the lease: no general default v4; WE added one via %s to the lease router (error 0)' \
      'AMETHYST WIFI: [w5r] check 20 s after the lease: iOS made a general default v4 (if %u %s), nothing added' \
      'AMETHYST WIFI: [w5r] ready on en%u: rows %s, fallback %s, WifiNet lease hook %s' \
      'AMETHYST WIFI: [w5r] ours removed (%s): delete error %d' 'AMETHYST WIFI: [w5r] ours %s by pid %d %s: no longer ours'; do
    LC_ALL=C grep -aqF "$s" "$K" || { echo "w5c exit=1 (A8 kernel lacks \"$s\")" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  done
  # the hook must be WifiNet's own definition in the linked kernel (the kernel's reference is weak: absent = no fallback)
  llvm-nm --defined-only "$K" | grep -E ' [DdSsBb] _sheng_wifi_dhcp_hook$' > /dev/null \
    || { echo "w5c exit=1 (A8 kernel does not define _sheng_wifi_dhcp_hook: WifiNet's hand-over is missing)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  echo "PASS W5c A8 strings (6: [w5r] route row, check added/iOS made, ready, ours removed/taken), WifiNet lease hook defined" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log
fi
if [ "$W5C_IMG" = a9 ]; then
  LC_ALL=C grep -aqF "wifi-net: [w9b] bpf taps on: every received and sent en0 frame goes to BPF readers (IPConfiguration's ARP)" "$K" \
    || { echo "w5c exit=1 (A9 kernel lacks the [w9b] row)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
  python3 -I - ~/unixnu/UniXNU-amethyst/vendor/asteroids-wifi/package/WifiNet.cpp <<'PY' >> ~/unixnu/log-m5-w5c-$W5C_IMG-build.log 2>&1 \
    || { echo "w5c exit=1 (A9 tap placement proof failed)" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log; exit 1; }
import sys
s = open(sys.argv[1]).read()
tin = s.index('if (gBpfTaps) bpf_tap_in(gIf, DLT_EN10MB, m, nullptr, 0);')
adj = s.index('mbuf_pkthdr_setheader(m, mbuf_data(m)); mbuf_adj(m, 14);')
assert s.index('mbuf_pkthdr_setlen(m, length);') < tin < adj, 'bpf_tap_in must see the whole frame (after the length, before the header split)'
tout = s.index('if (gBpfTaps) bpf_tap_out(gIf, DLT_EN10MB, m, nullptr, 0);')
assert tout < s.index('if (nw_wifi_tx_packet(m, length, mbuf_read, mbuf_release))', tout), 'bpf_tap_out must run before the module takes the frame'
assert s.count('bpf_tap_in(') == 1 and s.count('bpf_tap_out(') == 1, 'one tap each'
assert 'gBpfTaps = (lc & 524288) != 0;' in s, 'the taps follow bit 524288 only'
print('PASS A9 tap placement: in = whole frame before the header split, out = before the module, bit 524288 only')
PY
  echo "PASS W5c A9: [w9b] row in the kernel, tap placement proof" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log
fi
echo "PASS W5c kernel strings (10), no G8d boot 3/4 display code, arguments = G8d boot 2's with amethyst-webkit-lc=$W5C_MODE" | tee -a ~/unixnu/log-m5-w5c-$W5C_IMG-build.log
[ "$W5C_IMG" = a ] && exec env W5C_IMG=b bash ~/unixnu/verify-w5c/build-w5c.sh
[ "$W5C_IMG" = a2 ] && exec env W5C_IMG=b2 bash ~/unixnu/verify-w5c/build-w5c.sh
exit 0
