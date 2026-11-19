# Plan: CPU governor (EPSS) and thermal, 2026-11-19, PLAN ONLY, needs the owner's approval before any build

## Why
- display5 ran all 8 cores (SMP, diag7's code) at whatever clocks UEFI left them, with no governor. The owner reports "warm, not hot" after ~5.5 min.
- The run that went fastest so far (V23) used the governor: the lock screen ran 274 s with no hang. Domains scaled d0 441-1804 MHz, d1 1286-2400, d2 1324-2304. Throttled windows: d0 28 of ~10,500, d1/d2 0 (WORKING-BOOT.md:169-175).
- A governor would raise clocks when busy (faster boot and frames) **and** drop them when idle (less heat). Today we do neither.

## What exists
- `scripts/log/CpuFreqProbe.cpp`: copied unchanged from asteroids `e12eb61`, from UniXNU-sheng `08cde20`. 334 lines. Not linked in any Route A image.
- `sheng-cpufreq=<n>` modes:
  - **1** read-only report (enable bit, current/requested level, highest LUT entry per domain);
  - **2** vote domain 0's highest non-turbo level;
  - **3** the same in every domain;
  - **4** governor (16 ms windows, 1.25x schedutil margin, hispeed jump at 90 % busy, 4-window hold before lowering).
- Other args: `-cap=<MHz>`, `-min=<MHz>`, `-boost-ms` (touch boost, idle without touch), `-frame-ms`/`-frame-pct` (GPU frame floor, idle without NativeAdreno).
- **Hardware access:**
  - It maps the three EPSS domain windows 0x17d91000 / 0x17d92000 / 0x17d93000 (4 KiB each, `kIOMapInhibitCache`): domain 0 = cpus 0-3 (A520), 1 = cpus 4-6 (A720), 2 = cpu 7 (A720 prime).
  - It **reads** `ENABLE` 0x0, `DOMAIN_STATE` 0x20, `DCVS_CTRL` 0xb0 and the LUT at 0x100.
  - It **writes** only `PERF_STATE` 0x320, and the per-core rows 0x320+4·c when `DCVS_CTRL` bit 0 is set, each followed by `dsb sy` (CpuFreqProbe.cpp:86-89, 120-128, 184-186).
  - No RPMh, SCMI, CPUCP, OSM mailbox or regulator writes. Voltage follows the EPSS hardware.
- **Dependencies:**
  - `sheng_cpu_idle_mach` (AmethystCpuIdle.c, already linked) for busy shares.
  - A periodic `sheng_cpufreq_poll()`, "called every log round": our BootLog does not call it (only weak data imports). **Open item:** add a caller (for example the existing 1 s HID timer or the governor thread itself) and check that mode 4 needs nothing else.

## Thermal
- **No thermal driver exists upstream or here:** no TSENS, LMh or thermal-zone code in UniXNU, UniXNU-amethyst or the drivers.
- On SM7635, overheating is handled in hardware: **LMh/EPSS lowers the domain frequency by itself** (the probe's "throttled windows" measure exactly that: domain state < vote).
- The safety net with a governor is therefore the same as today, hardware limits, plus lower clocks when idle.
- A TSENS **read-only** temperature report (sensor addresses from the Android DTS) would be a separate, later plan. It gives visibility, not control.

## Staged plan
| Stage | Image | Hardware access | Needs approval | Passes when |
|---|---|---|---|---|
| 1 | display6 + `CpuFreqProbe` linked (display archive, called from the late probe) + `sheng-cpufreq=1` | **read-only MMIO** of the 3 EPSS windows (maps device memory, reads ENABLE/STATE/DCVS/LUT) | **yes** (first MMIO access by our code since the display; reads only) | log shows each domain's UEFI-left frequency, LUT and enable bit; nothing else changes |
| 2 | stage 1 with `sheng-cpufreq=4 sheng-cpufreq-cap=<moderate, e.g. 1800>` | **writes** PERF_STATE (0x320, per-core rows) in the 3 domains | **yes** | governor rows show scaling, throttled windows ≈ 0, phone no warmer than display5, boot/frames faster |
| 3 | stage 2 without the cap (V23's ranges) | same writes, higher levels | **yes** | as stage 2; compare heat |

**Verification for each image:** the generator's IO allowlist extended exactly to the 3 EPSS windows; disassembly shows stores only to `PERF_STATE` offsets and nothing in stage 1. Plus the usual checks: write bounds, framebuffer-only display, no GPU power-up, 0 unresolved symbols, seed unchanged.

**Recorded risks:**
- Heat (the old "8 cores at boot clocks" hangs were blamed on heat, never confirmed; V23 with the governor did not hang).
- The governor's touch boost and frame floor are inert here: no touch, no GPU.
- A wrong vote can only select a LUT level the hardware lists, and EPSS clamps to it. No voltage is set by our code.

Nothing built. Waiting for approval of stage 1.
