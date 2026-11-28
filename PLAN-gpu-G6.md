# Plan: GPU stage G6 (render target, first draw, first visible GPU frame) and the RTC fix. 2026-11-27. PLAN ONLY: nothing built, nothing approved

## 0. Stages
| Stage | Arg | Content | Needs |
|---|---|---|---|
| G6a | sheng-gpu-power=20 | a render target buffer mapped through the GPU's SMMU context, proved with three CP writes | G5f PASS (done) |
| G6b | sheng-gpu-power=21 | 2D-engine solid fill of that buffer, every pixel read back | G6a PASS |
| G6c | sheng-gpu-power=22 | the 2D engine draws into the console framebuffer; held on screen; milestone | G6b PASS |
| RTC | amethyst-rtc=1 | read the PMIC RTC over SPMI, set the wall clock | its own approval; no GPU |
Each GPU mode runs everything before it (up to G5f), does its work while G4f's GX request is held, then releases and powers down.
Frame buffers are RAM; nothing is written to flash. Modes above the built one stay refused. One boot per stage; the next is built only after the log is read.

## 1. What upstream did (V42/V43 on this phone, old ROM)
- Mapping: after the CP started it mapped extra buffers with `vm->map` (IB at 0x400000, bar IB at 0x500000, adopted framebuffer pages at 0x800000).
- First pixels: **no draw engine**. The CP wrote them (`CP_MEM_WRITE`, one per row) into a 48-row bar in the console framebuffer; red/green/blue read back; seen before the lock screen.
- Real GPU rendering happened only from user space (Mesa Turnip in the add-on, V47+). So **G6b/G6c's 2D-engine path has no kernel precedent here**; its source is Mesa.

## 2. Sources for the 2D engine
Mesa main 95fc55fc8eb5 (fetched 2026-11-27; to be pinned): `tu_clear_blit.cc` (r2d_setup_common, r2d_coords, r2d_dst_buffer, r2d_run), `tu_cmd_buffer.cc`
(tu_init_hw, emit_rb_ccu_cntl), `a6xx.xml` (A8XX variants), `adreno_pm4.xml`, `freedreno_devices.py` (A810 = a8xx_gen1 + a8xx_vpc_cache_sm, GMEM 576 KiB, 1 CCU).
Before building: `derive-g6-ring.py` regenerates every dword below from the pinned files (as derive-a810-hwinit.py does) and fails on any difference.
**Not verified:** Turnip also writes its static register block (including A8XX "magic" registers) before any 2D work. Section 5 sends only the registers the 2D path sets.
A810's `RB_CCU_CACHE_CNTL` value 0x00200060 (colour CCU at GMEM 0x60000, depth at 0x20000, both full) is my hand calculation of fd6_calc_gmem_cache_offsets.

## 3. Common rules
**Guard:** closed lists. A write-pointer store (GPU 0x201c) only if the ring words in RAM equal the expected words up to that pointer and zero beyond, and every
earlier fence was seen. Mapping: exact iova, size, permissions, once each; SMMU stores only the recorded maintenance list. The GPU can reach only mapped pages.
**Waits:** fence <= 200 ms and <= 10000 polls (20 us); idle <= 100 ms; hold (G6c) fixed count of 100 ms sleeps. No log line inside a wait.
**After each submission:** read RBBM_STATUS, INT_0, CP fault status, BR fault words, SMMU bank 0 FSR/FAR, GFSR.
**Clean stop:** a failure with no fault bit: no further ring write, release OOB, slumber. A GMU, CP or SMMU fault: OOB clear, assert CM3_SYSRESET, no slumber.
A halt or slumber that does not finish: stop there, log `GX MAY BE ON`, no panic. Reboot after any failure. No retry, no unmap, nothing freed.

## 4. G6a: render target through the SMMU
- Buffer: 256 x 256, 4 bytes per pixel, pitch 1024, 0x40000 bytes, cacheable, pages scattered. Filled with 0xa5a5a5a5 by the CPU and cleaned.
- `vm->map(rt, iova 0x400000, read|write, writeback 0, shareability 2)`. Page-table writes are RAM. SMMU stores: expected the context's TLB maintenance only
  (bank 0: TLBIASID 0x20610 = 2, TLBSYNC 0x207f0 = 0xffffffff, then poll TLBSTATUS), **or none** for a never-mapped range. I will record the real list on the
  host from the real kit before building, as for G5b; any other store comes back to you.
- Ring from word 50: three `CP_MEM_WRITE`, then fence 5 (write pointer 69):
  `703d8003 00400000 00000000 06a00001` (first pixel), `703d8003 00420200 00000000 06a00002` (row 128, column 128), `703d8003 0043fffc 00000000 06a00003` (last),
  `48082c01 00000005 70460004 88000031 00300004 00000000 00000005`.
- GPU stores: 0x201c = 0x45. PASS: after invalidate, exactly those three words changed, the other 65533 are poison; no fault; idle.
- Verdicts: -120 not run, -121 guard, -122 alloc/map, -123 fence, -124 contents, -125 fault.

## 5. G6b: first draw, a clear-to-colour rectangle, with read-back
Clear, not a triangle: a triangle needs vertex and fragment shaders compiled for this GPU and the whole 3D state; that is a later stage.
Draw: the inner square (64,64)-(191,191) in colour bytes 40 80 c0 ff, so the border proves the coordinates. 48 ring words from word 69, write pointer 117:
```
70970001 00000001                              CP_THREAD_CONTROL BR
70460001 00000019  70460001 00000033           CCU_INVALIDATE_COLOR, CACHE_INVALIDATE7
70268000                                       CP_WAIT_FOR_IDLE
4088e501 00200060                              RB_CCU_CACHE_CNTL
488c3401 00000000                              RB_A2D_DEST_BUFFER_ARRAY_PITCH
70e50001 0000000c                              CP_SET_MARKER BLIT2DSCALE
488c0101 00000000                              RB_A2D_PIXEL_CNTL (no blending)
408c0001 00f03080  40850001 00f03080           RB / GRAS_A2D_BLT_CNTL: solid, RGBA8, mask f
48b2d201 20000000  40a9bf01 0000f180           TPL1_A2D_BLT_CNTL, SP_A2D_OUTPUT_INFO
488c2c04 00000040 00000080 000000c0 000000ff   clear colour
408c1704 00000030 00400000 00000000 00000010   dest: RGBA8 linear, base 0x400000, pitch 1024
40850502 00400040 00bf00bf                     TL (64,64), BR (191,191)
702c0001 00000003                              CP_BLIT (BLIT_OP_SCALE)
70460001 00000021  70268000                    CCU_CLEAN_COLOR, CP_WAIT_FOR_IDLE
48082c01 00000006 70460004 88000031 00300004 00000000 00000006    fence 6
```
All register writes are made by the CP from the ring; the only CPU store is 0x201c = 0x75. The buffer is re-poisoned (CPU) and cleaned first.
PASS: all 65536 pixels: 16384 inside = 0xffc08040, 49152 outside = 0xa5a5a5a5; fence 6; no fault; idle. On a mismatch log counts and the first bad pixel.
This is also the first proof that the GPU left secure mode (as I understand it, a GPU still in secure mode cannot write this memory from the render backend).
Verdicts: -130 not run, -131 guard, -132 buffer, -133 fence, -134 pixels, -135 fault.
**Risks:** a wrong or missing register can hang the 2D engine or the CP (fence timeout) or draw wrong pixels. A hang may also stop the GBIF halt/slumber (section 3).
The CP protect table (47 entries, set in hw_init) is not yet checked against these registers; the derive script will check it.

## 6. G6c: the first visible GPU frame
- Screen 1220 x 2712, row 4880 bytes (log). 4880 is not a multiple of 64, which the 2D pitch needs; 4 x 4880 = 19520 is. So each rectangle is **four interleaved
  blits** (rows y+k, step 4), pitch 19520, base = that row's address rounded down to 64, x shifted by the remainder (0, 4, 8, 12 pixels).
- Mapping: `adopt` the pages under rows 856..1879: framebuffer + 0x3fb000, 0x4c5000 bytes, write-combined, mapped read/write at iova 0x800000.
  `adopt` zeroes them, so the band goes black first (upstream's did too). The text band (rows 320..495) is outside it.
- Picture: white panel x 98..1121, rows 856..1879; red, green, blue squares 256 x 256 at x 162, 482, 802, rows 1240..1495. Console format is B,G,R,x.
- Ring: section 5's setup, then per rectangle the colour and its four blits, the clean, WFI, fence 7: **213 words**, 16 blits, from word 117, write pointer 330 (0x14a).
  The full list is generated by derive-g6-ring.py and compiled in; the guard compares it word for word. Every blit's bytes must lie inside the mapped band (host-checked
  and re-checked at run time before the write pointer).
- Order: G6b again (must pass), map, draw, fence, read back, **power GX down**, then hold **10 s** with no screen text, then boot continues (the UI overwrites it).
- Read-back: every pixel of the band through the CPU's write-combined map: rectangle colours inside, black outside. The CPU never writes those colours.
- PASS: fence 7, 0 wrong pixels, no fault, slumber ok, **and you see it** (white panel with red, green, blue squares, about 10 s, around 65 s into boot). Photo please.
- Verdicts: -140 not run, -141 guard, -142 map, -143 fence, -144 pixels, -145 fault.
- Milestone: tag `milestone/g6-first-frame`, new folder in ~/unixnu/milestones (image, boot args, SHA256SUMS, report, log text, your photo if you give it),
  image kept forever (README and the memory note updated). The tag and folder are made only after your confirmation of the picture.
- Risk: a wrong address would write elsewhere in the *mapped* band only; anything outside faults in the SMMU. Wrong pitch or x shift shows as a garbled picture.

## 7. RTC (amethyst-rtc=1, default off, separate from the GPU)
**Today:** the wall clock starts at 0 (msgbuf 44.9 s: "UTC time is less then sys time, (0 s)"). `CONFIG_XNU_QCOM_PMIC_RTC=y` is in the defconfig but I found no driver
source or build step for it, so it does nothing.
**What upstream did:** ArmDTPlatform supports a read-only RTC (`IORTCReadOnly` + an offset), but we have no IORTC driver; upstream's SPMI code on this phone is the
read-only button poller (power key worked in upstream's buttons kernel). I know of no upstream RTC read on this phone.
**Registers** (Linux rtc-pm8xxx.c, pmk8350_regs; spmi-pmic-arb.c v7): SID 0, peripheral 0x61 (DT pmk8550 rtc@6100): control 0x6146, time 0x6148..0x614b (32-bit seconds).
**Access:** core 0xc400000 (0x3000) mapped **read-only**: version and the PPID table at 0x2000 + 4n, to find the APID of PPID 0x061. Observer 0xc440000 + APID x 0x20:
command at +0, status +8, data +0x18.
**The only stores** are observer command words (opcode 1 = EXT_READL):
| Read | Value |
|---|---|
| control (1 byte) | 0x08000460 |
| time (4 bytes) | 0x08000483 |
| time LSB again (carry check) | 0x08000480 |
If the LSB went backwards, the last two are repeated once. At most 5 stores per boot.
**Proof of no PMIC write:** a command is how SPMI reads, so "no stores" is not possible; the claim is "no write command". (1) The guard allows only that one address and
those three values. (2) The write channels are never mapped, the core map is read-only, and the observer channel is the read path in Linux. (3) Disassembly: the object has
one store instruction to device memory, behind the guard. (4) Host test with an arbiter model that fails on any write opcode; mutants (write opcode, other offset,
other APID, retry after error) must be caught. No RTC set, alarm or control write exists in the code.
**Waits / stop:** status poll 1000 x 1 us per command; done with error bits, timeout, ambiguous or missing APID, version outside 7.x, or RTC not enabled
(control bit 7 clear): log, show, stop, leave the clock alone, no retry.
**Counter is not wall time.** Android normally keeps an offset. Two-step, no guessing: boot 1 logs the raw counter and changes nothing; you give the matching
Android pair, read-only: `adb shell su -c 'cat /sys/class/rtc/rtc0/since_epoch; date -u +%s'` (since_epoch may already include a kernel offset, so we compare it with our raw
value first). Boot 2 adds `amethyst-rtc-offset=<seconds>` and sets the clock once: counter + offset, only if the result is between 2026-01-01 and 2036-01-01
(`clock_set_calendar_microtime`, from the earliest thread hook we have; the times before and after are logged). RAM Data keeps nothing, so the offset lives in the boot args.
If the battery drains fully the counter restarts and the sanity range rejects it.
**Verdicts:** -150 not run, -151 guard, -152 map/APID, -153 SPMI status, -154 timeout, -155 disabled, -156 unstable, -157 offset missing or out of range (read only).

## 8. Proofs, chain test, two images (each stage)
- check-gpu-g6{a,b,c}.c: guard (every altered word, order, repeat), ring equals the generated list, verdicts, and for G6c the rectangle geometry.
- check-gpu-chain modes 20-22, parallel: the software CP gets a 2D model (takes the registers the ring wrote, fills memory through the SMMU model, refuses a blit in
  secure mode or outside a mapping). Fault runs: alloc/map failing, each fence missing, wrong pixels, SMMU fault, CP fault, GX lost, adopt failing, earlier stage failing
  (then nothing of G6 runs). Mutants: draw despite a failed map, no CCU clean, wrong pitch or shift, read-back skipped, power-down skipped, hold before power-down.
  The model is mine: it proves the driver's handling, not the hardware.
- Object, archive, kernel and image diffs against the previous stage. RTC: its own host test and diffs against the G5f daily args with sheng-gpu-power absent.
- Images `boot-m5-g6x-1.img` (no log, screen only) and `-2.img` (logged); logs in ~/unixnu/logs/m5-gpu-g6x. RTC: boot-m5-rtc-1/-2, logs/m5-rtc.

## 9. Owner decisions, 2026-11-27
1. G6a is its own boot. 2. G6b sends the minimal 2D set; Mesa's full block only if G6b fails. 3. G6c fills the screen directly.
4. The layout is accepted; hold 10 s. 5. RTC: two boots, independent of G6.

## 10. Where Android keeps the RTC offset, and how we pass it (2026-11-27; NOT yet read from this phone)
Neither device tree on the host (live.dtb, uefi-amethyst amethyst.dtb) contains the PMIC `rtc@6100` node, so the host cannot say. Possible places:
| Place | How it is kept | Source |
|---|---|---|
| `ats_*` files written by Qualcomm's time daemon (`/mnt/vendor/persist/time/`, older `/persist/time/` or `/data/vendor/time/`) | 8 bytes, little endian, milliseconds; `ats_2` is the time-of-day one | TWRP's offset loader |
| PMIC SDAM (nvmem cell "offset") or a UEFI variable (`qcom,uefi-rtc-info`) | 4 bytes, used by mainline Linux | rtc-pm8xxx.c |
**Read-only commands for you** (Android, su; they write nothing):
```
adb shell su -c 'cat /sys/class/rtc/rtc0/name /sys/class/rtc/rtc0/since_epoch; date -u +%s'
adb shell su -c 'ls -l /mnt/vendor/persist/time /persist/time /data/vendor/time 2>/dev/null'
adb shell su -c 'for f in /mnt/vendor/persist/time/ats_* /data/vendor/time/ats_*; do [ -f "$f" ] && echo "$f" && xxd "$f"; done'
adb shell su -c 'd=$(find /sys/firmware/devicetree/base -type d -name "rtc@6100" | head -1); echo "$d"; ls "$d"; tr "\0" " " < "$d/compatible"'
```
**How we pass it:** boot argument `amethyst-rtc-offset=<seconds>`, so that wall time = our raw counter + offset.
- RTC boot 1 (no offset) shows and logs the raw counter and the kernel uptime; you note the real UTC (photo of the screen with a clock, or just the minute).
- Offset = (Android `date -u +%s`) - (Android `since_epoch`), **if** since_epoch advances in step with our raw counter (compared across the two systems: the
  difference of the two readings must match the real time between them within a few seconds). It should also equal `ats_2` / 1000. If since_epoch already includes
  an offset (since_epoch is near today's Unix time), use instead real UTC at boot 1 minus our raw counter.
- Boot 2 carries the number. It changes only if Android sets the clock differently or the battery drains; the 2026-2036 range check rejects nonsense.

## 11. Changes, 2026-11-27 (owner follow-up and G6a as built)
- **RTC placement (replaces "independent of G6" in section 9):** step 1 (raw counter, no clock change) is in the **G6a** images, step 2 (offset, set the
  clock) goes in the **G6b** images, behind `amethyst-rtc=1`. It has its own thread, result and verdict; neither gates the other. This build contains no
  clock-setting code. Its screen text is drawn once, 200 rows under the GPU's band, at about 49 s.
- **SMMU stores of the new mapping: none.** The real kit, run on the host through the real probe, stored nothing (page tables are RAM). The G5b guard is
  closed during the map, so a store would be refused, counted and fail the stage (-122).
- G6a does not read the BR pipe's fault words (that needs aperture writes); the only device store is the write pointer 69.
- Chain test: -j12 at nice 10, -j10 above 14e9 bytes of used RAM (owner).

## 12. Android readings from this phone (owner, 2026-11-27)
- rtc0 = rtc-pm8xxx at pmk8550@0 rtc@6100 (the peripheral our code reads). since_epoch **80578**, date -u **1795785567** (2026-11-27 13:19:27 UTC).
- since_epoch carries no offset. Candidate offset = **1795704989** (2026-11-26 14:56:29 UTC), to be checked against ats_2 (expected 1795704989000 ms,
  within a second or two) and our own raw counter in the g6a-2 log.
- ats_* files exist in /mnt/vendor/persist/time and /data/vendor/time (8 bytes each).
- **Correction to section 7:** the 2026-2036 range check does NOT catch a restarted counter (offset + a small counter is still in range). The counter was
  only 22 h old at this reading, so restarts happen. Step 2 needs a stronger rule; open until the cause of the last restart is known.
- Section 10's loop and find commands were wrongly quoted for `adb shell su -c`; use `adb shell "su -c '...'"`.

## 13. RTC step 2 revised, and G6b as built (owner, 2026-11-27)
- Owner: the G6a screen showed 44 s, so the counter restarts at power-on; the fixed offset (sections 10, 12) is dropped.
  **Not yet confirmed from a log.** Section 12's Android readings (80578..80732, surviving a normal reboot) disagree, and the G6a screen also showed
  "UP 44 S" (kernel uptime) next to "RTC RAW". The g6a-2 log decides.
- New: `amethyst-epoch=<UTC>` stamped into the image just before `fastboot boot` by `scripts/log/boot-stamped.py`; wall time = epoch + counter.
  `fastboot boot --cmdline` does not reach XNU (UniXNU takes arguments only from unixnu.toml). The image carries `amethyst-epoch=0000000000`.
- **Guard on the premise:** the clock is set only if the counter is <= 600 s (-158 otherwise) and the epoch and result fall in 2026-2035 (-157).
- Known error: about the transfer time (3 s) plus whatever the counter ran in the bootloader before the stamp.
- G6b as built: as section 5; derive-g6-ring.py reproduces the 41 words from the pinned files; the 17 register writes are outside all 47 protect ranges.

## 14. G6b result, the clock, and G6c as built (2026-11-27)
**G6b PASS on hardware** (g6b-2, logs/m5-gpu-g6b): g6a words ok; 2D fill 16384 inside / 49152 outside, 0 bad, fence 6; power-down; verdicts 1.
**RTC: the counter has never been read.** The log says verdict -152: two entries of the arbiter table match peripheral 0x061, and the code refused
(0 stores, raw 0). So section 13's -158 did not happen, and neither the "restarts at power-on" nor the "keeps running" claim has been tested by us.
Now: read through the first match, the second only after an SPMI error.
**Kernel uptime cannot serve as "time since boot":** it counts from power-on (first kernel line 31-106 s across logs). XNU start to our thread is
steady (3.5 s). So the stamp already includes the delay: boot-stamped.py writes start + --boot-delay (default 15 s, an estimate) and the kernel sets
exactly that. Calibrate from the screen's "UTC HH-MM-SS SET" against the PC, or from the logged counter and Android's offset.
**G6c as built:** section 6 with hold 10 s; the hold follows the power-down directly, and this file logs and draws nothing from the write pointer to the
end of the hold. Console not 1220x2712/4880/page aligned -> nothing mapped. After the hold the band is read once more (informative).

## 15. G6c on hardware (2026-11-27, g6c-2, logs/m5-gpu-g6c): frame seen, read-back check FAILED (verdict -144)
- **Owner saw** the white panel with the red, green and blue squares, and the clock was set.
- **Log:** uptime 418 s, 0 write errors. Fence 7, rptr 330, no fault, slumber ok, the 4 sample pixels correct; g5f/g6a/g6b verdict 1.
  **`g6c pixels bad=21858 first=0,856 value=00ffffff`**, `g6c FAILED ... code=-144`. 681657 pixels differed after the 10 s hold.
- Section 6's PASS needs 0 wrong pixels, so G6c is **not** a pass. This build draws no `G6C .. CODE` screen line (only G6A and G6B do).
- **Likely cause (inference, not proved):** the verbose console wrote into the mapped band: other threads printed between the draw's write pointer
  and the read-back, and 00ffffff is not a colour the stage writes.
- Clock: set to the stamp 1795792072 (15:07:52 UTC), counter 87092.
- 3 crash reports: AegirPoster (assert building a Metal pipeline), KaleidoscopePoster twice (SIGSEGV at 0).

**G6c milestone record note (owner, 2026-11-28):** "shapes visible, read-back -144 (console overlap)". It goes into MILESTONE.md of milestone/g6-first-frame.

## 16. G6d (owner decision 1, 2026-11-28): G6c with the boot console quiet
- `amethyst-gpu-quiet=1` with the same `sheng-gpu-power=22` (not a new mode 23 as PLAN-gpu-G7.md first had it): no new device store; absent = G6c.
- From just before the band is zeroed until after the 10 s hold's second look, XNU's `disableConsoleOutput` is 1, then put back to what it was.
  All video console writers test it, userspace's included (serial_console.c, bsd/dev/arm/km.c). The message log is unaffected.
- After the hold: "G6D OK CODE 1" (or "G6D FAIL CODE n") and "CONSOLE WAS QUIET" at row 320 for 3 s, then the console returns. Log lines keep the g6c names.
- A panic inside that window (about 11 s) might not appear on the screen.
- PASS: as section 14, with `g6c pixels bad=0`, 0 pixels differing after the hold, `g6c verdict=1`. Then tag milestone/g6-first-frame and push progress.
- One logged image only (owner): boot-m5-g6d-2.img.

## 17. G6d on hardware (2026-11-28, g6d-2, logs/m5-gpu-g6d): PASS. First clean visible GPU frame
`g6c pixels bad=0`, samples ffffffff ffff0000 ff00ff00 ff0000ff, fence 7, rptr 330, no fault, **0 pixels differing after the 10 s hold**,
g5f/g6a/g6b/g6c verdict 1, GX powered down, no panic. Console restored (0). Uptime 117 s, 0 write errors.
The read-back with the console quiet confirms what G6c's 21858 pixels were. Clock: stamp 1795834328 (delay 25 s), counter 129338 at the set;
the Android offset (1795704989) + counter = 1795834327, 1 s apart.
