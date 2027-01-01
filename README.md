# UniXNU for Redmi Note 14 Pro+ 5G (amethyst) — iPadOS 17 branch

> **📌 The current code is in the branch [`gpu-recovery-hang`](https://github.com/TheTechGuy69/UniXNU-amethyst/tree/gpu-recovery-hang).** The branch `main` has only the README up to date.

> ## ⚠️ Warning
> - **Experimental, and only for this phone** (`amethyst`). Do not try this on any other device. Use it at your own risk.
> - **It needs its own partition on the internal storage.** Only the boot image runs from RAM: iPadOS reads its system from that partition and writes a log to the end of it. Creating or changing partitions can delete everything on the phone or brick it. **Make a full backup first.**
> - **The phone gets warm.** Do not leave it running or charging unattended under iPadOS.
> - Do not sign in with accounts that matter to you. Everything you do in iPadOS is gone after a restart.
> - This repository contains **no Apple files, no firmware and no images**. You need your own legally obtained iPadOS image.

iPadOS 17.7.11 running on the Xiaomi Redmi Note 14 Pro+ 5G (`amethyst`, SM7635), started with `fastboot boot` (nothing is flashed for a start), with its system on its own `unixnu` partition. Android stays installed.

> **Note:** upstream ([IOS4Amethyst/UniXNU-amethyst](https://github.com/IOS4Amethyst/UniXNU-amethyst)) has moved its mainline to **iOS 27**. This fork stays on **iPadOS 17**. An iOS 27 track may follow later.

| | |
|---|---|
| Device | Redmi Note 14 Pro+ 5G (`amethyst`) |
| SoC / GPU | SM7635 / Adreno 810 |
| OS | iPadOS 17.7.11 (21H461) |
| Boot | Mu-Silicium UEFI → DarwinBoot → XNU, RAM-only `fastboot boot` |
| Root | owner-verified APFS root on a dedicated `unixnu` partition |
| Data | RAM Data volume (no persistence yet) |
| Branch | `gpu-recovery-hang` (current state) |
| Maintainer | [TheTechGuy69](https://github.com/TheTechGuy69) |

## Status (2027-01-01)

✅ works · ⚠️ experimental · ⌛ planned · 🔴 not planned

| Area | Status | Notes |
|---|---|---|
| Boot (`fastboot boot`) | ✅ | the image runs from RAM, nothing is flashed for a start; home screen about 90 s after the first kernel line |
| CPU | ✅ | 8/8 cores, frequency scaling |
| Memory | ✅ | 8 GiB usable, in-memory compressor on |
| Home screen, lock screen, icons | ✅ | |
| Display | ✅ | the GPU copies every frame to the panel, 60 Hz vsync; the CPU copy is only the fallback |
| Brightness | ✅ | slider in Control Center |
| GPU: Turnip | ✅ | Adreno 810 at 763 MHz with a thermal guard; system UI, Settings and WebKit |
| GPU: NativeMetal | ⚠️ | draws the whole system UI without Turnip: 38 to 41 fps, one clean boot of 5 minutes, no error. Wallpaper colours are still wrong. In test images, not in this branch yet |
| Safari, WebGL | ✅ | on Turnip; WebGL aquarium: 25 fps with 1 fish, 10 fps with 5000. On NativeMetal: ⌛ next stage (g9b) |
| Touch | ✅ | one finger; multi-touch ⌛ |
| Buttons | ✅ | **hold Volume Down for about 0.6 s = Home**, **hold Volume Up + tap the screen = digits**, Power locks iOS |
| Keyboard | ⚠️ | typing works, the 123 key does not switch and the right edge is cut off; cause found, fix ⌛ |
| Wi-Fi | ✅ | WPA2 and mixed WPA/WPA2, joins in 0.44 s, internet works for apps; 35 Mbps in one speed test |
| Date and time | ✅ | from the phone's own clock; the time zone defaults to US/Pacific |
| Restart, Shut Down | ✅ | unmount cleanly; Shut Down ends in Android |
| Direct scanout, no tearing | ⌛ | the display reads the finished picture itself, no copy |
| Widgets, icon cache | ⌛ | with g9b |
| 120 Hz | ⌛ | |
| Battery level and charging | ⌛ | |
| Speaker, microphone, haptics | ⌛ | |
| Bluetooth | ⌛ | |
| Motion sensors, rotation | ⌛ | |
| Saved data | ⌛ | Data lives in RAM: everything is gone after a restart |
| LTE data | ⌛ | far away, research only |
| Cameras | 🔴 | |
| Calls, SMS, 5G | 🔴 | iPadOS runs here as a Wi-Fi iPad (iPad7,1) |
| Fingerprint, Apple Pencil | 🔴 | |
| Apple ID, App Store, iCloud | 🔴 | |

⌛ means "on the list", not a date.

## Bugs

🔴 breaks the session · 🟠 gets in the way · 🟡 minor

| | Bug | Details | Workaround / state |
|---|---|---|---|
| 🔴 | Rare UI freeze (`-816`) | the GPU is idle and healthy, but backboardd stops asking for new frames; cause unknown. Some reports are false alarms (display locked) | sometimes recovers by itself, otherwise reboot. **Not seen lately, not proven fixed** |
| 🟠 | Safari can hang the GPU | rare: 2 hangs in 6,816 Safari GPU jobs in the last long boot; cause not found | the GPU recovers in about 0.2 s and the home screen stays; only that page may need a reload |
| 🟠 | Wrong wallpaper colours (NativeMetal only) | red looks blue, orange looks pink: the picture's YCbCr values are shown as RGB | cause being traced |
| 🟠 | 123 key does not switch | iPadOS lays the keyboard out like on a 12.9-inch iPad when the screen is taller than 1210 points; this one has 1356. That also explains the cut-off right edge. Found in the code, the fix is not tested yet | hold Volume Up and tap the screen, split into 10 columns for 1-9 and 0, with an on-screen guide |
| 🟠 | Skipped frames | fewer than 60 fps while something moves | usable; direct scanout and NativeMetal are the plan |
| 🟠 | Tearing | there is one screen buffer, and the GPU copies into it while the panel reads it | planned: direct scanout |
| 🟠 | Memory use of the UI | backboardd can grow to several GiB, then iOS closes Safari's GPU process | reopen the page |
| 🟠 | Slow page loading | web pages load slowly although a speed test shows about 60 Mbit/s; cause unknown | none |
| 🟠 | Copy/paste and key flicks | did not work in manual tests | none |
| 🟠 | Single touch only | no multi-touch gestures | Volume Down hold for Home |
| 🟠 | Panel stays on when locked | it only dims. Real panel off/on works in test images, but colours were seen to break after a wake | parked |
| 🟡 | No Wi-Fi icon in the status bar | the connection itself works | none |
| 🟡 | Shut Down reboots to Android | the PMIC is left set to reset | none |
| 🟡 | Wrong time zone | defaults to US/Pacific | change it in Settings, lasts until the restart |
| 🟡 | Photos: Hidden / Recently Deleted | ask for a passcode that can't be set or turned off (software keybag) | none |

<details>
<summary>Fixed</summary>

- Home screen restarts from the keyboard or App Library (KB-1, `g8b-kb1-fixed`)
- A heavy web page restarts the home screen: the GPU now recovers from a hang (`gr1b`, `gr2b`)
- Garbled live text and shifted icon artwork: the 8-channel memory layout (`gr2b`)
- Frames more than 1 s late after Safari was closed for memory: freeing GPU memory no longer stops the driver (`gr2f`), 0 in the last long boot, 3 before
- "Press Home" on the lock screen: it now says "swipe up to unlock" (`swipe-home`)
- Wi-Fi join: 0.44 s instead of 20.5 s (`wifi-under-5s`)

</details>



## GPU bring-up

| Stage | Result |
|---|---|
| G1–G2 | clock reads, CX power domain ✅ |
| G3 | GMU memory pool, GMU SMMU context ✅ |
| G4 | GPU clocks, **GMU firmware boot**, HFI messages, **GX power on** ✅ |
| G5 | power-down, GPU SMMU, SQE microcode, hardware setup, **command processor runs**, **zap via TrustZone** ✅ |
| G6 | render buffer, 2D fill, **first GPU-drawn frame on screen** (white panel with red, green and blue squares), clean pixel read-back ✅ |
| G7a | log levels, **offset clock** (time without a PC stamp) ✅ |
| G7b–G7c | GPU clock **264 → 510 → 763 MHz** (draw wait 16 → 7 → 5 polls) ✅ |
| G7d-1 | GPU stays on at 264 MHz for 10 min, GPU temperature read (tsens), 70 °C safety stop ✅ |
| G7d-2 | in-kernel test client: **first GPU jobs from NativeAdreno** (rounds 4/4, burst 32/32) ✅ |
| G7d-3 | NativeAdreno **published** as an IOKit service, same jobs through the service ✅ |
| G7e | driver revision matched to the Metal add-on; **IOGPUFamily accelerator registered**, iOS apps discover the GPU ✅ |
| G7f-0 | **Metal add-on installed**, its trust hashes accepted ✅ |
| G7f-1 | **backboardd's first GPU jobs** (page-table switching on, firmware ignores unsafe table changes); one stuck job, backboardd falls back after a respawn 🟡 partial |
| G7f-1b | stall diagnostics: caught the stuck job (-230 as designed) ✅ |
| G7f-1c | backboardd regains the GPU after respawns (BB 27), first visible GPU compositing (with glitches) 🟡 |
| G7f-1d–1g | write-pointer re-kick, dead-client cleanup, memory accounting, map-wait fixes: resprings 9 → 1–3 ✅ |
| G7f-1h | present waits for the GPU fence: **flicker fixed, blur visible** ✅ |
| G7f-1i | display queue fix: touch and redraw keep working on the GPU ✅ (milestone) |
| D0–D1a | memory survey, then **8 GiB** (early page-table pool raised) ✅ (milestone) |
| M0 | colour probe: brown blur is the material collapsing to the wallpaper's average colour ✅ |
| G7f-2a | map wait no longer holds the driver's global lock ✅ |
| G7f-2 | buffering, 510 → 763 MHz, SpringBoard and system clients on the GPU, resumable teardown, touch preset ✅ (milestones) |
| G8a | **GPU presenter drives the panel**: backboardd's plugin GPU-copies every frame into the scanout; 10 min, 0 failures, 0.6% CPU copies ✅ (milestone) |
| G8b | **KB-1 fixed**: probe (G8b-1), Metal bridge never hands out a nil encoder (G8b-2), "busy" instead of timeout on address-space switches (G8b-3), batching with display-first priority (G8b-4), freeze probes (G8b-5); 0 resprings, no DeviceLost ✅ (milestone) |
| G8c | **60 Hz vsync from the original sender**: QuartzCore registers for the framebuffer vsync (125 registrations, 60–61 sends/s), 0 resprings; RTC read fix ✅ (milestone) |
| G8d-2 | bandwidth vote, 895 MHz step, brightness, idle-only shader primer: worst frame 96 ms, peak 62.7 °C ✅ (current daily image) |
| G8d-3/4 | panel off/on with the power button works (every step rc 0), but colours were seen to break after a wake (GPU or panel, not known yet) and start-up is slow; a baked shader cache (G8d-3 only) did not speed it up 🅿️ parked |
| W5c | **WebKit GPU process on the GPU**: narrow sandbox pass (exact path + Apple binary in the static trust cache) for opening the GPU and mapping its memory ✅ (milestone `w5c-webkit-gpu`) |
| GR-1b | **GPU hang recovery**: a hang made on purpose is recovered ✅ (milestone `gr1b-hang-recovery`) |
| gr2 | 2 of 2 real hangs recovered; the capture could not read the stuck commands yet 🟡 |
| gr2b | **8 memory channels**: icons, text and logos right; 3 of 3 real hangs recovered, with the stuck commands captured ✅ (milestone `gr2b-hang-commands`); cause still open |
| gr2c | **GPU context reset before every job**: 0 hangs in 10,177 Safari GPU jobs (before: 5 hangs in 13,053), no visible cost in speed ✅ (milestone `gr2c-reset-every-job`). A strong sign, not proof: one clean boot so far |
| gr2f | **freeing GPU memory no longer stops the driver**: 2.5 GB freed in 5 s with the UI running on, no frame over 1 s late, 2 of 2 real hangs recovered ✅ |
| g9a | [NativeMetal](https://github.com/IOS4Amethyst/NativeMetal) ported to iPadOS 17 with 7 patches, signed in CI. First picture on 2026-12-31, for 3 seconds ⚠️ |
| g9a-nm-fix-1 | waits as long as the caller asked for instead of 50 ms, and the newest picture is held when the presenter stops. 2027-01-01: NativeMetal drew from 67 s to the end at 320 s, no error code, no hang, no respring, 38 to 41 fps ⚠️ |
| g9b, g9c | Safari, widgets and apps on NativeMetal, then tiled drawing ⌛ |
| f2 | direct scanout without a copy, then 120 Hz ⌛ |

Every hardware stage runs behind its own boot argument, a store guard, bounded waits and a host-side chain test (fault runs + mutants) before it ever touches the phone. Each passing stage is kept as a `milestone/*` tag.

## Wi-Fi

| Stage | Result |
|---|---|
| Chip | WCN6750 (`icnss2 17110040.qcom,wcn6750`), firmware on the WPSS DSP (`qca6750/wpss.mdt`) |
| W0 | read-only survey: SMEM, cmd-db rails, AOSS mailbox, SMMU, TLMM, PMIC pins ✅ |
| W0b | PMIC pins by the SPMI ownership table; firmware partition read-only: **68/68 firmware files match their SHA-256 pins** ✅ |
| N3b | **first SPMI writes**: WCN sleep clock (PMK8550 GPIO5) set, read back after each write, held 10 s, reverted exactly ✅ (milestone) |
| W1 / W1b | **WPSS started** through TrustZone (PAS 6): firmware pinned + hashed before the call, ready in 30 ms, GLINK/QRTR up, **WLAN firmware service (WLFW 69) announced**, 60 s quiet; no shutdown path in the image ✅ (milestone) |
| W2 / W2c | **WCN supplies + WLFW handshake**: rails 968/1856/1256 mV acked, S1J set, board data `bdwlan.elf` downloaded, **firmware ready (FW_INIT_DONE)** ✅ (milestone) |
| W3 | **ath11k scan**: the Linux ath11k driver (asteroids' module, 102 objects) runs the firmware session itself on its own kernel thread; DMA window + SMMU route; self-test scan found **2 networks, 2.4 + 5 GHz** (names logged only as length + hash); 300 s soak with no firmware fault ✅ (milestone) |
| W4 / W4b | **WPA2 connected from Settings**: `en0` for iOS, wifid → the control socket → wpa_supplicant 2.12 (built in CI, pinned by CDHash); iPadOS 17's 856-byte join request; connected in 20 s, **held 300 s, 0 drops** (names, addresses and keys never logged) ✅ (milestone) |
| W5 / W5b | **internet**: DHCP lease in ~1 s, DNS answered, QUIC/TCP 443 connections established, held 300 s, 0 drops; WebKit launch constraints passed for its 3 system processes (Apple binaries from the built-in trust cache only) ✅ (milestone) |
| W5c | **Safari on the internet**: TKIP group key for mixed WPA/WPA2 routers (our own traffic stays AES); frames now reach BPF, so iOS can verify the router and sets the default route by itself (1.6 s instead of a 60 s timeout) ✅ (milestone `w5-safari`) |
| w6-fast | **join in 0.44 s instead of 20.5 s**: no more waiting for a scan before the join ✅ (milestone `wifi-under-5s`) |

Reference path: [filipnavara/UniXNU-asteroids](https://github.com/filipnavara/UniXNU-asteroids) (Nothing Phone 3a, SM7635), whose Qualcomm SMEM/SMP2P/QMP/GLINK/QRTR/MDT libraries W1 uses unchanged. Plan: `PLAN-wifi.md`.

## Roadmap

Next, in order: wallpaper colours and a 20-minute boot on NativeMetal → 123 key → **g9b** (Safari, widgets, apps) → **g9c** (tiled drawing) → **f2** (direct scanout, then 120 Hz). After that: sound, saved data, Bluetooth, sensors, LTE.

| Stage | What | Difficulty |
|---|---|---|
| g9a | NativeMetal for the system UI, right colours | medium |
| — | 123 key and keyboard width | easy |
| g9b | Safari, widgets and apps on NativeMetal | medium-hard |
| g9c | tiled drawing, newer NativeMetal | medium |
| f2 | direct scanout against tearing, then 120 Hz | hard |
| — | GPU interrupt instead of polling | medium-hard |
| — | status-bar Wi-Fi icon, time zone | easy |
| — | battery level, haptics | medium |
| — | speaker, microphone | medium-hard |
| — | Bluetooth, sensors | medium-hard |
| — | saved data, only after a full backup | hard |
| — | LTE data ([UniXNU/QcomBaseband](https://github.com/UniXNU/QcomBaseband) as a reference) | very hard |

## Tools

- [UniXNU File Explorer](https://github.com/TheTechGuy69/UniXNU-File-Explorer): read-only APFS browser for the `unixnu` partition, and the log puller used for these boots.

## Safety

- Nothing is flashed for a start: `fastboot boot` loads the image into RAM, and a reboot returns to Android. The iPadOS system itself is on the internal storage, on its own partition.
- The only storage writes are to a bounded log window at the end of the `unixnu` partition.
- The RAM Data seed is built in CI and encrypted with a CI secret.
- No Apple system images, trust caches or firmware are distributed here. The repository has patches for XNU (open source) and checksums of original files.

## Credits

Developed by [TheTechGuy69](https://github.com/TheTechGuy69) with Claude (Anthropic) via Claude Code.

Built on the work of others:

- [UniXNU](https://github.com/UniXNU/UniXNU) and its contributors, and rootstockos/UniXNU
- [andr0d1v/UniXNU-amethyst](https://github.com/andr0d1v/UniXNU-amethyst) and [IOS4Amethyst](https://github.com/IOS4Amethyst) (NativeAdreno, NativeUfs, AdrenoMetal, NativeMetal)
- bluekyeet: the UFS boot log and the capture of kernel crashes in this repository, and a lot of help with NativeMetal, direct scanout and the memory layout
- [rui12366B/UniXNU-gts7xlwifi](https://github.com/rui12366B/UniXNU-gts7xlwifi) and [FooFishes/T870-iPadOS](https://github.com/FooFishes/T870-iPadOS), two iPadOS 17 tablet ports: hints for the keyboard, display and Wi-Fi bugs
- [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng), the Xiaomi Pad 6S Pro port
- [filipnavara/UniXNU-asteroids](https://github.com/filipnavara/UniXNU-asteroids), the Nothing Phone (3a) port: Wi-Fi driver port and Qualcomm libraries
- [Mesa](https://gitlab.freedesktop.org/mesa/mesa) and its Turnip driver
- Linux: ath11k (Wi-Fi driver) and drm/msm (GPU reference)
- Project Silicium (Mu-Silicium UEFI)

Research references: [HakiOS](https://github.com/oosexgang/hakios-xnu-kernel), [UniXNU/QcomBaseband](https://github.com/UniXNU/QcomBaseband). Thanks to everyone who made this possible.

## License

This repository: BSD-2-Clause-Patent, see [LICENSE](LICENSE). The submodules have their own LICENSE files (NativeAdreno: MIT, NativeUfs: BSD 2-Clause). Turnip's own files are MIT. Files from Linux keep the license named in their header.

## Disclaimer

Not affiliated with Apple, Xiaomi or Qualcomm. For research and education. You need your own legally obtained iPadOS image. Use at your own risk.
