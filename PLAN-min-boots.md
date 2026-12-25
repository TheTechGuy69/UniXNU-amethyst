# Fewest boots: the real Safari hang (gr2) and the next stages

Base: `base-hb1-w6` (2454d08). Written 2026-12-25. **Boot 1's code is written and tested on the PC; no image is built.**
Marks: **PROVEN** = read in a log or in code. **LIKELY** = best reading of it. **GUESS** = not shown yet.
Short names: Ring / Submit / Publish = `drivers/Adreno740/NativeAdreno{Ring,Submit,Publish}.cpp`, Probe = `scripts/log/AmethystGpuCxProbe.cpp`,
Display = `drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp`. `t` = the log's GPU test clock.

## 1. Result

- The A9 hang is real. The cause cannot be settled from the logs we have: the stuck job's commands were overwritten. The next boot must capture them.
- **4 boots if no hang appears, 5 if one is captured and fixed.** One at a time it would be 8. A failed try adds one.
- Boot 1 has one real behaviour change (f0). Everything about the hang is log only, and it rides along in every later image.

## 2. The A9 hang

### What is certain
| Fact | Proof |
|---|---|
| Completed fence stayed 4544 from t=239 s to the last check at t=261 s; 4545 never finished | A9 msgbuf:3338-3410, 3697 |
| The GPU's own hang detector fired (interrupt status bit 23). No other boot with these rows shows it | A9 msgbuf:3707 (`int0 00900000`), 43 log folders compared |
| Not a missed doorbell: the write pointer arrived; the read pointer stopped 31 words before the end, the size of our closing fence block | A9 msgbuf:3710; Ring `emitFramedFence` |
| Not the clock raise or climb: `raise 0 climb 0`, 763 MHz | A9 msgbuf:3496 |
| No sign of heat (55.6 C) or low memory (1.9 GiB free) | A9 msgbuf:3496, 3706 |
| The frozen screen was a consequence: the display waited 987 ms for its turn | A9 msgbuf:3340 |

The job's owner is WebKit's graphics process (LIKELY: it held the GPU's turn; the log cuts the name to `com.appl`).

### Ranked causes
| # | Cause | Level | For | Would be disproved by |
|---|---|---|---|---|
| 1 | The command processor waits forever inside WebKit's job, or at the very start of our fence block | LIKELY | Only the command processor is busy (`rbbm 00880005`); shader and geometry units idle | The captured command is not a wait |
| 1a | ... for a value the GPU should have written itself | GUESS | Turnip uses such waits | The address is ordinary memory |
| 1b | ... on memory that is stale, or was freed and reused. A job only keeps its command buffers alive (Submit:289-296) | GUESS | No fault was logged | Buffer still live, and CPU and RAM show the same value |
| 1c | ... the two GPU threads wait for each other | GUESS, weak | Our fence block has such a wait | Second thread idle |
| 2 | State left over after switching between apps | UNLIKELY | All apps share one ring | No recent switch before the hang |
| 3 | Shader, tiling or GPU start-up settings | UNLIKELY | - | Those units busy in the capture |

The same status word also appears in GR-1b after its injected wait, but once and without a fence number. It supports cause 1; it does not prove it.

### Two suspects that did not cause it
- **A7xx registers (Ring:142, :399, :417): wrong, but not the cause.** They blinded the diagnosis.
- **The display queue race (Display:254, :525): a real bug, but not a GPU hang.** It is f0.

### Wrong registers
Checked against current Linux (`a6xx.xml`, A8XX entries; `a8xx_gpu.c`).

| Purpose | We read | Right on A810 |
|---|---|---|
| GPU busy | 0x210 | 0x012 |
| Interrupt status | 0x201 | 0x06a |
| Stopped on a memory fault | 0x213 bit 24 | 0x01e bit 0 |
| Command buffer 1: address / words left | 0x928 / 0x92a | 0x900 / 0x902 |
| Command buffer 2: address | 0x92b | 0x904 |
| Choose GPU thread | - | 0x81c |
| Command processor debug: address / data | 0x910 / 0x911 | 0x8f8 / 0x8f9 |

Effect today: `progressState` (Ring:417) never changes, so with recovery on, any job longer than about 2 s counts as hung and its app loses the GPU.
Linux does not test progress on A8xx at all (`a8xx_progress` always returns true).

## 3. gr2

### Part A: capture (log only, in every image from now on)
Hook: `native_adreno_hang_restart` (Publish), after "still stuck?" and **before `endFault`, which clears the fault status**. Once per hang.

1. Fence, process id, full name, job age, the app that ran before it.
2. Every command buffer of the job: address, size, and the words around the stopping point, with the command named.
3. If it is a wait: address, wanted value, value seen by the CPU and in RAM, the owning buffer, and whether it is still live.
4. The right registers for both GPU threads, read twice 1 ms apart. Fault status, clock, bandwidth, temperature, free memory.
5. All unfinished jobs with their owner.
6. (Dropped: a copy at the 50 ms stall is not needed. The driver keeps a job's words and command buffers until the job is released.)
7. Per minute: jobs per process (needed for section 6).
8. Maps, frees and unmaps of buffers and surfaces around the job (last 512), and what each means for it: unmapped too early, memory given to another buffer, address used again.
   Not visible: new content drawn into the same surface, re-use inside one buffer, which other buffers a job reads.
9. **Healthy sample:** the same capture once on a normal running job. It shows whether the new registers work even if nothing hangs.

Reading the command position needs small writes to 0x81c and 0x8f8. They get a guard that allows only those two, puts 0x81c back to 0, and an off switch.

### Part B: behaviour
| Change | When | Why |
|---|---|---|
| New hang rule: no completion AND (detector fired OR position unmoved), with an upper time limit | Boot 1 as a shadow: it only logs what it would have decided. Active from the fix boot | It relies on registers no boot has confirmed yet |
| Killed job stays counted: `++submissions` at Submit:397, but the guilty job is released without `++completed`; the row compares the two (Probe:2584) | Boot 1 | Counting only: a `killed` counter in the row |
| Fix for the hang itself | After a capture | Not before we know the command |

## 4. What the PC can prove
| Stage | On the PC | Only on the phone |
|---|---|---|
| gr2 | Hang rule, counters, write guard, decoding, replay of the A9 and GR-1b numbers | Do the new registers read correctly; a real capture |
| f0 | The race: late frame, then GPU frame, then timer tick, must give no CPU copy and one retirement | Is the text clean |
| f0-816 | Nearly all: the rule plus replay of old logs with -816 | That it stays quiet |
| ap1 | Its 13 checks on our tree; whether the OS image has the folder and Weather.app | Apps open, no resprings |
| sp1 | Fence logic per surface | Dropped frames |
| sp2 | State machine and temperature replay | Heat, speed, stability |
| q0-args | The exact final argument text | One start, only if we ever need it |

**f0:** `fenceTick` clears `transferred` even while the GPU still draws a frame (Display:254); `kickOnce` checks `transferred` but not `gpuRequest` (:525),
so the CPU copies the same frame too. PROVEN in code. "Retirement refused, check 3" rows fit it and appear in A9, GR-1b, hb1, w6-fast and g8d2.
Whether this makes the garbled letters is a GUESS. Fix: also check `gpuRequest`, plus the ready `retire-fix`.

**f0-816:** the rule arms on refused frames too (`framesSeen`, NativeGOPPresenter.cpp). Now it arms on the first finished frame.
This explains -816 before the first finished frame: g8d2 and GR-1b only. Corrected 2026-12-25 by the log replay: g8d3 and g8d4 had 3 finished frames
before their first alarm, so those stay, like g8b3b, g8b4, g8d, A2 and A3.

### Boot 1's switches (added to `amethyst-webkit-lc`)
| Bit | What | Log row | Codes |
|---|---|---|---|
| 8388608 | f0 | `[f0]` | -877 |
| 134217728 | A refused retirement lets the queue go on | `[f0r]` | none |
| 16777216 | f0-816 | `[f816]` | -816 (as before) |
| 33554432 | Killed job counted | `[gr2k]` | -879 |
| 67108864 | Capture and healthy sample | `[gr2]` | -874, -875, -876 |
| 268435456 | New hang rule, log only | `[gr2s]` | -878 |

All six: 1832951 + 528482304 = **530315255**. Without them the same image behaves as before. PC tests: `scripts/log/check-boot1.py`.
A hang-free boot is no proof of a fix: f0 may change the timing.

## 5. Boot table
Codes: next free is -881 (ERROR-CODES.md). The numbers below are reserved only when built, in this order.

| Boot | Image | Changes and switches | Pass | Fail codes | What we learn |
|---|---|---|---|---|---|
| 1 | gr2 | Capture (own switch); shadow hang rule; killed counter; **f0 (own switch)**; f0-816 (own switch, old rule still logged) | Healthy sample correct; 0 CPU copies of a GPU frame; no false -816 | -874 capture missing, -875 healthy sample wrong, -876 thread choice not put back, -877 same frame copied twice, -878 healthy job called hung (shadow), -879 counts do not add up | **Pass:** registers proven, race gone. **Hang:** the stuck command. **No hang:** registers proven and more clean Safari work counted. **Text still garbled:** the race is not the cause, look at letter upload |
| 1b | gr2b | Buffer reader set by our own start-up, longer list; **8 channels (own switch)**; **presenter rule (own switch)**; new rows | Everything of boot 1, plus: reader set, touch alive, presenter on at the end | -880 a mapped buffer of the hung job could not be read | **Hang:** the stuck command. **Letters and logo right:** the tile setting was the cause; still wrong: it was not |
| 2 (only after a capture) | gr2-fix | Targeted fix (own switch); new hang rule active (own switch) | The captured situation occurs and passes; no healthy app loses the GPU | -878, -879 | **Fail:** the same capture shows whether it is the same command |
| 3 | ap1 + app tour | Missing apps (`owner-staged-apps=0` turns it off) | Row stage=5, Clock opens, 0 resprings in 5 min | 4 new codes for stage 1-4 | Which apps work; more apps on the GPU also test the hang |
| 4 | sp1 | Fence per surface (own switch) | Fewer skipped frames than boot 1, same script | New code when built | Whether waiting for other apps' work causes the drops |
| 5 | sp2 | Clocks (own switch) | No hang, no heat stop, faster than boot 4 | New code when built | Whether the speed is worth the heat |

Every image also carries the capture, so a hang in boot 3, 4 or 5 is not wasted: it leads to boot 2.

### Why these share, and others do not
| Pair | Share | Reason |
|---|---|---|
| Capture + anything | Yes | Log only |
| f0 + gr2 capture | Yes | Different parts. f0 is judged only on rows before a hang, gr2 only on GPU rows |
| f0-816 + anything | Yes | Changes a verdict, not the phone |
| Hang fix + ap1 | No | A respring loop from ap1 would end the Safari test early and hide the result |
| f0 + sp1 | No | Same code |
| ap1 + sp1 | No | New apps change the frame numbers |
| sp1 + sp2 | No | Both change the frame numbers |
| sp2 + hang fix | No | Clocks change the hang conditions; recovery images also block the raise (Probe:3469) |

sp2 waits until the hang is fixed, or until section 6 is reached.

## 6. How much clean running counts as proof
Count **GPU jobs from Safari's graphics process**, not boots or minutes.

| Boot | Safari GPU jobs | Real hang |
|---|---|---|
| w6-fast | 1,256 | No |
| A9 | 127 | **Yes** |
| GR-1b | 81 | No (only the injected one) |
| A2 | 42 | No |
| A8, A7, hb1 | 8, 5, 2 | No |
| **gr2** (to t=900 s) | 7,083 (200 + 1,949 + 4,934, three processes) | **Yes, 2** (after 200 and 1,949 jobs of their process) |

- With gr2: 3 real hangs in about 8,600 jobs. The lines below were written before gr2.
- Together about 1 hang in 1,500 jobs. One event makes this a very rough number, and the pages were different.
- If that rate were right, **4,500 clean jobs** (three times as many) would give about 95% confidence. At w6-fast's pace that is about 13 minutes of Safari.
- So: **two clean boots with at least 4,500 Safari jobs each**. Two, because one boot could simply have missed the page or the timing.
- That is good evidence, not proof. Proof is a captured command, a fix for it, and the same situation passing. hb1 proves nothing about this hang.

## 7. Owner script, the same for every boot
Start the clock when the home screen appears. Write down only what differs. Do not catch up if something is late.

| Minute | Action |
|---|---|
| 0-1 | Hands off |
| 1-6 | Safari, google.com: type one word slowly, letter by letter, so the suggestions change; clear it. 10 times, 30 s each |
| 6-10 | Text, en.wikipedia.org/wiki/IPad: 1 min still, 3 min slow scrolling. Letters missing inside words? Scroll away and back: the same letters missing, or not? |
| 10-14 | Pictures, commons.wikimedia.org/wiki/Cat: scroll. **From 11:00 to 13:00 never stop scrolling: the healthy sample is taken at about 12:00** |
| 14-15 | Home and back to Safari, 5 times |
| 15-20 | WebGL, always last, webglsamples.org/aquarium/aquarium.html: leave it moving, touch once a minute |
| 20-21 | Hands off, then restart to the bootloader and pull the log |

If the screen freezes: note the minute and the last letter typed, wait 60 s for the capture and recovery, then restart.
A stage's own check (boot 3: the app tour) comes after minute 20, before the restart.

### gr2b's order (owner, 2026-12-25)
t = GPU seconds; the home screen is at about t=70. The healthy sample stays at t=780 (minute 12).

| Minute | Action |
|---|---|
| 0-1 | Hands off |
| 1-2 | Join Wi-Fi in Settings |
| 2 to the hang, at most minute 8 | google.com: type one word slowly, letter by letter, clear it, again. Note the minute and the last letter if the page goes dark. Wait 60 s, swipe Safari away, open it again |
| then to 11 | Letters: en.wikipedia.org/wiki/IPad. Logo: the page where it was shifted. Same places wrong as last time, or right? |
| 11-13 | commons.wikimedia.org/wiki/Cat, **never stop scrolling**: the sample |
| 13-21 | WebGL aquarium, 2 minutes each: 1, 500, 1000, 5000 fish. Write down the FPS of each |
| 21-22 | Hands off, then restart to the bootloader and pull the log |

No hang by minute 8: go on. The fish pages can hang too.
Stop at minute 22: at gr2's pace the stored log (4 MiB) is full at about minute 26, then the oldest rows go.
The first openings are slower once: the 8-channel setting makes Turnip build its shader cache anew. The fallback has gr2's setting.

## 8. Boots before and after
| | Boots |
|---|---|
| One stage each: gr2 capture, gr2 fix, f0, f0-816, ap1, sp1, sp2, q0-args | 8 |
| Merged, hang captured | 5 |
| Merged, no hang seen | 4 |

q0-args gets no boot yet. Corrected 2026-12-25: the command line is 998 bytes, not 966 (the tool counted `$WIFI_LC` as 8 characters instead of 40). Boot 1 makes it exactly 1000, the limit: **0 bytes free: q0-args goes into the next image, before any new argument or longer number (section 11).** Failed tries are not included.
The two clean boots of section 6 are boots from this table, not extra ones.

## 9. What I corrected in the agents' work
| Claim | Correction |
|---|---|
| Evidence: the registers cannot tell a hang from normal running | The interrupt status can: bit 23 is set only in A9 |
| Evidence: exposure in seconds and GPU calls | Most calls are waits. GPU jobs are the better count, and they show hb1 had only 2 |
| Plan: new codes -868 to -873 | Already used. Next free is -874 |
| Plan: a switch for `idle()` | Dropped. It only runs right after a GPU reset (Probe:3048, :3056), not for normal jobs. It gets the right registers with gr2-fix |
| Plan: new hang rule active in the first image | Shadow first. If the new registers read wrong, an active rule could miss a real hang |
| Plan: GR-1b's injected wait "gives the same picture" | Weaker: one row, no fence number |
| Plan: GMEM or tiling next (`sysmem` test) | Only if the capture points there. Not in the boot list |

Not checked by me: the Turnip source lines behind cause 1a, and the letter-upload idea (`macrotile_mode`).

## 10. Owner's answers (2026-12-25)
1. A9 froze on Google while typing a search, as the suggestions appeared. No other page was open. w6-fast did the same (then GitHub) without a freeze.
2. Pages: Wikipedia IPad, Commons Cat, WebGL aquarium last. All three answered from the PC on 2026-12-25 (not tried on the phone).
3. q0-args = boot arguments built into the kernel. Owner 2026-12-25: in the next image, before any new argument.
4. f0 and the capture share boot 1.

## 11. Before boot 1's image (owner's checks, 2026-12-25)
- **Command line:** 1000 bytes before and after the real `boot-stamped.py` (stamp and offset); only the clock value changes, the last argument is still there.
- **Selector registers (81c, 8f8):** never written by the 0.5 s hang check. Written once for one healthy job, first new job from t=780 s (minute 12); only after that for a
  job at least 0.5 s old, and at a hang. A row on storage before and after; the old value goes back and is read back. A sleeping selector is never written.
- **f0-816 on the old logs** (`check-f0-816-logs.py`): 2 of 13 alarms go away (g8d2 at 51 s, gr1b at 52 s: no finished frame yet). 11 stay.
- **The 11 that stay** (read only, no code): in all 11 the GPU was finished with its work. In the 7 with a thread dump iOS' main threads were in their normal idle wait.
  | Group | Alarms | Why |
  |---|---|---|
  | Real freeze, seen by the owner | g8b4 197 s | 25 s in Spotlight |
  | Probably a freeze for the user, not proven | g8b3b 379 s, g8d 829 s, A2 656 s | A long stop in the middle of use; A2: the owner forced a restart 38 s later. g8d and A2: iOS itself was idle, so the presses did nothing |
  | Probably an idle screen while pressing | g8d3 349 s and 520 s, g8d4 141 s and 400 s, A3 350 s | Screen lit, right after waking with the power button; 349, 141 and 350 s: iOS idle, the others have no dump |
  | Wrong rule | g8d3 458 s, g8d4 310 s | Screen dark (brightness 8). Since A4 the rule rests then, so today's images would not report them |
- **The driver tests of check 4:** the parts that never ran before found nothing in the driver. Every mismatch was an old expectation, changed on purpose by a later driver commit.
- **Fallback:** `boot-m5-gr2-nof0.img`, same kernel, 387708919 (f0 and f0r off). Only if the display breaks.

### q0-args: plan only, no code yet
Owner 2026-12-25: one image after gr2b.
Goal: room for new arguments. The line is full (1000 of 1000); XNU's own limit is 1024 with the end mark, so raising the loader's limit gives 23 bytes at most.
1. The image keeps only what must change per boot or per image on the line: `amethyst-epoch` or `amethyst-rtc-offset`, `amethyst-webkit-lc`, `-v`, and what the loader reads itself.
2. All fixed arguments go into one table in the kernel, made at build time from the same BASE line.
3. `PE_parse_boot_argn` looks at the line first, then at the table: the line always wins, so one value can still be changed without a new kernel.
4. To check first in the code: who reads the line before that function works (loader, early start-up), and who reads the raw text instead (launchd, `kern.bootargs`). Those arguments stay on the line.
5. PC test: every argument of today's line gives the same value through the new way; unknown names give nothing; a name on both gives the line's value.
6. The log prints the number of arguments from each place, no values of private ones. Off switch: an empty table = today's behaviour.
Risk: an argument read too early is silently missing. So the first image moves only arguments that step 4 proved safe.

## 12. Result of boot 1 (gr2, 2026-12-25)
Log `m5-gr2`, numbers in brackets are lines of its `msgbuf.txt`. t = seconds of the GPU hold (home screen at about t=70). The owner stopped at minute 14 on purpose;
rows missing after t=900 are not a failure. Log and image are protected.

### Answers
1. **Dark Google = a real GPU hang, recovered** (proven). t=221 s, job 3044, `com.apple.WebKit.GPU` pid 327, 3.1 s old, hang-detector bit set, same place 1 ms later, no page
   fault (3317-3355). Recovery 216 ms, all steps 0 (3402-3426). No WebKit crash, no memory kill at that time.
   - Second hang at t=607 s: job 20738, pid 374, recovered in 216 ms (6095-6180). None after that up to t=900 s.
   - The commands were **not captured** (3363-3371, 6139-6147), see "Capture fault".
   - Frees: 0 unmapped too early, 0 given away, 0 re-used. Hang 1: 116 buffers freed 27 ms or more before the job and the list was too short, so not a full clearance. Hang 2: list complete.
   - A9 job 4545: same process, no fault, never finished; its status word `00880005` equals hang 1's. Hang 2 has `00ec0405`. A9 recorded no stopped place, so "same command" is open.
   - In both hangs the BV thread stands far behind BR (hang 1: word 5a against 122e; hang 2: BV in buffer 1, BR past it). In the healthy sample BV is ahead. Probable: BR and BV wait
     for each other or BV is stuck (cause 1c, was "weak"). One healthy sample is not enough for proof.
2. **Google stayed broken because WebKit kept the banned process** (proven). pid 327 lost its GPU device at t=221 s (3427, 3488) and lived until Safari was swiped away at t=332 s
   (4427). The same after hang 2: banned at t=608 s, gone at t=738 s (6892). Each new process (374, 482) started clean and sent thousands of jobs.
   The "memory limit" kills (4478, 6947) come at the moment Safari closes: iOS applies the 300 MB background limit to a process of about 555 MB. Not the cause of the dark page.
3. **Healthy sample: right** (proven). t=781 s, fence 27037, registers and debug words both inside that job's buffers, old value 0 put back, 29 writes. The app is not in the row.
   So the addresses and offsets of the captures can be trusted. What the two threads' distance means is not proven by one sample. The look took 26.7 ms (2.4 ms at a hang).
4. **-803 = screen frame 9067 of backboardd, lost behind hang 2** (proven, 6007-6024): WebKit's stuck job held the GPU for 1001 ms and backboardd waited 998 ms. Not connected to hang 1.
5. **The end: every frame went through the slow CPU copy** (proven). After three late frames the presenter switched itself off at t=739 s until reboot (6943):
   | Late frame | Why | Level |
   |---|---|---|
   | 9067, t=606 s | Hang 2. It counted because the frame is late after 1.0 s, but the forgiving window opens only when the hang is declared (2.5 s): `NativeGOPSwap.h:101,105-111` | proven |
   | 10771, t=735 s | 20 of backboardd's own jobs unfinished, over 1 s old; no hang, Safari not involved | cause unknown |
   | 10803, t=739 s | Closing WebKit's process frees all its buffers while holding the one driver lock (`NativeAdrenoPublish.cpp:640-645`); backboardd's last submit was 0.2 s after the kill; longest fence wait rose from 408 to 835 ms | probable |
   - backboardd was slowed, not starved: 1,023 and 839 jobs in the last two full minutes, longest GPU streak 426 ms, starved 0.
   - Touch: **not answered**. There is no periodic touch row. Power and volume buttons still arrived until the end.
6. **Tearing: not from f0 or f0r** (proven for f0r, probable for f0). f0r never acted (0 refused). f0 held back 57 early copies, 0 double frames. A nof0 boot is not worth it.
7. **WebGL ran entirely while the presenter was off**, so its numbers describe the fallback, not the GPU. 763 MHz all the time, no heat drop, max 65.1 C.
   28 ms + 0.0144 ms per fish fits 1 to 5000 fish; 10000 is slower than that line (250 ms, line says 172). WebKit sent about 31 jobs/s and was told "busy" 101,240 times
   in 186 s; the GPU changed owner for almost every job of backboardd. Probable: a large part of the fixed time is waiting for the turn. The split into waiting, copy, CPU and GPU is not logged.
8. **Logo and letters: probably one cause, a wrong tile setting.** We tell Turnip `macrotile_mode` 0 = 4 channels (`AmethystGpuCxProbe.cpp:2093-2094`, "not checked yet" in
   `GpuPowerBoard.h:1035`). Linux uses 8 channels from UBWC 3.1 on, and this chip has 4.0 (`qcom/ubwc.h`, `ubwc_config.c` milos). Turnip uses the value only when the **CPU** writes or reads a
   tiled texture; metal2vulkan does that for `replaceRegion` on shared textures (`texture/host_copy.rs`), and that code is in the add-on.
   - PC calculation with Mesa's formulas: half of all blocks land in the wrong place, moved by 16x8 pixels (colour) or 32x16 (letters). The first 64 or 128 pixels of the top rows stay right.
     That fits a logo with shifted pieces and words whose middle is wrong.
   - Not proven: that these two pictures take that path. Open question against it: normal Wikipedia text was fine.
   - Side note: today's Linux also leaves level 3 bank swizzling on for this chip (`ubwc.h`), we switch it off. Our GPU setup and Turnip agree with each other, so it should not garble.
   - Row pitch and unaligned uploads in Turnip's GPU path (`tu_clear_blit.cc:2940-3050`): read, nothing wrong found. Partial uploads in metal2vulkan: not checked line by line.

### Frames per minute
| t | gr2: shown | by CPU | periods missed | w6-fast: shown | periods missed |
|---|---|---|---|---|---|
| 120 | 160 | 3 | 24% | 506 | 51% |
| 180 | 679 | 1 | 56% | 519 | 56% |
| 240 | 687 | 1 | 54% | 652 | 49% |
| 300 | 660 | 1 | 43% | 842 | 38% |
| 360 | 815 | 8 | 52% | 600 | 37% |
| 420 | 1552 | 4 | 48% | (ended) | |
| 480 | 2100 | 28 | 17% | | |
| 540 | 813 | 21 | 24% | | |
| 600 | 1631 | 10 | 30% | | |
| 660 | 776 | 2 | 31% | | |
| 720 | 881 | 9 | 48% | | |
| 780 | 1137 | **1059** | 61% | | |
| 840 | 1023 | **1023** | 68% | | |
| 900 | 814 | **814** | 67% | | |

Up to t=720 s gr2 is in w6-fast's range (the pages differ). After that it is clearly worse, because of the CPU copy.

### Capture fault (ours, proven)
"NO BUFFER of this process there" is wrong: the job's buffers were mapped. Reading them failed, because the hook that reads RAM (`native_adreno_dram_read32`) is set only in
`GpuPowerProbe.cpp:1412`, start-up code of the other board that never runs here (0 of its rows in the log). The PC test sets its own hook (`test_capture.cpp:86`), so it passed.
The same gap explains the `deadbeef` words in A9's stall rows.

### The six switches
| Switch | Result |
|---|---|
| f0 | Worked: 57 early copies held back, 0 double frames. Did not fix the letters |
| f0r | Not tested: the case never came up |
| f0-816 | Not tested: neither rule fired. No false alarm |
| Killed count | Worked: 32,474 sent = 32,471 finished + 2 killed + 1 running |
| Capture + healthy sample | Partly: place, registers and frees worked twice, sample right; the commands are missing |
| New hang rule (log only) | Not tested: both slow jobs were real hangs, 0 looks because looks were blocked until the sample |

### What this boot could not tell
The stuck command; the app of the healthy sample; why frame 10771 was late; where WebGL's time goes; whether touch died.

## 13. gr2b: built 2026-12-25, not booted
Images: `boot-m5-gr2b.img` 8723c85e, fallback `boot-m5-gr2b-ch4.img` 561a9e3f (the same kernel, 2e12a1ed).
Against gr2 only these differ: the kernel, the argument line (number changed, `sheng-gpu-irq=0` gone) and the random start value every image gets. Add-on, trust list, loader and device tree are equal.
In the finished kernel Turnip's value is bit 29 of the number: 1 = 8 channels in gr2b, 0 = 4 channels in the fallback. After a real stamping only `amethyst-epoch` changed; 985 bytes.
Numbers: gr2b **2140927991**, fallback gr2b-ch4 **1604057079** (same kernel, only the 8 channels off). Bits: 536870912 = 8 channels, 1073741824 = presenter rule.
The number has one digit more and the line was full, so `sheng-gpu-irq=0` is gone. Line: 985 of 1000 bytes.
Proof that this changes nothing: the one reader is `irqAttach()` in `GpuPowerProbe.cpp:1614` (default 1 = attach the interrupt), the other board's start-up, which is not linked here.
gr2's finished kernel does not contain the text `sheng-gpu-irq` at all (control: `sheng-gpu-power` is in it), nor do the add-on and the trust bundle. gr2's log has no row of it.
The vendor copy of the same file (`vendor/asteroids-wifi/package`) is not built. So with or without the argument our board waits for fences by looking (polling).

### Buffer reader
- `g2Arm()` sets it with the capture switch. It reads only XNU's own RAM (on this phone 8bf87c000 + 200000000) in whole words.
- Test: `check-gpu-chain.py 22 live-gr2b` runs our real start-up code; the test sets nothing itself. Without the line in `g2Arm()` it fails as gr2 did.
- "Mapped but not readable" is its own message and -880. The list holds 4096 events instead of 512 and shows 8 rows per kind.
- The 4096 events are never printed: at most 48 rows. One capture is at most 215 rows, 38 KB (gr2's: 74 rows, 12 KB). The stored log holds 4 MiB, so that is under 1 %.
- Comparing the events is the only part that grows with the list. It stops after 1,000,000 steps and says so. PC: 1.8 ms at worst (8.3 ms without the limit); the phone's own time is in the
  "AFTER: hang capture ... us" row (gr2: 2.4 ms with 512 events). It runs before the recovery, while the GPU stands still anyway.
- Writing the rows to storage before the recovery: up to 4 writes. Each waits at most 0.2 s for the log writer, then goes on without. gr2: 78 ms from "hang detected" to the start of the reset.
- The names in the rows (sample's app, closing app's time) run in a PC test with the driver's real functions: `check-boot1.py names`. Found there and fixed: after 128 connections in one boot
  a returning address could have shown the name of an app that had exited (gr2 had about 15).

Hooks and settings that only the other board's start-up (`GpuPowerProbe.cpp`) sets:
| Name | Missing here means |
|---|---|
| `native_adreno_dram_read32` | The fault. Set by us from gr2b on |
| `native_adreno_ring_hook` | No GPU time per job in the log. Harmless |
| `native_adreno_import_skip` | There 1, here 0: every read-only surface is cleaned again at each submit. Correct but slower. Not changed; a candidate for sp1 |
| `native_adreno_io_coherent` | There by argument, here 0: normal cache cleaning. Right for this phone |
| `native_adreno_owner_maint`, `native_adreno_import_policy` | Same value on both |
| CP aperture test | Off on both unless asked |

Set by nobody: `native_adreno_cached_read32`, `native_adreno_line_audit`.

### 8 channels: every place agrees, only Turnip was told 4
| Place | Value | Where |
|---|---|---|
| Linux, this chip | UBWC 4.0; 8 channels from UBWC 3.1 on | `ubwc_config.c` milos_data, `ubwc.h` `qcom_ubwc_macrotile_mode` |
| Linux, Adreno 810 registers | 440 = 1, 5ec = 1 | `a8xx_catalog.c` a810_nonctxt_regs; `a6xx_gpu.c` writes 440 from the same function, which gives the bit its meaning |
| Our driver | 440 = 1, 5ec = 1, always | `NativeAdrenoA810HwInit.h:298-299`; the start-up test sees both written |
| Turnip | 0 until gr2, 1 with the switch | `gInfo7.macrotile_mode` |
| Display | Not used: the screen is scanned out as plain rows, no tiles | `drivers/NativeMobileDisplay` |

The shader cache is made new once after the change, so first openings are slower in this boot.
Not part of this value and not changed: level 3 bank swizzle. Our GPU and Turnip both say off; today's Linux and Qualcomm's driver have it on. Both sides agree, so it garbles nothing.
The bank bit (15) assumes LPDDR5; the memory type is not proven.

### Presenter rule
- A frame that is late when a hang is called is set aside. It is dropped only if the recovery worked and the hung job was another app's. Else it counts.
- After a switch-off it tries again after 60 s without trouble, then 120 s, then 240 s: 3 tries per boot. One failure after a try switches it off again. No try after a failed recovery.
- Risk: small. Going back to GPU frames after CPU frames is what happens already whenever one frame is copied by the CPU. -808 still reports any counted failure.

### New rows
`[gr2b] t= WebKit's time` every 10 s, `[gr2b] touch` once a minute, `[g8o]` presenter on or off with time, `[gr2b] late frame` (who had the GPU in the last 2 s, and how long the last closing app
held the driver), the app in the healthy sample. The time split comes from about 90 looks a second, so it is a share, not a stopwatch. The kernel cannot tell WebKit computing from
WebKit idle: both are "its CPU side or idle". The late frame of t=735 s itself stays unexplained; the row is for the next one.

### sp1, plan only: less cache cleaning per job
gr2's counters, whole boot: 211,242 cleanings for 32,474 jobs, 627 GiB, 45 s of CPU under the driver's lock (1.4 ms per job). 89 % of it are surfaces the GPU only reads.
Our phone is treated as not io-coherent: the GPU does not see what is still in the CPU's caches, so something must clean before the GPU reads.

| Step | What | Safe? |
|---|---|---|
| 1 | Decide first whether the app may submit, clean after. Today a job told "busy" has cleaned everything already and cleans again at the next try (`NativeAdrenoSubmit.cpp:343` against `:372`) | **Yes.** Nothing is skipped for a job that is sent; the cleaning only moves closer to the send. Could save up to about 85 %. To measure: the cleaning then falls into the moment the GPU has just been waited idle for a change of app |
| 2 | Skip surfaces no CPU has ever mapped writable since the last cleaning | Only with proof. The kernel must see every CPU mapping of the surface, also those made by other processes |
| 3 | Clean only surfaces whose CPU lock (IOSurface lock/unlock for writing) ended since the last cleaning | Only for apps that use the lock. Memory given without copying (WebKit, `newBufferWithBytesNoCopy`) has no lock: always clean |
| 4 | Clean only the buffers the job uses | Not now: the job's list names its command buffers only, the textures are found by address |
| never | `native_adreno_import_skip` = 1 (skip all, as the other board does) | **Not safe here.** A surface the CPU draws after it was mapped can reach the GPU old: wrong letters or pictures, the very thing we are looking for |

Must always stay: cleaning at the first mapping, at unmapping, of write-back memory of our own, and the barrier before the send.
Order: step 1 alone with its own switch and a row (cleanings per job, ms per job). Steps 2 and 3 only if cleaning still costs over 0.3 ms per job after that.
PC tests: a busy answer cleans nothing; a sent job has cleaned every surface after the last "busy"; a surface written between two tries reaches the GPU new. Mutants: cleaning before the
decision, no cleaning, cleaning after the send. Not in the same image as sp2 or q0-args.

### Later, plan only: end the banned WebKit process
After a recovery WebKit keeps the process whose GPU is gone, so the page stays dead until Safari is closed (KB-6).
1. Right after a recovery that worked, end the banned process, only if its name is `com.apple.WebKit.GPU` and pid and address space still match. WebKit starts a new one for the page.
2. Never backboardd, SpringBoard or an unknown owner. At most 3 in a boot. Own switch, own row, own code.
3. To prove first: that WebKit really starts a new process and reloads (in gr2 it did after Safari was closed), and that a kill from the kernel does not leave its buffers mapped.
4. PC test: the choice (name, pid, limit) with mutants; the driver's teardown of a killed process is already tested.
