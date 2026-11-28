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

## Status (2026-11-28)

| Area | Status | Notes |
|---|---|---|
| Boot to SpringBoard | ✅ | home screen in about 1:20 |
| Display | ✅ CPU | CPU presentation, write-combined framebuffer |
| Touch | ✅ | Goodix, single finger; keyboard, Control Center, Spotlight work |
| SMP | ✅ | 8/8 cores |
| GPU (Adreno 810) | 🟡 in progress | first GPU-drawn frame works; Metal hand-off next |
| Date/time | ✅ | set at boot from the PMIC RTC counter + a saved offset (or a PC stamp); refused safely if the counter resets |
| Time zone | 🟡 | defaults to US/Pacific; local time zone comes with the next seed |
| Icons / blur | ❌ | need the GPU (CoreImage/Metal) |
| Shut down / reboot | ❌ | hangs at "shutting down"; force reboot for now |
| Persistence | ❌ | Data lives in RAM |
| Wi-Fi / BT / cellular / audio / camera | ❌ | not started |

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
| G7d-1 | GPU stays on at 264 MHz for 10 min, GPU temperature read (tsens), 70 °C safety stop 🟡 testing |
| G7d-2–G7f | in-kernel test client, NativeAdreno hand-off, Metal discovery, Metal add-on 🔜 |
| G8 | GPU-accelerated iPadOS UI (smooth, icons, blur) 🎯 |

Every hardware stage runs behind its own boot argument, a store guard, bounded waits and a host-side chain test before it ever touches the phone. Each passing stage is kept as a `milestone/*` tag.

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
