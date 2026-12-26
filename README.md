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

## Status (2026-12-26)

| Area | Status | Notes |
|---|---|---|
| Boot to SpringBoard | ✅ | home screen about 90 s after the first kernel line |
| Display | ✅ | backboardd composites on the GPU and the **GPU copies every frame to the panel** (G8a); the CPU copy is only the fallback. 60 Hz vsync (G8c), brightness slider works (G8d) |
| Touch | ✅ | Goodix; keyboard, Control Center, Spotlight work; one-argument **touch preset** (G7f-2t) ✅ |
| KB-1 (keyboard / App Library respring) | ✅ fixed | G8b: GPU address-space switches answer "busy" instead of timing out, so Turnip no longer reports DeviceLost; 0 resprings, retested since (milestone `g8b-kb1-fixed`) |
| SMP | ✅ | 8/8 cores |
| Memory | ✅ | 8 GiB usable (was 4.75 GiB), in-memory compressor on |
| GPU (Adreno 810) | 🟡 in progress | backboardd (which composites every app), SpringBoard, Settings and **WebKit's GPU process** use the GPU directly; 763 MHz in the current images, thermal guard (70 °C → 510 MHz, back below 65 °C); GPU presenter drives the panel (G8a) |
| Date/time | ✅ | set at boot from the PMIC RTC counter + a saved offset (or a PC stamp); refused safely if the counter resets |
| Blur | ✅ off by default | not a renderer bug: the "brown blur" is Reduce Transparency, on in the seed since the CPU-only days; turning it off in Settings renders real blur. It stays on for performance |
| Icons | ✅ | home screen and Settings icons are back: the Data seed had `iconservicesagent` disabled since the days without a GPU. Since `gr2b` icons, text and logos are drawn correctly: the GPU driver is told the real 8-channel memory layout |
| Shut down / reboot | ✅ | H1: Restart and Shut Down unmount cleanly and reach the firmware (PSCI 1.1) (milestone `h1-power-buttons`) |
| Persistence | ❌ | Data lives in RAM: nothing is kept after a restart |
| Wi-Fi | ✅ | WCN6750 with the ath11k driver: joins WPA2 and mixed WPA/WPA2 networks (home router and phone hotspot) from Settings; DHCP, DNS and a default route, **internet works for apps**. **The join takes 0.44 s instead of 20.5 s**, the address is there after about 3.7 s (milestone `wifi-under-5s`). 35 Mbps in one speed test |
| Safari | ✅ | **loads web pages from the internet over home Wi-Fi**, drawn by WebKit on the GPU (milestone `w5-safari`). Pictures and WebGL work (WebGL aquarium: 25 fps with 1 fish, 10 fps with 5000) |
| Audio | ❌ | no sound yet; same-SoC reference (asteroids speakers) |
| Buttons | 🟡 | volume reaches iOS (no audio route, so the level does not matter yet); Restart and Shut Down work; **holding Volume Down for about 0.6 s = Home**, **holding Volume Up + tapping the screen = digits**. Power locks iOS |
| Battery | 🔜 planned | references found (HakiOS) |
| BT / cellular / camera | ❌ | research only, see roadmap |

## Bugs

🔴 breaks the session · 🟠 gets in the way · 🟡 minor

| | Bug | Details | Workaround / state |
|---|---|---|---|
| 🔴 | A heavy web page can restart the home screen | a stuck WebKit GPU job takes the whole UI down, and the display stays on the slow CPU path until reboot | reboot. GPU hang recovery is in progress: a full GPU power-off and restart in the middle of a boot worked in a test image (215 ms), but no frame drawn after it has been confirmed yet. **✅ Fixed since `gr1b`/`gr2b`:** the GPU recovers in about 0.22 s, 5 of 5 real hangs (2 in gr2, 3 in gr2b), and the home screen does not restart. The hang itself is still there, see the next line |
| 🔴 | Safari can hang the GPU | seen on Google while typing a search; the cause is not found yet. No hang in the `gr2c` boot, which resets the GPU context before every job; a second clean boot is needed before this counts as fixed | only that page dies: close and reopen Safari |
| 🔴 | Rare UI freeze (`-816`) | the GPU is idle and healthy, but backboardd stops asking for new frames; cause unknown. Some reports are false alarms (display locked) | sometimes recovers by itself, otherwise reboot. **Not seen lately, not proven fixed** |
| 🟠 | 123 key toggles Shift | it should switch to numbers; cause not proven (iPadOS gets a 610 pt wide screen, narrower than any iPad) | hold Volume Up and tap the screen, split into 10 columns for 1-9 and 0, with an on-screen guide |
| 🟠 | Skipped frames | short 100-150 ms hitches; about half the 60 Hz periods are skipped under load, and stalls reach about 1 s when Safari and the UI compete for the GPU | usable; work planned (G8e) |
| 🟠 | Tearing | there is one screen buffer, and the GPU copies into it while the panel reads it | planned: two buffers with a switch between frames (f2-flip) |
| 🟠 | Slow page loading | web pages load slowly although a speed test shows about 60 Mbit/s; cause unknown | none; to be looked at (web1) |
| 🟠 | Late frames (`-803`) | under load a frame can come more than 1 s late. In `gr2c` one such frame also put the display back on the slow CPU path until reboot | reboot |
| 🟠 | Garbled live text | text that updates live (search suggestions) can look broken. Suspected cause: a frame can be copied to the panel before the GPU has finished it | fix planned. **✅ Fixed in `gr2b`** by the 8-channel memory layout; the suspected cause was wrong |
| 🟠 | Copy/paste and key flicks | did not work in manual tests | none |
| 🟠 | Single touch only | no multi-touch gestures | Volume Down hold for Home |
| 🟠 | Panel stays on when locked | it only dims. Real panel off/on works in test images (G8d-3/4), but colours were seen to break after a wake | parked |
| 🟠 | Lock screen expects a Home button | a boot helper presses Home a few times after start and stops at the first touch | hold Volume Down for about 0.6 s. **✅ Fixed (`swipe-home`):** the text now says "swipe up to unlock". Swiping up already worked before; only the text is new |
| 🟡 | Keyboard cut off on the right | iPad layouts are wider than the 20:9 screen | none |
| 🟡 | Slow Wi-Fi join | takes 20-30 s, so Settings may first say "Unable to join"; scans are slow (1 ms polling) | wait, it connects. **✅ The join is fixed** (0.44 s); scan speed not measured again |
| 🟡 | No Wi-Fi icon in the status bar | the connection itself works | none |
| 🟡 | Icon artwork looks slightly shifted | home screen and Settings icons | **✅ Fixed in `gr2b`** |
| 🟡 | Shut Down reboots to Android | the PMIC is left set to reset | none |
| 🟡 | Wrong time zone | defaults to US/Pacific | none yet, local time zone planned |
| 🟡 | Photos: Hidden / Recently Deleted | ask for a passcode that can't be set or turned off (software keybag) | none |

## Does not work

- Sound
- Cellular: no calls, SMS or mobile data
- Camera
- Apple ID and App Store: not supported, not tested
- Saving data: everything is gone after a restart
- Some built-in apps are missing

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
| G8e | 60 Hz without skipped frames, then 120 Hz 🎯 |
| G9 | port [NativeMetal](https://github.com/IOS4Amethyst/NativeMetal) to iPadOS 17 🔜 |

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

Next, in order: the cause of the Safari GPU hang → **f2-flip** (two screen buffers, against tearing) → **ap1** (missing built-in apps) → **sp1** (speed). Later: lock/wake with correct colours, keyboard and screen width, light persistence, 16 KB pages, G9 (NativeMetal). Backlog: faster Wi-Fi scans (interrupts), status-bar Wi-Fi icon, battery level, audio.

| Series | What | Difficulty |
|---|---|---|
| — | cause of the Safari GPU hang | hard |
| f2-flip, ap1, sp1 | tearing, missing apps, speed | hard |
| — | 123 key, screen width, copy/paste, multi-touch | medium |
| G8e | 60 Hz everywhere, 120 Hz stretch | hard |
| G9 | NativeMetal on iPadOS 17 | hard |
| — | power button lock/wake with correct colours | medium-hard |
| — | Wi-Fi interrupts / faster scans | medium |
| B1–B5 | battery % and charging | partly easy |
| — | time zone, About serial/model | easy |
| TTW1–TTW6 | screen sleep/wake and tap to wake | medium |
| A1–A4 | audio | medium |
| SEN1–SEN4 | sensors | medium-hard |
| P1–P6 | persistence: light first (Wi-Fi, settings, shader cache), then the full Data volume | hard |
| — | dual boot without a PC, UniXNU Explorer | medium |
| C1–C11 | cellular, LTE only (research; [UniXNU/QcomBaseband](https://github.com/UniXNU/QcomBaseband) runs on the same iPadOS build on another SoC) | very hard |
| — | camera, SMS, calls | research only |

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
- bluekyeet: the UFS boot log and the capture of kernel crashes in this repository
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
