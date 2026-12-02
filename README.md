# UniXNU for Redmi Note 14 Pro+ 5G (amethyst) — iPadOS 17 branch

iPadOS 17.7.11 running on the Xiaomi Redmi Note 14 Pro+ 5G (`amethyst`, SM7635), booted RAM-only with `fastboot boot` from its own `unixnu` partition. Android stays installed and untouched.

> **Note:** upstream ([IOS4Amethyst/UniXNU-amethyst](https://github.com/IOS4Amethyst/UniXNU-amethyst)) has moved its mainline to **iOS 27**. This fork stays on **iPadOS 17** (the proven path) until the GPU work is finished. An iOS 27 track may follow later.

| | |
|---|---|
| Device | Redmi Note 14 Pro+ 5G (`amethyst`) |
| SoC / GPU | SM7635 / Adreno 810 |
| OS | iPadOS 17.7.11 (21H461) |
| Boot | Mu-Silicium UEFI → DarwinBoot → XNU, RAM-only `fastboot boot` |
| Root | owner-verified APFS root on a dedicated `unixnu` partition |
| Data | RAM Data volume (no persistence yet) |
| Branch | `log-routea` (development) |
| Maintainer | [TheTechGuy69](https://github.com/TheTechGuy69) |

## Status (2026-12-02)

| Area | Status | Notes |
|---|---|---|
| Boot to SpringBoard | ✅ | home screen in about 2 min |
| Display | ✅ CPU | CPU presentation, write-combined framebuffer |
| Touch | ✅ | Goodix, single finger; keyboard, Control Center, Spotlight work |
| SMP | ✅ | 8/8 cores |
| GPU (Adreno 810) | 🟡 in progress | NativeAdreno published, Metal add-on installed, backboardd's first GPU jobs ran (G7f-1, partial) |
| Date/time | ✅ | set at boot from the PMIC RTC counter + a saved offset (or a PC stamp); refused safely if the counter resets |
| Time zone | 🟡 | defaults to US/Pacific; local time zone comes with the next seed |
| Icons / blur | ❌ | need the GPU (CoreImage/Metal) |
| Shut down / reboot | ❌ | hangs at "shutting down"; force reboot for now |
| Persistence | ❌ | Data lives in RAM |
| Wi-Fi | 🔜 soon | chip identified (WCN6750), see below |
| BT / cellular / audio / camera | ❌ | not started |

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
| G7f-1b–G7f-2 | stall diagnostics, the fix, then GPU access for all apps 🔜 |
| G8 | GPU presenter: GPU-accelerated iPadOS UI (smooth, icons, blur) 🎯 |

Every hardware stage runs behind its own boot argument, a store guard, bounded waits and a host-side chain test (fault runs + mutants) before it ever touches the phone. Each passing stage is kept as a `milestone/*` tag.

## Wi-Fi (planned)

| Item | Status | Notes |
|---|---|---|
| Wi-Fi chip identified | ✅ | WCN6750 (`icnss2 17110040.qcom,wcn6750`), firmware on the WPSS DSP (`qca6750/wpss.mdt`) |
| Reference driver | ✅ found | [HakiOS](https://github.com/oosexgang/hakios-xnu-kernel) has a WCN6750 XNU driver (Darwin 26/27) |
| Host study | 🔜 soon | map board resources from the Android DTB, compare XNU APIs with iPadOS 17 |
| DSP bring-up / scan / connect | ❌ | after GPU (G8) and persistence |

## Safety

- RAM-only boots: nothing is flashed during tests; a reboot returns to Android.
- The only storage writes are to a bounded log window at the end of the `unixnu` partition.
- The RAM Data seed is built in CI and encrypted with a CI secret.
- No Apple system images, trust caches or firmware are distributed here.

## Credits

Developed by [TheTechGuy69](https://github.com/TheTechGuy69) with Claude (Anthropic) via Claude Code.

Built on [andr0d1v/UniXNU-amethyst](https://github.com/andr0d1v/UniXNU-amethyst), [IOS4Amethyst](https://github.com/IOS4Amethyst) (NativeAdreno, AdrenoMetal), rootstockos/UniXNU and Project Silicium (Mu-Silicium UEFI). Thanks to everyone who made this possible.

## Disclaimer

Not affiliated with Apple, Xiaomi or Qualcomm. For research and education. You need your own legally obtained iPadOS image. Use at your own risk.
