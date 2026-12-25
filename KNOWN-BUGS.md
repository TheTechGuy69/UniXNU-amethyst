# Known bugs (amethyst)

Bugs we know about and have parked on purpose. Each entry lists a repro, the evidence, and the plan to resolve it.

## KB-1: typing → SpringBoard respring (metal2vulkan DeviceLost). Parked for the G8 stages (owner, 2026-12-09)
- **Repro:** open Messages, press one key, go home. Expect 1 respring on the keypress, and often a second one on the home screen without input.
- **Seen:** G7f-2t (2026-12-09, PLAN-gpu-G7f.md §61). The GPU archive is identical to G7f-2k's, so the bug most likely predates G7f-2t: G7f-2k had no keyboard use.
- **Evidence:**
  - Driver client text for SpringBoard: "surface import refused: no-copy buffer: DeviceLost", then "buffer refused: DeviceLost" and "commandBuffer refused: DeviceLost".
  - Timing: about 2 s after kbd/InputUI start, and about 1 s after Messages starts (whose own device creation fails, Vulkan -3).
  - RenderBox crashes on the nils: "unable to create quad buffer" (SIGABRT in RB::Device::Device), and a nil encoder at RenderBox+0x29080 (SIGSEGV pc 0, the WidgetRenderer signature).
  - GPU healthy: 0 hangs/faults, all submits completed. No jetsam.
- **Candidates** (metal2vulkan 624bab3):
  1. A read of a released host import (no-copy buffer residency, buffer.rs pages() → mark_lost). The first logged failure is a surface import.
  2. VK_ERROR_DEVICE_LOST from Turnip on a submit or wait.
- **Probe plan G7f-2u** (log only, driver side, no CI): per connection, the first non-zero status the driver returns on submit / wait / map / import (process, selector, status, t), logged at the next dump.
  - No driver error before SpringBoard's DeviceLost means candidate 1: fix the m2v residency policy.
  - An error means candidate 2: fix the driver.
- Related, parked the same way: the WidgetRenderer nil encoder (G7f-2i/§55).

## Found or confirmed by gr2 and gr2b (2026-12-25), most important first
Proof with log lines: PLAN-min-boots.md sections 12 (gr2) and 14 (gr2b).

| ID | Bug | Level | State |
|---|---|---|---|
| KB-2 | A WebKit job hangs the GPU (gr2b: 3 times, gr2: 2, A9: once). Recovery works. Place: BV at the job's first draw, BR behind `CP_THREAD_CONTROL` 08000001 after the first pass | place proven (gr2b, 3 of 3); cause not | OPEN, test planned (reset before every job, section 14) |
| KB-3 | Presenter switches off for the whole boot after 3 late frames, also when another app's hang made them late. Then CPU copies: slow, tearing | proven | Half confirmed in gr2b: a frame behind a hang is no longer counted, presenter stayed on. The new try after a switch-off is not tested |
| KB-4 | Hang capture cannot read the commands: `native_adreno_dram_read32` is never set on this board; the message "NO BUFFER" is wrong | proven | FIXED, 3 complete captures in gr2b |
| KB-5 | Shifted logo pieces and wrong letters inside words: `macrotile_mode` 0 where Linux uses 8 channels | proven | FIXED in gr2b (owner: icons, letters and logo right everywhere) |
| KB-6 | After a hang the page stays dead until Safari is closed: WebKit keeps the process whose GPU device is lost | proven | OPEN, planned (PLAN-min-boots.md 13) |
| KB-7 | Closing a process with many GPU buffers holds the driver lock and blocks the screen (up to 0.8 s) | probable | OPEN |
| KB-8 | A screen frame over 1 s late with 20-32 of backboardd's own jobs waiting (gr2 t=735 s; gr2b t=868 and 893 s, gives -803) | backlog proven, why the jobs are slow unknown | OPEN |
| KB-9 | Tearing also with the presenter on: the GPU copies into the one buffer the panel is reading | proven | OPEN, f2-flip |
| KB-10 | At 70.0 C the heat guard closes the GPU for the whole boot and nothing slows the phone down (gr2b reached 66.3 C) | proven in code, not seen | OPEN, th1 |
| KB-11 | The new hang rule (log only) is blind until the healthy sample at t=780 s: it called 1 of 3 hangs | proven | OPEN, do not switch the rule on before it is fixed |
| KB-12 | WebKit's GPU process uses 0.6-0.7 GB, its limit is 300 MB: iOS ends it when Safari goes to the background | proven | Watch, mem1 |

## Also parked until after W4/G8d (PLAN-gpu-G7f.md §58)
WidgetRenderer encoder (G7f-2l), brown blur, DVFS (G7f-2g), GX clock above 763 MHz.
