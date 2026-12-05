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

## Status (2026-12-05)

| Area | Status | Notes |
|---|---|---|
| Boot to SpringBoard | ✅ | home screen in about 2 min |
| Display | ✅ | backboardd composites on the GPU; CPU copy to the panel waits for the GPU fence (most flicker gone) |
| Touch | ✅ | Goodix, single finger; keyboard, Control Center, Spotlight work |
| SMP | ✅ | 8/8 cores |
| Memory | ✅ | 8 GiB usable (was 4.75 GiB), in-memory compressor on |
| GPU (Adreno 810) | 🟡 in progress | backboardd on the GPU: blur, touch and redraw work (G7f-1i); other apps next (G7f-2) |
| Date/time | ✅ | set at boot from the PMIC RTC counter + a saved offset (or a PC stamp); refused safely if the counter resets |
| Time zone | 🟡 | defaults to US/Pacific; local time zone comes with the next seed |
| Blur | 🟡 | visible, but collapses to one colour (brown); fix in progress (M1) |
| Icons | ❌ | need SpringBoard on the GPU (G7f-2) |
| Shut down / reboot | ❌ | hangs at "shutting down"; force reboot for now |
| Persistence | ❌ | Data lives in RAM |
| Wi-Fi | 🔜 soon | WCN6750; same chip already works on another SM7635 port, see below |
| Audio | 🔜 planned | same-SoC reference (asteroids speakers) |
| Battery / buttons / reboot | 🔜 planned | references found (HakiOS, PSCI) |
| BT / cellular / camera | ❌ | research only, see roadmap |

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
| G7f-2a | map wait no longer holds the driver's global lock 🔜 |
| G7f-2 | GPU access for all apps (icons) 🔜 |
| G8 | GPU presenter: GPU-accelerated iPadOS UI (smooth, icons, blur) 🎯 |

Every hardware stage runs behind its own boot argument, a store guard, bounded waits and a host-side chain test (fault runs + mutants) before it ever touches the phone. Each passing stage is kept as a `milestone/*` tag.

## Wi-Fi (planned)

| Item | Status | Notes |
|---|---|---|
| Wi-Fi chip identified | ✅ | WCN6750 (`icnss2 17110040.qcom,wcn6750`), firmware on the WPSS DSP (`qca6750/wpss.mdt`) |
| Same-SoC reference | ✅ found | [filipnavara/UniXNU-asteroids](https://github.com/filipnavara/UniXNU-asteroids) (Nothing Phone 3a, SM7635): WCN6750 joins WPA2 and loads web pages |
| Other references | ✅ | [HakiOS](https://github.com/oosexgang/hakios-xnu-kernel) WCN6750 driver; [UniXNU/Ath12kWifi](https://github.com/UniXNU/Ath12kWifi) |
| Plan | ✅ | `PLAN-wifi.md`: W0 read-only survey → W1 DSP up → W2 handshake → W3 scan → W4 WPA2 connect → W5 internet |
| Bring-up | 🔜 | after G7f-2 |

## Roadmap

| Series | What | Difficulty |
|---|---|---|
| G7f → G8 | GPU for all apps, then the GPU presenter (smooth UI, icons, blur, resolution) | hard |
| W0–W5 | Wi-Fi (porting the asteroids path) | medium |
| HWB1–HWB3 | hardware buttons (removes the automatic Home press) | easy |
| B1–B5 | battery % and charging | partly easy |
| — | reboot / power-off (PSCI), time zone, About serial/model | easy |
| TTW1–TTW6 | screen sleep/wake and tap to wake | medium |
| A1–A4 | audio | medium |
| SEN1–SEN4 | sensors | medium-hard |
| P1–P6 | persistence (Data volume on flash) | hard |
| — | dual boot without a PC, UniXNU Explorer | medium |
| C1–C11 | cellular data (research; [UniXNU/QcomBaseband](https://github.com/UniXNU/QcomBaseband) as reference) | hard |
| — | camera, SMS, calls | research only |

## Safety

- RAM-only boots: nothing is flashed during tests; a reboot returns to Android.
- The only storage writes are to a bounded log window at the end of the `unixnu` partition.
- The RAM Data seed is built in CI and encrypted with a CI secret.
- No Apple system images, trust caches or firmware are distributed here.

## Credits

Developed by [TheTechGuy69](https://github.com/TheTechGuy69) with Claude (Anthropic) via Claude Code.

Built on [andr0d1v/UniXNU-amethyst](https://github.com/andr0d1v/UniXNU-amethyst), [IOS4Amethyst](https://github.com/IOS4Amethyst) (NativeAdreno, AdrenoMetal), rootstockos/UniXNU and Project Silicium (Mu-Silicium UEFI). Research references: [filipnavara/UniXNU-asteroids](https://github.com/filipnavara/UniXNU-asteroids), [HakiOS](https://github.com/oosexgang/hakios-xnu-kernel), [UniXNU/QcomBaseband](https://github.com/UniXNU/QcomBaseband). Thanks to everyone who made this possible.

## Disclaimer

Not affiliated with Apple, Xiaomi or Qualcomm. For research and education. You need your own legally obtained iPadOS image. Use at your own risk.
