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
| KB-2 | A WebKit job hangs the GPU (gr2b: 3 times, gr2: 2, A9: once). Recovery works. Place: BV at the job's first draw, BR behind `CP_THREAD_CONTROL` 08000001 after the first pass | place proven (gr2b, 3 of 3); cause not | OPEN. The reset before every job is NOT the cure: gr2f-log had 2 real hangs (t=881 and 949 s, same place) with that reset on and Turnip's A810 vertex buffer sizes (Mesa d60076223315) in; both recovered in under 1 s. No more work on the Turnip side: g9 |
| KB-3 | Presenter switches off for the whole boot after 3 late frames, also when another app's hang made them late. Then CPU copies: slow, tearing | proven | Half confirmed in gr2b: a frame behind a hang is no longer counted, presenter stayed on. The new try after a switch-off is not tested |
| KB-4 | Hang capture cannot read the commands: `native_adreno_dram_read32` is never set on this board; the message "NO BUFFER" is wrong | proven | FIXED, 3 complete captures in gr2b |
| KB-5 | Shifted logo pieces and wrong letters inside words: `macrotile_mode` 0 where Linux uses 8 channels | proven | FIXED in gr2b (owner: icons, letters and logo right everywhere) |
| KB-6 | After a hang the page stays dead until Safari is closed: WebKit keeps the process whose GPU device is lost | proven | OPEN, planned (PLAN-min-boots.md 13) |
| KB-7 | Closing a process with many GPU buffers holds the driver lock and blocks the screen (up to 0.8 s) | probable | OPEN |
| KB-8 | A screen frame over 1 s late with 20-32 of backboardd's own jobs waiting (gr2 t=735 s; gr2b t=868 and 893 s, gives -803) | backlog proven, why the jobs are slow unknown | OPEN; gr2c had one at t=819 s, and it blocked the presenter (KB-13) |
| KB-9 | Tearing also with the presenter on: the GPU copies into the one buffer the panel is reading | proven | OPEN, f2-flip |
| KB-10 | Heat: at 70.0 C only the GPU slows down (763 to 510 MHz, back below 65.0 C); the CPU is never slowed, and the GPU closes for the whole boot if that fails or 264 MHz is still too hot (gr2b reached 66.3 C). Corrected 2026-12-25: it does not close at 70 C at once | proven, seen in gr2c | OPEN, th1. gr2c: 73.4 C at most; three drops to 510 MHz, back after 3, 7 and 2 s |
| KB-11 | The new hang rule (log only) called 1 of 3 hangs: it took a detector bit that came within the job's first 500 ms for an old one; its looks are also blocked until t=780 s | proven | Fixed in code (gr2c), not booted; do not switch the rule on before a boot shows it |
| KB-12 | WebKit's GPU process uses 0.6-0.7 GB, its limit is 300 MB: iOS ends it when Safari goes to the background (gr2 to gr2d). In gr2e and gr2e-on it was ended while in front, because the whole phone ran short of memory | proven | Watch, mem1 |
| KB-13 | One lost frame blocks the GPU presenter for the rest of the boot: a frame nobody picked up in 100 ms (gr2c t=819 s), or one whose backboardd died (gr2d t=401 s), is never released, so every later frame is copied by the CPU. The presenter still says "on" | both ways reproduced on the PC with the unchanged code | Fixed in code with PC tests (kb13, PLAN-min-boots.md 17), not built, not booted |
| KB-14 | Web pages load very slowly on a fast line | seen by the owner, cause unknown | OPEN, web1 after sp1, read only first |
| KB-15 | backboardd ends itself, "Failed to create IOSurfaceAccelerator" (gr2d t=about 401 s, with YouTube): CoreAnimation wants Apple's hardware scaler, which this port does not have; one respring | the missing scaler: proven by the crash report; YouTube as the trigger: probable | OPEN, planned: tube1 (PLAN-min-boots.md 18) |
| KB-16 | backboardd's GPU buffers can grow: 3.1 GiB of its own in gr2e-on at 558 s (0.3 to 3.7 GiB peak at other boots), 7 MiB free, then iOS ends processes. A few dozen blocks of 50 to 61 MiB each, not many small ones; it falls again within a minute (5.7 to 2.0 GiB in the same process), so a burst, no permanent leak; seen again in gr2f-log (3.0 to 1.9 GiB in 31 s). Our kernel driver frees when asked (0 failed frees). Holder: the Metal translation layer on the Turnip side, which keeps unused picture memory for 10 s without an upper limit and looks at it only at the next allocation | size, burst and kernel driver proven; the translation layer as holder: strong guess, no log has the age of a block | No fix on the Turnip side (owner). NativeMetal does not bring it along by its code: 64 + 64 MiB kept at most, 1.5 s, to be measured in g9a |
| KB-17 | Freeing GPU memory stopped the driver: every free moved the driver's whole list of mapped pages with the lock held (gr2e-on: 210 frees held it 1.98 s in about 2 s, three frames came over 1 s late, the presenter went off, -802) | proven (gr2e-on's log, PLAN-min-boots.md 23) | FIXED by gr2f's tree (bit 36), booted in gr2f-log: 11 kills of Safari's GPU process, 0 late frames, presenter never off. Longest single free 6.9 ms, goal was 2. KB-7 (a closing process holds the lock) is a different path and stays OPEN: no number in this boot |

## Also parked until after W4/G8d (PLAN-gpu-G7f.md §58)
WidgetRenderer encoder (G7f-2l), brown blur, DVFS (G7f-2g), GX clock above 763 MHz.
