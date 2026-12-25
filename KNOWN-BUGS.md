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

## Found or confirmed by gr2 (2026-12-25), most important first
Proof with log lines: PLAN-min-boots.md section 12.

| ID | Bug | Level | State |
|---|---|---|---|
| KB-2 | A WebKit job hangs the GPU (gr2: 2 times, A9: once). Recovery works | proven; stuck command unknown | OPEN, needs KB-4 first |
| KB-3 | Presenter switches off for the whole boot after 3 late frames, also when another app's hang made them late. Then CPU copies: slow, tearing | proven | fix written, in gr2b (not booted) |
| KB-4 | Hang capture cannot read the commands: `native_adreno_dram_read32` is never set on this board; the message "NO BUFFER" is wrong | proven | fix written, in gr2b (not booted) |
| KB-5 | Shifted logo pieces and wrong letters inside words: `macrotile_mode` 0 where Linux uses 8 channels | probable | fix written, in gr2b behind its own switch (not booted) |
| KB-6 | After a hang the page stays dead until Safari is closed: WebKit keeps the process whose GPU device is lost | proven | OPEN, planned (PLAN-min-boots.md 13) |
| KB-7 | Closing a process with many GPU buffers holds the driver lock and blocks the screen (up to 0.8 s) | probable | OPEN |
| KB-8 | A screen frame over 1 s late with 20 of backboardd's own jobs waiting (t=735 s) | cause unknown | OPEN |

## Also parked until after W4/G8d (PLAN-gpu-G7f.md §58)
WidgetRenderer encoder (G7f-2l), brown blur, DVFS (G7f-2g), GX clock above 763 MHz.
