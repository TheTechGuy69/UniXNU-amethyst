# Plan: GPU stage G7 (Metal add-on) and optimizations. 2026-11-28. APPROVED by the owner 2026-11-28 (section 6); only G7a is being built

Starting point: G6d PASS, the first clean visible GPU frame (PLAN-gpu-G6.md section 17). G6c read back -144 (console overlap).
The numbering here replaces PLAN-gpu.md's table for G6-G8.

## 0. Order (one change per boot; the next is built only after the log is read)
| Stage | Content | Boot args | New risk |
|---|---|---|---|
| **G7a** | logging levels (section 2) and the offset-clock fallback (section 5); GPU work as G6d | `amethyst-gpu-log`, `amethyst-rtc-offset` | less detail if a boot dies; wrong clock |
| **G7b** | GPU clock 264 -> 510 MHz (section 3) | `amethyst-gpu-level=3` | heat, no throttling |
| **G7c** | GPU clock 510 -> 763 MHz; stop there | `amethyst-gpu-level=6` | heat |
| **G7d** | GX stays on, NativeAdreno user client; the SMMU replaces the per-write guards (section 1) | `amethyst-gpu-guards=1` restores the old guards | GPU powered the whole boot |
| G7e | accelerator for Metal discovery, no add-on | | userspace may open the GPU |
| G7f | the Metal add-on and its hashes in the trust cache | | **trust-cache change** |
| later | clock gating (section 4), its own boot, off by default | `amethyst-gpu-cgc=1` | new register writes |
PLAN-gpu.md's old G6-G8 table is replaced by this one. Upstream's `sheng-gpu-power=19` means "accelerator"; here 19 is the G5f zap stage.
G7a-G7c keep `sheng-gpu-power=22` and every per-write guard.

## 1. The Metal add-on
**Have (PLAN-gpu.md section 1):** asteroids-metal.addon 2d9c3790.., owner-trust.bundle 9f3e6ef7.., built from unixnu bd4766ae with
adreno740 26c1da7. drivers/Adreno740 is at 26c1da7 today, so no rebuild is needed while that holds. (correction 2026-11-28, PLAN-gpu-G7e.md section 2: that is the drivers/Adreno740 checkout; the GPU archive has always compiled NativeAdreno **5e2b23e** from .scratch/gpu-src, two commits before 26c1da7. G7e-0 moves the archive to 26c1da7.) Never commit or upload either file.

**Gap (the large item):** upstream publishes the GPU through its own probe (GpuPowerProbe.cpp, modes 17-19). Our stages are a separate
chain with a closed list for every store, and they end with a power-down. A user client submits arbitrary work, so per-store lists cannot
continue: **the limit becomes the SMMU (the GPU reaches only mapped pages)** plus the driver's own checks.
- G7a work: run our proven chain to the end of G5f, then hand the live GMU, ring, context and SMMU state to NativeAdreno, or rewrite
  the hand-over so NativeAdreno adopts them. Which of the two is possible is **not yet known**: needs a host-only code study first.
- **Guards (owner decision 1): in G7d only** the SMMU replaces the per-write guards. The old guard code stays, behind `amethyst-gpu-guards=1`.
  How a guarded run and a user client coexist is part of the G7d host study; every stage before G7d is unchanged.
- `sheng-gpu-irq=0` (polling), as upstream.
- Keep from upstream: the sandbox grant must name backboardd; the seed keeps the three CAEnable*Compression keys false.
- No hang recovery exists on a8xx: a hang means reboot.
- `amethyst-rt-normal` stays 1; =2 must not be used once the GPU reads IOSurfaces.

**G7f packaging and trust cache (owner decision 2): add only the Metal add-on's hashes, and log them.** Before packing, a host check compares
owner-trust.bundle (9f3e6ef7) with the original static bundle (7416ca4f): the difference must be exactly the add-on's CDHashes, nothing removed or
changed, or no image is built. The added hashes are listed in the build log and report and logged at boot.
Add-on mount patch and ADT node: scripts/log/adt-add-gpuaddon.py, pack-log.py `--gpu-addon`, `--owner-trust`. Images stay local.
Display stays the CPU copy. The GPU presenter and 120 Hz (`sheng-fb-gpu`, `sheng-vsync=120`) are G8.

**PASS:** user client opens; backboardd composites on the GPU; no SMMU fault; picture correct (owner); crash list compared with G6c's
three poster crashes (AegirPoster failed in Metal; whether Kaleidoscope's crash is GPU-related is unproved).
**Known upstream limits:** some clients report Vulkan -3; occasional stalls recovered by a kick.

## 2. Lighter logging
Today the -2 images log and flush around GPU accesses and draw screen text, with GX held. G5d took 13.75 s that way.
- New `amethyst-gpu-log`: 0 = verdict lines only; 1 (default) = one line per step, flush at step ends, and always before each SMC and
  the first GX access; 2 = today's per-access behaviour, for debugging a hang.
- No screen text while the GPU owns console rows.
- Review for removal once stable: amethyst-exc-mem, amethyst-exc-log, amethyst-corpses=30, msgbuf size, `-v` verbose console.
- Measure first: time from the first GPU-CX line to the verdict, before and after.

## 3. Higher GPU clock
Levels read from this ROM (G4a), kHz: 264000, 362000, 510000, 644000, 688000, 763000, 895000, 960000, 1050000 (levels 1-9).
Today: fixed level 1 (264 MHz), bandwidth index 1, hard-coded in the guard.
- One step per boot (owner decision 3): G7b level 3 (510 MHz), G7c level 6 (763 MHz, bandwidth index 5; upstream ran it on this phone, V41, old ROM). **Stop at 763.**
- `amethyst-gpu-level` selects from a closed table of {perf, bandwidth, vote word}; each entry checked against the command DB at boot.
  Level 3's bandwidth index must be derived from upstream's ShengGmuPerfVote before building.
- Nothing above level 6.
- Later: upstream's frequency governor (idle 264, floor 510, ceiling 763, touch boost) once NativeAdreno owns the GPU.

## 4. Clock gating
Not applied today (hw_init writes only CGC_P2S_CNTL = 0x40). Gen8 has no table to swap (drivers/Adreno740/GEN8.md): RBBM_CLOCK_CNTL_GLOBAL,
CGC_GLOBAL_LOAD_CMD, CGC_P2S_TRIG_CMD, poll CGC_P2S_STATUS TXDONE (bounded), plus the GMU's CGC mode/delay/hysteresis (0x23b09-0x23b0b).
- Host first: derive the exact A810 values from the pinned Linux source (734bef5) and diff against upstream, as for the 203 hw_init writes.
  The values are **not collected yet**.
- `amethyst-gpu-cgc=1`, off by default; its own boot; poll timeout = stop and clean power-down.

## 5. Offset-clock fallback
Today the clock is set only from the stamp (boot-stamped.py); a plain `fastboot boot` leaves it unset.
- The RTC counter persists: Android read 80578 at 1795785567; our G6c boot read 87092 about 6515 s later. Offset about **1795704989**.
- `amethyst-rtc-offset=<n>`: used only when the stamp is the 0000000000 placeholder. wall = offset + counter.
- Refuse if the counter is below the value at calibration (a restarted counter would still give a plausible date), or the result is
  outside 2026-2035. Log which source set the clock.
- The offset is stale after a battery drain or if Android resets its time base; the stamp stays the primary source.
- Also: boot-stamped.py `--boot-delay` default 15 -> 25 (the stamped clock ran about 10 s slow; one sample).

## 6. Owner decisions (2026-11-28)
0. G6d first: done, PASS.
1. The SMMU replaces the per-write guards in G7d only; the old guards stay behind `amethyst-gpu-guards=1`.
2. Trust cache: add only the Metal add-on's hashes, and log them.
3. GPU clock 264 -> 510 (G7b) -> 763 (G7c), stop at 763, one step per boot.
4. Order: G7a = logging levels and the offset-clock fallback first.

## 7. G7a as built (2026-11-28)
**Logging, `amethyst-gpu-log`** (absent = 1; above 2 = 2). The level changes lines and flushes only: the host chain shows one hash of all device
writes and SMCs at 0, 1, 2, absent and an unknown value. Screen text is the same at every level (it is outside the frame's rows).
- 2: as every earlier stage (366 lines, 49 flushes in the host model).
- 1: a line per step; no per-store dumps, register-by-register survey or table rows; the command processor logs and flushes its first store and each
  submission only; the power-up list flushes once. Added: one flush before GX is first requested (171 lines, 36 flushes).
- 0: verdicts, failures, refusals, skips and the TrustZone call lines (33 lines, 36 flushes).
**Timing change:** below level 2 the command processor's stores come without a flush between them; they have not run that close together on hardware.
**Offset clock, `amethyst-rtc-offset`:** only when amethyst-epoch is 0 (a plain `fastboot boot`) and the RTC read passed. wall = offset + counter.
Refused: counter below 80578 (-158), result outside 2026-2035 (-157), failed read (-159). Screen: "UTC HH-MM-SS BY OFFSET"; stamped: "SET".
Offset in the image: 1795704989 (within 1 s of the stamped clock in G6d). boot-stamped.py's --boot-delay default is now 25.
**Boot arguments:** the command line is limited to 1000 bytes. The image omits amethyst-gpu-log (1 is the default) and drops amethyst-exc-mem=1
(print-only fault detail, section 2 "review for removal"): 986 bytes. G7b's argument needs 21 more, so another may have to go then.

## 8. G7a on hardware (2026-11-28, logs/m5-gpu-g7a): PASS
Unstamped boot: log level 1; RTC counter 131049, "calendar 28 -> 1795836038 (offset 1795704989 + counter 131049)", clock=2; the owner saw
"UTC 03-20-38 BY OFFSET", matching real UTC, and the frame; booted to home.
171 GPU-CX lines (G6d 365), 36 log flushes (49), no per-store lines; GPU stage cx init -> verdict 18.6 s (G6d 20.5 s, both with the 13 s hold and screen).
g6c pixels bad=0, 0 differing after the hold, g5f/g6a/g6b/g6c verdict 1, no panic, uptime 129 s, 0 write errors.

## 9. G7b plan: GPU 510 MHz (level 3). APPROVED by the owner 2026-11-28 with option (a)
**What changes: one HFI message.** GX_BW_PERF_VOTE (id 30) carries {ack 1, perf, bandwidth}. The GMU then sets the GX voltage and clock itself;
the host writes no GPU clock register. The performance and bandwidth tables already sent to the GMU hold every level and are unchanged.

| `amethyst-gpu-level` | MHz | ARC level | perf-table vote | MX dependency | bandwidth index / kB/s | bandwidth row words |
|---|---|---|---|---|---|---|
| 1 (absent) | 264 | 56 | 00380201 | 0fffc2ff | 1 / 2136718 | 60fe43f9 629b8a6e 60000004 |
| 3 | 510 | 128 | 00800403 | 0fffc4ff | 2 / 3972656 | 61d8c763 64d95365 60000004 |
Sources: G4a's log rows, ShengGmuVotesSource.h (bin table), AmethystGpuG4fBwTable.h (the table this phone's firmware acknowledged).
Bandwidth index by upstream's rule (ShengGmuPerfVote): the table row whose kB/s equals the level's; the same rule gives 5 for level 6 (V41).

**As built it would:**
- A closed table of those two rows. Any other value (6 included, until G7c) is refused: nothing written, the GPU stage does not run.
- The guard compares the queued vote with the selected row; the "level is the expected one" check compares kHz, vote word and bandwidth words.
- Log: "g4f level 3: 510000 kHz vote=00800403 ...", "g4f vote perf=3 bw=2 ... status=0". Screen: the final line names the level.
- Host: chain at levels absent/1/3/6/9 (same device accesses at 1 and 3 apart from the vote payload), guard refusals, mutants.

**Proof the clock moved:** none direct (a frequency read would need new performance-counter writes). Indirect: the vote is acknowledged, and the
G6c draw's fence wait was 16 polls at 264 MHz in both G6d and G7a; it should drop. Bandwidth rises too, so this is not a frequency measurement.

**Risk:** a higher GX voltage and clock with nothing that throttles for temperature. GX is on for about 3 s of the boot, then powered down.
V41 ran 763 MHz on this phone (old ROM). 510 has not run on this ROM. A failed vote gives -36/-45/-46 and the clean stop.

**Boot argument room (owner: option a):** the line is 986 of 1000 bytes; `amethyst-gpu-level=3` adds 21.
- (a, chosen) make the quiet console the default in this build and drop `amethyst-gpu-quiet=1` (21 bytes); `=0` would turn it off.
- (b, not chosen) drop `amethyst-exc-log=1` (19 bytes: 988): loses the app-exception lines that will be useful for the Metal stages.

**Image:** one logged image, boot-m5-g7b-2.img; stamped or unstamped. **PASS:** as G7a plus perf=3 bw=2 status 0. Then G7c (763), its own boot.

## 10. G7b as built (2026-11-28): built and proved, NOT booted
As section 9 with option (a). Absent amethyst-gpu-level = 1; 3 = 510 MHz; any other value: "refused", verdict -20, no GPU stage runs. The quiet
console is on unless amethyst-gpu-quiet=0. Screen after the frame: "G6D OK CODE 1" / "GPU 510 MHZ QUIET". Image args vs G7a: -quiet=1 +level=3.

## 11. G7b on hardware (2026-11-28, logs/m5-gpu-g7b): PASS
Owner: "G6D OK CODE 1", "GPU 510 MHZ QUIET", "UTC 03-44-35 BY OFFSET", counter 132486, reached home, phone not warm.
Log: g4f level 3 510000 kHz (row 2), vote perf=3 bw=2 status=0; g6c pixels bad=0, 0 differing after the hold; g5f/g6a/g6b/g6c verdict 1;
power-down; no panic; uptime 127 s, 0 write errors. G6c fence wait 7 polls (16 at 264 MHz, G6d and G7a): indirect evidence, bandwidth rose too.

## 12. G7c plan: GPU 763 MHz (level 6), the last clock step (owner: "go", 2026-11-28)
G7b's mechanism with one more table row; the vote message is the only difference.
| `amethyst-gpu-level` | MHz | ARC level | perf-table vote | MX dependency | bandwidth index / kB/s | bandwidth row words |
|---|---|---|---|---|---|---|
| 6 | 763 | 256 | 01000706 | 0fffc7ff | 5 / 6671875 | 631a4c69 6824e093 60000004 |
Accepted values become 1, 3, 6. Everything else is still refused (7, 8, 9 are never built: owner, stop at 763). Screen "GPU 763 MHZ QUIET".
Boot args: amethyst-gpu-level=3 -> 6 (986 bytes). One logged image, boot-m5-g7c-2.img.
**Risk:** the highest voltage and clock this boot has asked for on this ROM; upstream and V41 ran it on this phone (old ROM). No temperature
throttling; GX on about 3 s. G7b: phone not warm. A level that is not the boot's choice stays 264 MHz by default.
**PASS:** vote perf=6 bw=5 status 0; frame clean; verdicts 1; G6c fence wait expected below G7b's 7 polls (indirect).

## 13. G7c as built (2026-11-28): built and proved, NOT booted
As section 12. amethyst-gpu-level accepts 1, 3, 6; the image's args differ from G7b's in that one value.

## 14. G7c on hardware (2026-11-28, logs/m5-gpu-g7c): PASS. Clock steps done, ceiling 763 MHz
Owner: "UTC 04-22-09 BY OFFSET", counter 134740, frame drew, "G6D OK CODE 1", "GPU 763 MHZ QUIET", reached home, warm but not hot.
Log: g4f level 6 763000 kHz (row 5), vote perf=6 bw=5 status=0; g6c pixels bad=0, 0 differing after the hold; g5f/g6a/g6b/g6c verdict 1; power-down.
G6c fence wait 5 polls (264 MHz: 16, 510 MHz: 7): indirect evidence. No temperature is read or logged by this port.
The log ends with the owner-side power-off at 245 s ("Powerdown UI", fromUserPowerDown): the halt does not power the phone off; launchd then exits
with signal 10. The pre-reboot flush wrote the log (header state 5, no crash export), unrelated to the GPU (powered down at 81 s).

## 15. RTC offset re-learnable (2026-11-28): code and host tools, in no image yet
The PMIC RTC counter restarted (owner: 7366 after the hung iOS shutdown and a forced reboot), so G7a's compiled floor (80578) refused it (-158).
Nothing on the phone persists that our kernel may write, so learning goes through the host:
- Kernel (AmethystRtc): `amethyst-rtc-offset=OOOOOOOOOO-FFFFFFFFFF` (offset and floor; exactly 21 characters). counter < floor: -158 with
  "the RTC restarted" line; all zeros: "no offset learned yet", clock not set; any other shape: -160. A stamped boot with a good read logs
  "AMETHYST RTC: learn amethyst-rtc-offset=<stamp - counter>-<counter>". check-rtc: 38 cases, 23 mutants.
- `scripts/log/rtc-learn.py LOG [--save]`: from a stamped boot's log (the learn line, or the older epoch/counter lines) to ~/unixnu/rtc-offset.txt.
  From G6d's stamped log it gives 1795704990-0000129338 (G7a's hand value was 1795704989).
- `boot-stamped.py IMAGE --offset`: fills the image's `amethyst-rtc-offset=0000000000-0000000000` placeholder in a copy and boots it unstamped.
- **Needs a rebuilt image:** the next image's BASE carries the zero placeholder instead of `=1795704989` (+11 bytes: 998 of 1000 with G7d-1's args).
  Until then: boot stamped (boot-stamped.py, delay 25), which is also the boot that learns.
