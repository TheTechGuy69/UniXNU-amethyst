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
Codes: next free is -880. The numbers below are reserved only when built, in this order.

| Boot | Image | Changes and switches | Pass | Fail codes | What we learn |
|---|---|---|---|---|---|
| 1 | gr2 | Capture (own switch); shadow hang rule; killed counter; **f0 (own switch)**; f0-816 (own switch, old rule still logged) | Healthy sample correct; 0 CPU copies of a GPU frame; no false -816 | -874 capture missing, -875 healthy sample wrong, -876 thread choice not put back, -877 same frame copied twice, -878 healthy job called hung (shadow), -879 counts do not add up | **Pass:** registers proven, race gone. **Hang:** the stuck command. **No hang:** registers proven and more clean Safari work counted. **Text still garbled:** the race is not the cause, look at letter upload |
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
Goal: room for new arguments. The line is full (1000 of 1000); XNU's own limit is 1024 with the end mark, so raising the loader's limit gives 23 bytes at most.
1. The image keeps only what must change per boot or per image on the line: `amethyst-epoch` or `amethyst-rtc-offset`, `amethyst-webkit-lc`, `-v`, and what the loader reads itself.
2. All fixed arguments go into one table in the kernel, made at build time from the same BASE line.
3. `PE_parse_boot_argn` looks at the line first, then at the table: the line always wins, so one value can still be changed without a new kernel.
4. To check first in the code: who reads the line before that function works (loader, early start-up), and who reads the raw text instead (launchd, `kern.bootargs`). Those arguments stay on the line.
5. PC test: every argument of today's line gives the same value through the new way; unknown names give nothing; a name on both gives the line's value.
6. The log prints the number of arguments from each place, no values of private ones. Off switch: an empty table = today's behaviour.
Risk: an argument read too early is silently missing. So the first image moves only arguments that step 4 proved safe.
