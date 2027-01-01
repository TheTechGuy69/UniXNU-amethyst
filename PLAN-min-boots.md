# Fewest boots: the real Safari hang (gr2) and the next stages

Base: `base-hb1-w6` (2454d08). Written 2026-12-25. **Boot 1's code is written and tested on the PC; no image is built.**
Marks: **PROVEN** = read in a log or in code. **LIKELY** = best reading of it. **GUESS** = not shown yet.
Short names: Ring / Submit / Publish = `drivers/Adreno740/NativeAdreno{Ring,Submit,Publish}.cpp`, Probe = `scripts/log/AmethystGpuCxProbe.cpp`,
Display = `drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp`. `t` = the log's GPU test clock.

## 0. Order now (owner, 2026-12-30). This table wins over every older order in the PLAN files

| # | Stage | Goal | Notes |
|--:|---|---|---|
| 1 | g9a | Lock Screen and Home with NativeMetal | archive built, waits for the CI's plugin. Here first: mem1's question, does KB-16 (3 GiB in backboardd) come back; the GPU fault and the hangs too |
| 2 | g9b | Safari and the fish page | 1 fish at 50 fps or more (Turnip: 25 to 36). The hangs only ever came with Safari, so the hang check really happens here. Ships a private pack of 1,040 system shaders (about 3 MiB); g9a before it only logs hits, misses and compile times |
| 3 | g9c | nm-gmem on, fewer waits | one switch each |
| 4 | tube1 | Video (KB-15) | section 18 |
| 5 | f2 | No tearing (KB-9) and 120 Hz | was f2-flip and G8e; the panel already runs at 120 Hz, iOS gets 60 |
| 6 | th1 | Clock steps from the official table, and heat | was th1 and sp2-clocks; only levels Android uses, no overclock, no voltage change |
| - | mem1 | Memory rows | only what g9a leaves open |
| - | log1 | The log keeps its start | goes along when it needs no boot of its own (section 21) |
| 7 | after the GPU | sound, persistence, Bluetooth, sensors, LTE, slot1 | in this order |
| - | wd1 (idea only, nothing built) | A small watchdog of our own: backboardd gives no sign of life for 60 s = log who is blocking, then restart only backboardd, not the phone | after GPU and persistence; off by default while debugging. Apple's watchdogd is off in our seed |

- **slot1** = iPadOS in slot b. First a read-only check of both slots. Any write needs its own OK from the owner: today's rule is no flashing.
- **gr series closed** with gr2f-log. Open from it, both checked again with NativeMetal, no more work on the Turnip side: (1) the GPU memory fault below 4 GiB (gr2e 0x0bd55000, gr2f 0x0f44e180; none in gr2f-log's 22 min), (2) KB-2, WebKit hangs although every job begins with a reset (gr2f-log, t=881 and 949 s).
- **Dropped:** G8e as a stage (now in f2), sp2-ask (section 22), 16 KB pages (UniXNU uses 4 KB for iPadOS 17). Their error codes stay reserved.
- `[g8e]` rows keep their name and have nothing to do with 120 Hz: they say who shows the frames, GPU or CPU, when and why the CPU took over ("fallback starts", "the GPU is back") and which lost frames were let go (kb13, section 17).
- **Not placed by the owner yet, kept here so they are not lost:** ap1 (missing apps, section 5) and web1 (slow pages, KB-14).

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
**Old order (2026-12-25), kept as a record; section 0 is valid.**

Codes: next free is -881 (ERROR-CODES.md). The numbers below are reserved only when built, in this order.

| Boot | Image | Changes and switches | Pass | Fail codes | What we learn |
|---|---|---|---|---|---|
| 1 | gr2 | Capture (own switch); shadow hang rule; killed counter; **f0 (own switch)**; f0-816 (own switch, old rule still logged) | Healthy sample correct; 0 CPU copies of a GPU frame; no false -816 | -874 capture missing, -875 healthy sample wrong, -876 thread choice not put back, -877 same frame copied twice, -878 healthy job called hung (shadow), -879 counts do not add up | **Pass:** registers proven, race gone. **Hang:** the stuck command. **No hang:** registers proven and more clean Safari work counted. **Text still garbled:** the race is not the cause, look at letter upload |
| 1b | gr2b | Buffer reader set by our own start-up, longer list; **8 channels (own switch)**; **presenter rule (own switch)**; new rows | Everything of boot 1, plus: reader set, touch alive, presenter on at the end | -880 a mapped buffer of the hung job could not be read | **Hang:** the stuck command. **Letters and logo right:** the tile setting was the cause; still wrong: it was not |
| 2 (only after a capture) | gr2-fix | Targeted fix (own switch); new hang rule active (own switch) | The captured situation occurs and passes; no healthy app loses the GPU | -878, -879 | **Fail:** the same capture shows whether it is the same command |
| 3 | ap1 + app tour | Missing apps (`owner-staged-apps=0` turns it off) | Row stage=5, Clock opens, 0 resprings in 5 min | 4 new codes for stage 1-4 | Which apps work; more apps on the GPU also test the hang |
| 4 | sp1 | Fence per surface (own switch) | Fewer skipped frames than boot 1, same script | New code when built | Whether waiting for other apps' work causes the drops |
| 4b | web1 | Slow page loading: read only first, no change and no boot of its own (section 15, web1) | The slow part is named with times | - | Network, WebKit's CPU side, GPU or memory |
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
| **gr2c** (reset before every job) | 10,177 | No |
| **gr2b** | 5,970 | **Yes, 3** |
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
The bank bit (15) assumes LPDDR5. Corrected 2027-01-01: the phone reports LPDDR4X (ddr_device_type 7, WORKING-BOOT.md), so 15 is probably wrong and 14 right; not tested on the phone.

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

## 14. Result of gr2b (2026-12-25)
Log `m5-gr2b`; numbers in brackets are lines of its `msgbuf.txt`; t = seconds of the GPU hold (home screen at about t=70). The owner stopped at minute 17 on purpose (clean power-off at the
end of the log), so the missing rows after t=1080 are not a failure. Image and log are protected.

### The hangs: three, all WebKit, all recovered
| | t | Job | Process | Its jobs so far | Recovery | Lines |
|---|---|---|---|---|---|---|
| 1 | 253 s | 5216 | WebKit.GPU 326 | 776 | 216.6 ms | 3608-3786 |
| 2 | 344 s | 8808 | WebKit.GPU 358 | **16** | 215.5 ms | 4533-4701 |
| 3 | 402 s | 10232 | WebKit.GPU 391 | 254 | 216.3 ms | 5173-5329 |

None after t=402 s: nothing hung with 30000 fish or before -803. "Slow jobs" stays at 3 to the end.

**Where it stops (proven, all three captures complete), decoded with Mesa's `a6xx.xml` / `adreno_pm4.xml`.** The command processor has two threads, BR (draws) and BV (looks ahead).
- BR: at the change from tile memory to normal memory after the first render pass. `RB_CCU_CACHE_CNTL`, `CP_THREAD_CONTROL` BOTH, sizes and places of the vertex buffers in tile memory
  (`VPC_ATTR/POS/BV_POS_BUF_GMEM_*`), then `CP_THREAD_CONTROL` 08000001 (BR, concurrent binning off). It stands behind that one (`tu_cmd_buffer.cc:810-820`, 669-692). Next would come a 2D copy.
- BV: at the **first draw of the job** (`CP_DRAW_INDX_OFFSET`, 6 indices), word 74 of the first draw buffer.
- The distance is the same in all three: BR word eb1 / eb9 / eb1, BV word 35 / 3d / 35. Hangs 1 and 3 have ten command buffers with exactly the same sizes: the same page content, two processes.
- BR has passed a command meant for both threads and BV has not followed. So BR waits for BV, and BV is stuck at the first draw (probable; no register says what BV waits for).

**Compared:**
| Hang | BV | BR | Same? |
|---|---|---|---|
| gr2 1 (job 3044) | first draw, word 74 | far ahead, 122e | same shape; command not readable then |
| gr2 2 (job 20738) | first draw, word 74 | third buffer | same shape; status 00ec0405 instead of 00880005 |
| A9 4545 | not recorded | not recorded | only the status word 00880005 is equal |

One cause for gr2b's three: practically certain. Also gr2's two: probable. A9: a guess.

**Ruled out:** early unmap, memory given away or re-used (0, list complete, three times); page fault (none new); wait packet (none there); concurrent binning (off in every process,
`AsteroidsMetalPlugin.mm` setTurnipDebug "nocb", and the captured word says so); a slow leak (process 358 hung at its 16th job); heat (53-54 C); 8 channels as the only cause (gr2 hung with 4).

**Clue, not proof:** in all five hangs the job before was from the same app, so no app switch lay between. Our driver resets the state shared by BR and BV (`CP_RESET_CONTEXT_STATE`) only at an
app switch (`NativeAdrenoRing.cpp` submitWords, `NativeAdrenoSubmit.cpp` useVm). In the minutes of gr2b's hangs only 22, 31 and 16 % of WebKit's jobs had no switch before them.
By chance alone that is about 1 in 90 for three. But WebKit may simply send its big job right after a small one. Linux also resets only at a switch, so this alone does not explain it.

**Missing for proof:** (1) the job's first words and the state buffer before the first draw; (2) the vertex buffer registers (9314-9319, 9b16-9b18) and BV's own status read at the hang;
(3) whether a reset before every job makes it go away.

### Hang rules and g7f1
- Old rule: HANG at 2504 / 2003 / 2004 ms. New rule: HANG at 500 ms for hang 1; only "slow" for 2 and 3. **Corrected (gr2c):** the main reason is a fault in the rule: the GPU's own hang detector had fired within the
  job's first 500 ms, so the first check took the bit for an old one. The looks blocked until t=780 s are only the second reason. **The new rule must not be switched on yet.** Fixed in gr2c, log only.
- g7f1 = **-228** at t=300 s (4269): it counts any hang, also a recovered one (`AmethystGpuG7d.h`, ag7i_verdict). No second fault: page faults 0, driver not dead.

### Screen frames and -803
| Late frame | t | Why | Counted |
|---|---|---|---|
| 3770 | 342 s | Behind hang 2 (4477-4482) | **No**, set aside and dropped after the recovery (4532, 4696): the rule worked |
| 12003 | 868 s | 24 of backboardd's own jobs unfinished, oldest shown 843 ms; a closing app held the driver 256 ms (8324-8328) | Yes |
| 12050 | 893 s | 32 of its own jobs unfinished, oldest shown 1239 ms; no closing app then (8488-8492) | Yes |

The presenter **never switched off** (`[g8o]`, 0 times, t=60-1080). It used 2 of its 3 failures, so its new try after a switch-off is not tested.
-803 is printed once, at t=900 s (8607), and stays on the screen: that is not a new fault. This is KB-8 again: backboardd sends more than the GPU finishes. Why its jobs take 40-90 ms there is unknown.

### Frames per minute
| t | Shown | Screen copy p50 / p95 ms | Periods missed | Cleaned, GB |
|---|---|---|---|---|
| 240 | 850 | 5.8 / 35.8 | 51% | 45.0 |
| 300 | 1783 | 4.8 / 10.7 | 14% | 109.0 |
| 420 | 691 | 5.2 / 27.8 | 57% | 56.2 |
| 660 | 1502 | 7.3 / 34.8 | 48% | 57.2 |
| **720** | 692 | **22.8** / 45.8 | 60% | 37.2 |
| **780** | 971 | **17.8** / 41.8 | 64% | 56.8 |
| 840 | 1788 | 5.1 / 8.0 | 4% | 54.2 |
| 1020 | 300 | 5.2 / 30.8 | 35% | 10.5 |
| 1080 | 894 | 5.1 / 24.8 | 62% | 28.0 |

**Tearing with the presenter on** (cause proven in the code, link to what the owner saw probable): there is one screen buffer (`dpu vig0 src e3940000`, the same at t=120 and 420 s), the GPU copies into it, and the
panel reads it about 120 times a second (8.3 ms). A 5 ms copy can be hit once; the 18-23 ms copies of t=660-780 s, just when it tore most, span two or three reads. Two buffers and a switch at the
panel's own frame change (f2-flip) fix exactly this. They do not make the frame rate higher.

**WebGL, 1 fish 25 fps against 36 in gr2 (probable):** in gr2 the CPU copied the screen, here the same GPU does. The copy takes 18-23 ms instead of 5, and every change between WebKit and
backboardd first waits until the GPU is empty (p50 up to 6-13 ms, about 15-20 changes a second). Split at t=640-780 s: GPU 6-39 %, waiting 0-7 %, own CPU side 17-55 %, **not known 6-71 %** because
the driver lock was held. So the split does not settle it: the lock's holder has to be logged. CPU copies: 0-12 in 10 s, no factor.
Cleaning fix (sp1 step 1): 37-57 GB a minute at gr2's measured speed is 2.5-3.8 s of CPU, 4-6 % of the time. At best about 1-2 fps with 1 fish.

### Memory
| | t=98 s | t=294 s (Safari closed) | t=698 s (Safari closed) |
|---|---|---|---|
| Free or quickly free | 6.2 GB | 3.9 GB | 3.0 GB |
| Wired | 1.7 GB | 3.1 GB | 2.9 GB |
| backboardd | 0.5 GB | 1.0 GB | 0.9 GB (peak 1.3) |
| WebKit's GPU process | - | 0.7 GB | 0.6 GB |

- iOS counts 8.6 GB in total. **Not low on memory.** Report 1 is iconservicesagent over its own limit. Reports 2 and 3 are WebKit's GPU process: over its 300 MB limit while Safari is open (a warning only), ended
  the moment Safari goes to the background (3997-4005, 7132-7138). They came 40 s after hang 1 and never at a hang, so not the cause.
- Everything back? The driver's books: yes, every closed app at 0 live, made = freed. The whole phone: not proven, free memory falls from report to report. Hence mem1.

### Heat, clock, cores
- GPU 763 MHz in every row. 50-61 C, highest **66.3 C**, between t=840 and 900 s. **Corrected:** at 70.0 C the guard first lowers the GPU to 510 MHz and goes back below 65.0 C (`AmethystGpuThermal.h`, "thermal guard on" in the log);
  the GPU service closes only if that vote fails, or later at 264 MHz if it is hot again. 3.7 C were left to the first step. The CPU is not slowed by anything of ours.
- All 8 cores came online (302-346). How busy each is: **not in the log**. Clocks were read only twice: small cores 1.6 and 1.0 GHz, middle 2.4, big 2.5 and 1.1.

### Switches
| Switch | Result |
|---|---|
| Buffer reader | Worked, 3 of 3 captures complete, -880 never |
| 8 channels | Worked: icons, letters and logo right (owner); Linux and our registers agree. Keep for good, the ch4 image need not be booted. It does not cure the hang |
| Presenter rule | Half: setting aside worked; switching off and trying again never came up |
| f0 | Worked: 161 early copies held back, 0 double frames |
| f0r | Not tested: 0 refused |
| f0-816 | No false alarm; real case not tested |
| Killed count | Worked: 34,583 sent = 34,580 finished + 3 killed |
| Healthy sample | Worked: right, WebKit pid 479, old value put back. It took 41 ms |
| New hang rule (log only) | Caught 1 of 3 early; blind before t=780 s |
| Time split | Works, but "not known" is too large |
| Touch row | Worked: alive in every row |

### Hang: proposal (test, not yet a proven fix)
1. `requestContextReset()` before every user job that has no app switch before it. Own switch. A few lines in the submit path; the packets exist and run at every switch today.
   Cost: the job waits for the one before it. Row: jobs sent with the added reset.
2. If it still hangs, the wider capture (the three missing things) names the next test. Then a boot with Turnip forced to normal memory (`asteroids-tu-debug=sysmem`), which avoids the place where BR stops.
   That argument needs 26 signs and only 15 are free, so another argument has to go first; that WebKit can read it is not proven.

Pass: the same Google page with typing suggestions, three times, then section 6's 4,500 Safari jobs. gr2b: 3 hangs in 5,970 jobs, all in the first 1,046.

### Next boot: gr2c (first idea; section 15 is what was written)
| Part | Kind |
|---|---|
| Reset before every job (own switch) | the only change in behaviour |
| Wider capture; hang looks no longer blocked before the sample | log only |
| Who holds the driver lock, and how long | log only |
| mem1's and th1's rows, busy share of each core | log only |
| F1, the display survey for page flips | log only, reads |

Not in it: sp1, sp2, f2-flip, the new hang rule, q0-args.
**f2-flip earlier:** possible right after the hang boot, before ap1 and sp1. It touches the display and not the GPU driver, and tearing now shows with a healthy presenter. Needs F1's rows first; own boot, own switch.

### mem1: plan only, after the hang fix
1. Rows once a minute and at each hang: RAM data disk (at power-off 0.9 GB of it was in RAM), kernel, GPU per app, wired, file cache, compressor, the 20 largest processes.
2. Open and close Safari five times: does free memory return to the same value? Watch backboardd (0.5 to 1.0 GB, peak 1.3).
3. Jetsam limits against 8.6 GB: which come from iPadOS's table for another device, which kill too early (WebKit GPU 300 MB, iconservicesagent). Change nothing before the table is complete.
4. Debloat list: name, size in RAM and on disk, what breaks without it. **Remove nothing**; the owner decides line by line.

### th1: plan only, before sp2
| Step | What |
|---|---|
| 1 | Log only: all valid sensors (TSENS0/1), clocks and busy share of each core every 10 s |
| 2 | Heat guard: the step down at 70 C exists already (763 to 510 MHz); add the CPU and more steps. Watching must continue after the GPU service closes; today nothing cools the phone then |
| 3 | GPU and CPU down in steps at once, up one step after 30 s and 5 C below. No reading = slowest |
| 4 | Lower clocks when idle |
| 5 | Last step, clean shutdown: **log only** ("would shut down now"). The owner decides the number |

Limits in Linux's tree for this chip (`milos.dtsi`, see dec26/RESEARCH-thermal.md): GPU 85 / 90 / 110 C, CPU 110-115 C. The step values there (70/75/80/85) are our proposal, not Linux's.

### Ranking
| Finding | Level | Proof |
|---|---|---|
| Three hangs at one and the same command place | proven | 3631-3730, 4553-4680, 5194-5309 |
| Screen tears because the GPU copies into the buffer being shown | proven (mechanism) | `dpu vig0 src` rows; `NativeGOPPresenter.cpp` |
| 8 channels cure icons, letters, logo | proven by the owner's eye and Linux's value | 590; section 13 |
| -803 = backboardd's own backlog, twice | proven; why it is slow: unknown | 8324-8328, 8488-8492 |
| -228 is the counted hang | proven | 4269, `AmethystGpuG7d.h` |
| BV stuck at the first draw, BR waits for it | probable | same rows |
| gr2's two hangs are the same | probable | gr2 3317-3355, 6095-6180 |
| 1 fish slower through GPU copies and app changes | probable | `[g8t]`, switch cost rows |
| Missing reset between two jobs of one app is the cause | guess with a clue | "before it ... of com.appl", 5 of 5 |
| A9's hang is the same | guess | status word only |

### Milestone
Made on the owner's word (2026-12-25): milestone 68, `gr2b-hang-commands`, "35 mbps (with more lag)", local only. 8 channels fixed icons, text and logo system-wide; three real hangs recovered and
captured; **the cause is still open**. The boot's check says FAIL only because the boot ended at minute 17 on purpose (seven patterns ask for rows from t=1200 s); the milestone says so openly.

## 15. gr2c: booted 2026-12-26, no hang (result below)
Images: gr2c **abce8e03**, fallback gr2c-off **402bc744**. Between the two only the value of `amethyst-webkit-lc` differs (the text file and the device data made from it); the kernel, add-on, trust bundle and seed are the same.
Against gr2b: only the kernel and this value. Command line after real stamping: 985 of 1000 bytes, 49 arguments, nothing cut off.
Same as gr2b plus one change in behaviour. Order after it: **gr2c, f2-flip, ap1, sp1, web1**; th1 before any longer stress test.

| Number for `amethyst-webkit-lc` | What |
|---|---|
| **4288411639** | gr2c |
| **2140927991** | the fallback: same kernel, only the new reset off (gr2b's number) |

Bit 31 is the last one: every further switch needs an argument of its own, and 15 characters are free. XNU reads the number in 64 bits and keeps the low 32 (`pexpert/gen/bootargs.c`); all our readers use unsigned 32 bits.

### What is in it
| Part | Kind |
|---|---|
| The context reset before **every** GPU job, not only when another app's job comes (`NativeAdrenoRing.cpp` submitWords) | the only change in behaviour, own switch |
| Row a minute: jobs, begun with a reset, added by the switch | log only |
| The hang rule keeps the detector's last value from job to job; after a recovery it counts as clear | log only, reads only |
| Capture: BV's commands from the start of its buffer (at most 128 words before its place) and the state groups they set (24 words each) | log only, memory only, no register |
| -803 on the screen for 60 s after each lost frame, then the verdict without it; every other draw the second line says `803 X2 LAST T=868`. The log's verdict is unchanged; a row a minute says how many and when | screen |
| A row at 65.0 C, once per crossing, and one when it is below 63.0 C again | log only |
| F1 for f2-flip: the four display control paths (Linux `dpu_10_2_milos.h`, `dpu_hw_ctl.c`), at t=120 and 420 s | log only, reads |

Not in it, although section 14 listed them: the driver lock's holder, mem1's and th1's rows, busy share of each core. They do not help the hang question and come with mem1 and th1.
Not read: the vertex buffer registers 9314-9319 and 9b16-9b18. They would be new reads of a block that may be stuck, and their values are already in the captured commands.
Limit: the hang rule needs one earlier check that saw a running job with the bit clear. "Not moving" still needs selector writes, so it stays blocked before the healthy sample, as the owner asked.

### Can the reset break backboardd's jobs?
- PC proof (`tests/test_reset.cpp`): 3746 jobs of three processes, 1 to 128 buffers, 50 hangs with recovery, both table modes: with the switch off and on the same jobs run in the same order, with the same fences, tables and
  bans. Each reset waits for the job before it. A full ring gives Busy and nothing is lost. backboardd and SpringBoard never lose their device.
- On the phone the same packets already run at every change of app, also before backboardd's jobs. No job may rely on state from the job before it, because another app's job can come between them at any time.
- **Not provable on the PC:** what the real GPU does in the reset, and that the hang goes away.

### What it costs
Before the boot (measured values: result below): in gr2b's log the switch would have added 1 to 61 resets a second, mostly backboardd's. Each 0.1 ms per reset is then at most 0.6 % of the time. The jobs already run one after the other, so no overlap is lost.
The real figure: gr2c against the fallback number on the same pages.

### Research: is there a known fix?
Read: Mesa main with its issues and merge requests, and drm/msm msm-next, for gen8/A8xx. **No commit names a hang around `CP_THREAD_CONTROL` or BR/BV sync.** Our Turnip: Mesa 85fda3b36405 (2026-06-30) and 19 own patches.
- **Candidate: Mesa d60076223315** (MR 46240, 2026-11-19): new sizes of the vertex buffers for normal memory, for the A810 32K/12K/20K; ours still uses 128K/64K/32K. 901c006e67bd (MR 46551) shows that wrong sizes in these same
  registers hung an Adreno 840. BR stands right behind the writes of these registers. Against it: backboardd uses the same values and does not hang. Needs a new add-on build.
- The colour cache part of that problem is already solved in our Turnip (`turnip-a810-sysmem-ccu.patch`; the captured value fits).
- Linux resets only at a change of context too. Related, not our fault: c2c083bbe07b, d2b6e710d270, 034b2e10481f.

### Later test: tile memory only or normal memory only, for one app (planned, not in gr2c)
- Today `asteroids-tu-debug=gmem` or `=sysmem` works for all processes at once, without a rebuild, but does not fit into the argument line.
- For one app a new add-on build is needed: `setTurnipDebug` (`package/AsteroidsMetalPlugin.mm`) runs in each process and can compare the process name with WebKit's GPU process. Own switch: `amethyst-tu=g` or `=s` (14 characters, fits).
- Not proven: that WebKit's sandbox lets it read the boot arguments. The same build should carry d60076223315's sizes behind a third value, so one build serves three tests.

### Pass, and what a pass means
Pass: section 14's page three times, then 4,500 Safari jobs, no hang. gr2b had 3 hangs in its first 1,046 WebKit jobs, so a clean run is strong but no proof; the fallback number on the same page should hang again.

### Result of the boot (2026-12-26)
Log `m5-gr2c`, check PASS, image and log protected. t = seconds of the GPU hold. The first 87 s of the log were overwritten.

| Question | Answer | Level |
|---|---|---|
| Hangs, recoveries | 0 and 0 to t=1320 s; 37,609 jobs sent, 37,609 finished, 0 killed | proven |
| Reset switched on | Yes: from t=120 s on every job began with a reset; about 23,000 of them only because of the switch | proven |
| Safari jobs | **10,177** (545 + 8,064 + 1,060 + 508); gr2b 5,970 with 3 hangs, gr2 7,083 with 2 | proven |
| Healthy sample | RIGHT at t=781 s, this time a job of backboardd; old value put back | proven |
| Cost of the reset | Not visible: aquarium 25-27 fps with 1 fish (gr2b 25), 9-11 with 5000 (gr2b 10). Not measured alone: the pages and the heat differed | probable |
| Heat | 73.4 C at t=619 s, 70.2 C at t=625 and 683 s; each time 510 MHz and back to 763 MHz below 65.0 C after 3, 7 and 2 s | proven |

**Is the reset the fix? Strong sign, not proof.** Without it: 5 hangs in 13,053 Safari jobs. At that rate 10,177 jobs would give about 4.
- Chance of none by luck: about 2 % if the rate is exactly right, about 6 % if the rate's own uncertainty counts, up to about 20 % if hangs come in groups by page.
- Section 6 asks for two clean boots with 4,500 Safari jobs each: this is the first. The best second test is the fallback number on the same pages: a hang there, and none here, points at the reset.

**-803 at t=819 s, and what followed (KB-13).** One frame (12705) was over 1 s late while the page loaded and iOS, WebKit and backboardd took turns on the driver. No hang, no GPU error, no job left in the queue.
- After it no frame went through the GPU presenter for the rest of the boot: offers stay at 12,705 from t=840 to 1320 s, while refused frames rise from 107 to 357 and CPU copies from 184 to 434. The presenter still says "on".
- Proven in code: a frame that expires (100 ms) before the client has it mapped can never be completed (`ngs_ready` and `ngs_attach_map` refuse it), and `ngs_offer` refuses every later frame while it is there. Only the death of the client frees it.
- Probable: this is what happened here. The log has no row that says at which of the two places the frame was lost.
- Why the frame was late in the first place: unknown. The row shows the driver lock held most of the time.
- Fix to plan, own switch: free a frame that expired before it was mapped. A PC test can show it without a phone.

**-807:** the presenter's share rule (over 2 % copied by the CPU). From t=1020 s CPU copies were 392 against 12,705 offers. A result of the blocked presenter, not of idling and not a second fault.

**Tearing:** known, KB-9 (one screen buffer). After t=819 s the CPU copies on top. Whether games tear more for another reason was not measured.

### web1: slow page loading (plan only, after sp1; read only first)
Owner 2026-12-26: pages load very slowly, Speedtest shows 59.75 down and 38.70 up. So the line itself is probably not the limit; many small connections, or the work after the download, can be.

| Clue in gr2c's log | Says |
|---|---|
| Connections to port 443: 465 tried, 445 accepted | about 20 got no answer; which ones and how long they waited is not known |
| Answer time (506 values): middle 38 ms, slowest tenth over 239 ms | single slow connections, not a slow line |
| iOS ended WebKit's GPU process three times for memory (KB-12) | the page has to be drawn again each time |
| WebKit's GPU process may not create the Metal cache folder (sandbox, once) | shaders may be compiled again for each new process; the cost is not measured |
| After t=819 s every frame was copied by the CPU (KB-13) | slower for the last part of the boot |

1. From the logs we have (gr2, gr2b, gr2c): per connection the time for name lookup, connect and first data; per page the time WebKit computes, waits for the GPU and waits for the network.
2. Rows only if step 1 cannot say it: name lookup time, IPv6 tried before IPv4, CPU speed of each core during loading, time spent compiling shaders. Log only, in an image that is built anyway.
3. Same page on the same Wi-Fi: once under Android, once here, with a stopwatch. No Wi-Fi name, address or page history in any report.
4. Only then a fix, one cause at a time, own switch.
Guesses, not proven: shader compiling, low CPU clock, lookup or IPv6 waiting time.

## 16. gr2d: the A810's own vertex buffer sizes in Turnip. Code and PC tests 2026-12-26, no add-on, no image
One change, from Mesa d60076223315 (MR 46240, 2026-11-19), and nothing else from Mesa. It is an own boot **after** gr2c: same kernel, other add-on.

### Old and new values for the A810 (tile memory 576 KB, one CCU)
| Normal memory (sysmem) | Old size | New size | Old place | New place | Register: old > new |
|---|---|---|---|---|---|
| Attributes | 128 KB | **32 KB** | 0x68000 | 0x83000 | 9314/9b16: 20000 > 8000; 9315: 68000 > 83000 |
| Positions | 64 KB | **12 KB** | 0x58000 | 0x80000 | 9316/9b17: 10000 > 3000; 9317: 58000 > 80000 |
| BV's positions | 32 KB | **20 KB** | 0x88000 | 0x8b000 | 9318/9b18: 8000 > 5000; 9319: 88000 > 8b000 |
| Colour cache (size not changed) | 64 KB | 64 KB | 0x48000 | 0x70000 | 88e5: 00084048 > 00304070 |
| Depth cache (size not changed) | 256 KB | 256 KB | 0x08000 | 0x30000 | (same word) |

- The old column is not only calculated: it is word for word what all three captures of gr2b show just before the place where BR stops.
- Tile memory mode does not change: 16 / 12 / 20 KB, and the room left for tiles is the same.
- The caches move because everything is laid out from the top down.
- **Not taken:** Mesa now also runs the A810 with the full 128 KB colour cache. That would fit again (448 of 576 KB), but it is a second change; ours keeps 64 KB. Candidate for speed, own boot.
- Correction to section 15: 901c006e67bd corrects two typing errors of **this very commit** (65 instead of 64 KB, 48 * 102 instead of 48 * 1024) in the groups of the bigger chips. So wrong sizes here do hang a GPU (the 840),
  but it says nothing about the A810's old sizes. The A810's three numbers are still the same in Mesa main of 2026-12-25.
- Mesa's own reason for the change is another one: with the old sizes the depth cache's place fell below zero. UniXNU's `turnip-a810-sysmem-ccu.patch` had already cured that by halving the colour cache.

### WebKit's stuck jobs and backboardd's
**The captures hold no job of backboardd:** the capture writes down the hung app's job, all three were WebKit's, each had a WebKit job before it, and the healthy sample was WebKit too (pid 479). So the commands cannot be compared. What the log does say:

| | WebKit's graphics process | backboardd |
|---|---|---|
| Jobs in the boot | 5,970 | 28,419 |
| Hangs | **3** | **0** |
| At WebKit's rate, expected | - | about 14 |
| Vertex buffer sizes | the old ones (read in the capture) | the same: one Turnip, one table (code) |
| Concurrent binning | off (captured word 08000001) | off (`setTurnipDebug`, all processes) |
| Draws in tile memory | yes (captured: tile to normal memory) | yes: 5,802 tile stores by 2D copies, 6,275 tile loads (`g7f1b` rows 29, 30, up to t=300 s) |
| Size of a job | 10, 17 and 10 buffers, 110,762 words twice, at least 136,955 once (buffer 17 not listed) | not logged |
| First draw | 6 indices, word 74, three times the same | not logged |

- **So the sizes alone cannot be the cause:** backboardd uses the same ones 28,000 times without a hang. Something in WebKit's jobs must come on top (probable: the long first render pass, or what its first draw needs).
- **Why the test is still worth it** (possible, not proven): at the hang BR has already written the normal memory values while BV still stands at the first draw of the tile pass. With the old sizes that moves
  BV's own position buffer from 0x8b000 to 0x88000 and changes its size. With the new sizes BV's buffer has the same place and size in both modes. The attribute and position buffers still move.
- `RM` (row 28) says 0 passes in every mode in every log although R says 10,057 passes: that counter does not work and proves nothing.

### What is in it
| File | What |
|---|---|
| `patches/mesa/gr2d-a810-sysmem-vpc.patch` | three lines in the A810's own row |
| `scripts/mesa_overlay.py` | adds our Mesa patches to the end of UniXNU's recorded list, so UniXNU's own patch check covers them; nothing in UniXNU's repository changes |
| `.github/workflows/gpu-addon.yml` | runs it **before** the cache key is made (else CI could take an old Turnip from its cache); inputs.txt names the patch |
| `scripts/check-mesa-a810.py` | the PC tests; with `--mesa` and `--unixnu` against the real Mesa at our pin |

### This PC or CI?
**CI.** The add-on cannot be built here: there is no iPhoneOS SDK, `xcrun` and `codesign` are the kernel build's stand-ins (`codesign` does nothing), and the add-on needs Apple's signing tool for the hashes in the trust bundle.
On the PC: everything that decides the values (Mesa's generator and its own calculation), done. Not on the PC: that Turnip compiles for iOS with it, and any effect on the GPU.

### Steps, each needs the owner's word
1. gr2c's result first. **Done 2026-12-26: clean, so gr2d boots with the reset off (2140927991).**
2. Push a branch with this commit (secret scan before), then the owner starts `gpu-addon.yml` (nothing starts by itself but the documentation check).
3. Unpack the result, check inputs.txt and the hashes, add the Wi-Fi supplicant part, build the image: gr2c's kernel source, new add-on. Compare with gr2c: only the add-on, its trust bundle and the start value may differ.
4. Which number to boot depends on gr2c: **if gr2c still hangs:** the reset on (4288411639). **If gr2c is clean:** the reset off (2140927991); a clean run then says the sizes are enough without the reset.

### Built 2026-12-26: the new add-on compared, gr2d and gr2d-on
**Old add-on (g8d2) against the new one (CI run 51958551236): only the Mesa change matters.**

| Item | Old | New | Can it matter? |
|---|---|---|---|
| Xcode, SDK, linker, minimum iOS, target | 26.6, 26.5, 1267.0, 17.0, arm64 | the same | no |
| Mesa | 85fda3b364 | the same + our patch | **yes, the wanted change** |
| Rust compiler | 88d9e12ae178 | the same | no |
| Crates (not pinned) | only 6 names can be read | the same names; every function body of the plugin is equal | no |
| UniXNU and its three plugin patches | bd4766ae | the same | no |
| Our repository, driver headers | c97e138, 25a3360 | aae698c, 0b88664 | no: the code that comes out is equal |
| Build machine | macos-26 (arm64) | macos-26-intel | no, see the next two rows |
| Metal plugin | 17,609 functions | the same bodies; order of texts, 178 names of identical functions and 60 internal type numbers differ | no |
| Turnip | 11,214 functions | 16 shader encoder functions compiled differently, 70 point to moved constants | no: over 200,000 comparisons by emulation, 0 differences; 1-5 % of the instructions in 21-28 (error exits) not reached |
| Turnip's build checksums | - | two differ | no: they keep the old shader cache apart, so the first openings are slower once |

A810 row in the finished Turnip: 131072 / 65536 / 32768 became 32768 / 12288 / 20480; the old values are gone from it. The four other gen8 GPUs keep theirs.

**The kernel had to be rebuilt.** It holds the hashes of the add-on's two files. Same source as gr2c, `AMETHYST_GR2D` picks the new hashes.

| Part | gr2c-off against gr2d |
|---|---|
| Kernel | the 40 hash bytes, its ID (two places), 26 build times; nothing else |
| Add-on, trust list | the new ones + the same Wi-Fi supplicant (70cef011) |
| Start arguments | equal; 985 of 1000 bytes, 49 arguments, whole after real stamping of a copy |
| Loader, device tree | equal; only the random seed that every image gets for itself differs |

| Image | sha256 | amethyst-webkit-lc | Reset before every job |
|---|---|---|---|
| boot-m5-gr2d.img | 7c8af89e | 2140927991 | off |
| boot-m5-gr2d-on.img (spare) | 3bfeb04c | 4288411639 | on |

gr2d and gr2d-on have the same kernel, add-on and trust list.

### Boot sheet: gr2c-off, 10 minutes, a hang is the wanted result
| Minute after the home screen | Action |
|---|---|
| 0-1 | Hands off |
| 1-2 | Join Wi-Fi |
| 2-6 | google.com: type one word slowly, letter by letter, clear it, again. Three rounds, Safari swiped away and opened again between them |
| 6-8 | apple.com: scroll |
| 8-10 | WebGL aquarium with 1 fish |
| 10 | Restart to the bootloader, pull the log |

At a hang: note minute and page, wait 60 s, tap the screen, go on. Stay until minute 10 in any case: the log check wants rows from t=500 s.
A hang here and none in gr2c points at the reset. No hang in 10 minutes proves nothing.
Odds: gr2c had 8,547 Safari jobs by t=600 s. As many jobs at the old rate (5 hangs in 13,053) would give about 3 hangs; fewer jobs, fewer chances.

### Boot sheet: gr2d, 20-22 minutes, no hang is the wanted result
| Minute after the home screen | Action |
|---|---|
| 0-1 | Hands off |
| 1-2 | Join Wi-Fi |
| 2-6 | The same three Google rounds. Slower first openings are normal once |
| 6-8 | apple.com: scroll |
| 8-14 | WebGL aquarium with 1 fish; **visible and moving the whole time from 11 to 13** (healthy sample) |
| 14-16 | More fish, at most 5000 |
| 16-20 | Normal use |
| 20-22 | Restart to the bootloader, pull the log |

Also look for wrong pictures (missing triangles, flicker): the sizes concern the vertex buffers.
gr2d is clean: the sizes may be enough without the reset; a second clean boot is still needed. gr2d hangs: the sizes alone are not enough, next gr2d-on or back to gr2c.

### Result of gr2d (booted 2026-12-26, check PASS)
Strong evidence, not proof, that the A810's own sizes help: no hang with the reset off.

| | gr2d | Proven? |
|---|---|---|
| Hangs, recoveries | 0 and 0; 22,283 jobs sent, 22,283 finished, 0 killed | proven |
| Safari jobs | 7,461 to t=1200 s (521 + 316 + 786 + 3,444 + 1,445 + 918 + 31) | proven |
| No hang by luck | about 6 % at the old rate (5 in 13,053), about 10 % with its uncertainty, more if hangs come by page | calculated |
| GPU presenter | on to t=about 401 s, then blocked: every frame copied by the CPU | proven |
| Safari jobs with the presenter on | 1,623 (22 %); for those alone luck would be about 55 % | calculated |
| Heat | 65.5 C at most, no clock drop | proven |

- **The fallback weakens the result:** all five hangs came with the presenter on. Against that: WebKit and backboardd still took turns all the time (1,417 changes among 1,754 jobs in one minute).
- **Respring at t=about 401 s:** backboardd ended itself, "Failed to create IOSurfaceAccelerator" (CoreAnimation, detach_layer): Apple's hardware scaler, which this port does not have (KB-15). Not memory, no GPU error, not the new sizes. The YouTube video as the trigger: probable.
- **Order:** backboardd's last GPU job came about 1 s before the second -803 and its connection closed 0.24 s before it. The crash made the -803.
- Fish 1 / 100 / 500 / 1000 / 5000: 33-38 / 31-36 / 24-28 / 21-24 / 10 fps, all in fallback. Not a gain of the sizes: without the presenter the GPU does not copy the frame.
- Drawing errors: none reported; nothing in the log compares pictures.

### KB-13, cause proven on the PC (2026-12-27)
Section 15's text was only half right. Two different ways, both reproduced with the unchanged code:

| Boot | Frame | What happened | How the log shows it |
|---|---|---|---|
| gr2c | 12705 | offered, not picked up within 100 ms, then nobody may pick it up any more | waits - timeouts = 12,705 with one wait open: 12,704 were picked up |
| gr2d | 4296 | picked up, then backboardd died. The plugin uses the GPU driver's connection, and closing that one tells the presenter nothing | waits - timeouts = 4,297 with one wait open: 4,296 were picked up; `dead` and `abandoned` stay 0 |
| none | - | third way, only in the code: mapping the frame takes over 100 ms or fails | - |

"Only the death of the client frees it" (section 15) is therefore wrong for this plugin: not even that did. gr2d's first -803 (frame 2417, t=234 s) finished after a second and blocked nothing.

## 17. kb13: evict the lost frame. Code and PC tests 2026-12-27, no image
One late or lost frame must never keep the GPU presenter out. Cause: section 16, "KB-13, cause proven on the PC".

### What changes (switch on)
| Case | Before | Now |
|---|---|---|
| Nobody picked the frame up within 100 ms (gr2c 12705) | blocked for good | the frame is let go at 100 ms, the CPU shows it; the GPU takes the next frame as soon as the plugin asks again |
| The backboardd that held it died (gr2d 4296) | blocked for good | let go at the first question of the new backboardd, but only when the driver has ended all GPU work of dead processes |
| Mapping too slow or failed | blocked for good | let go at once, the client never had the address |
| A living backboardd still holds it (gr2d 2417) | later frames by the CPU until it ends | the same: **never let go, the GPU may still read it** |
| That late GPU copy lands on top of a newer frame | the old picture stays until the next frame | the newest frame (or black) is shown again at once |

### The switch
- All 32 bits of `amethyst-webkit-lc` are taken, but the kernel reads the number with 64 bits. kb13 is **bit 32** (+4294967296). Only the display driver and the presenter read it that way; every other reader gets the same number as before (tried with the kernel's own parser).
- Still 10 digits: **no byte more on the command line, no q0-args needed.** Bit 33 would need an eleventh digit; the next switch after this one needs q0-args or one spare byte (985 of 1000 used).
- Reset off + kb13 = 6435895287. Reset on + kb13 = 8583378935.

### Rows
- `[g8e] uptime .. frame N let go: ..` with the reason.
- `[g8e] uptime .. fallback starts: ..` from the third CPU frame on, with when and why; `.. the GPU is back after .. ms`. At most 40 a boot.
- `[g8e] t=.. s frames shown in .. ms: GPU +a CPU +b; since boot ..` once a minute: **counted frames, not "presenter on"**. A late GPU frame counts for the CPU, which showed it at the deadline; black and repaints count for nobody.
- `[g8e] t=.. s switch=..` once a minute: totals, and who shows the frames now. The rows also come with the switch off.
- A frame nobody picked up is no -803 any more (it blocks nothing). A frame over 1 s late at the GPU still is.

### PC tests (`check-boot1.py kb13`)
The display's real methods and the presenter's real state machine together: gr2c's and gr2d's frame order, slow and failed mapping, late frame with newer ones, black screen, 6,000 random orders. The old code fails them, the switch off gives exactly the old code's trace, 25 of 25 deliberate faults are caught. Both files compile with the kernel's recipe.

Found while reading the code again, fixed, each with its own test: a repaint counted as a new frame would have dropped a newer frame still being drawn; a delayed older frame is now dropped as soon as a newer one goes to the GPU.

Why a dead process' frame is safe to let go (read in the kernel source, not measured): its connections close inside its own exit, and that close waits up to 2 s for its GPU work; what does not end by then counts as an open teardown and holds the frame.

### What it does not do
- Why frame 12705 was not picked up in 100 ms, and why frames get late at all (KB-8): still unknown.
- For a moment, from the late GPU copy to the repaint, the old picture can be seen. Preventing that means stopping the screen until the GPU is done.
- The app may already draw into the surface of a late frame (as before). The memory itself is never given back while the GPU can read it.
- Tearing (KB-9) stays: f2-flip.

### The log check counts frames
`unixnu_build.py check gr2e` prints a table per minute (GPU, CPU, Safari jobs) and fails when: the GPU shows under 90 % of all frames; two busy minutes in a row come from the CPU; the last busy minute comes from the CPU; fewer than 15 rows. Tried on the real logs: gr2b passes (98.7 %), gr2c (last busy minute) and gr2d (45.5 %) fail. All three had said "presenter on" to the end.

### gr2e and gr2e-on (owner's word 2026-12-27)
gr2e = gr2d + kb13, reset off, 6435895287. gr2e-on = the same kernel and add-on, reset on, 8583378935. 985 of 1000 bytes.

### How many Safari jobs, how many minutes
Old rate: 5 hangs in 13,053 jobs. Only jobs in stretches shown by the GPU count (the check adds them up).
| Jobs without a hang | Luck, exact old rate | With the rate's own uncertainty |
|---|---|---|
| 3,000 | 32 % | 36 % |
| 5,000 | 15 % | 20 % |
| 8,000 | 4.7 % | 9 % |
| 10,700 | 1.7 % | 5 % |

Measured speed: 400 to 680 jobs a minute over a whole boot (gr2b, gr2c), up to 1,300 with much Safari and the aquarium visible (gr2c, 300 to 600 s). **8,000 jobs = about 12 to 20 minutes of Safari, so a boot of 24 minutes.** The old hangs came while Google was in use, not from the fish: jobs from Google count more than the table can say (guessed).

### Boot sheet: gr2e, 24 minutes
| Minute after the home screen | Action |
|---|---|
| 0-1 | Hands off |
| 1-2 | Join Wi-Fi |
| 2-8 | Google: three rounds, type searches slowly, open results, go back |
| 8-11 | apple.com, scroll; one more Google round |
| 11-13 | WebGL aquarium, **1 fish, visible and moving the whole time** (healthy sample) |
| 13-16 | 500, then 5000 fish |
| 16-23 | Google and normal pages again, Safari always in front; one minute of swiping at the end |
| 23-24 | Restart to the bootloader, pull the log |

**No YouTube in the whole boot** (KB-15: it ends backboardd; this replaces "not until minute 16").

What counts:
- **Table (A810 sizes):** 0 hangs with 8,000 or more counted Safari jobs = under 5 % luck, very strong evidence, together with gr2d. 3,000 to 8,000 = a good sign only. One hang = the sizes alone are not enough: gr2e-on next. Nothing here is a mathematical proof.
- **KB-13 proven on the phone:** `let go` at least once, a `the GPU is back` row after it, and GPU frames in the following minutes. No `let go` at all = no harm seen, **the fix itself not proven**, only on the PC.
- **KB-13 again:** the check says the GPU did not come back, or -807.

## 18. tube1: YouTube ends backboardd (KB-15). Plan only, 2026-12-27
What happens (gr2d's crash report, proven): CoreAnimation takes a full-screen layer out of the picture (`detach_layer`) to give it to the display as a layer of its own, wants to copy it with Apple's scaler (`copy_iosurface`, `create_new_iosa_manager`), gets no `IOSurfaceAccelerator` and calls `abort()`. There is no way back in that code. That the video was the layer: probable.

### What it needs
`IOSurfaceAcceleratorCreate` opens the service `AppleM2ScalerCSCDriver` and later asks for a transfer from surface to surface. No service = an error = the abort. (Read by the Scion project in iOS 27; for our iPadOS 17: probable.)

### Three ways
| Way | Who did it | Work | Judgement |
|---|---|---|---|
| **A. Say "one layer"**: the display publishes `IOMFBNumLayers = {MaxNumLayers: 1}`, so CoreAnimation never detaches a layer and draws the video with the GPU like everything else | UniXNU's own display driver (`publishOneLayer`, for exactly this abort text). **Our driver does not have it** (proven) | about 10 lines | **First.** The GPU does the scaling, no new service |
| B. A stand-in scaler service, copies by the CPU | Scion (scion-kernel PR 413, iOS 27, Galaxy S9): 1504x1128 in about 15 ms, video formats only, RGB refused | about 1,000 lines and an interface that must be read again for 17.7.11 | Only if A is not enough, or when VideoToolbox or the camera ask for the scaler |
| C. The same service, copies by the GPU | nobody found | B + a new GPU path in the kernel | Not now |

### Steps
1. PC, read only: does QuartzCore of 21H461 read `IOMFBNumLayers`, and what does it do without it? If not: STOP, B.
2. A with its own switch (the next one needs q0-args or a spare byte), a row for "one layer published", a count of refused opens of the scaler, a new code from -881 on.
3. Boot: YouTube three times, also full screen and turned; pass = no respring and a moving picture. The decoder itself and the missing sound are separate questions (w6-video).

Risks: a full-screen video costs GPU time instead of a free display layer; the colours of a video now come from the GPU path (guessed: right). Scion's licence is not standard: read only, no code copied.
Commit: pass "OUR tube", fail "the people may not watch".

## 19. sp1a: clocks and measuring. Plan only, 2026-12-27, nothing written or built

### Who sets the clocks today
| Clock | Ours | Android, 1 fish / 5000 | Set by | Level |
|---|---|---|---|---|
| GPU | 763 MHz asked for | 325 / 645 MHz on average | our kernel, vote to the GPU's controller | PROVEN (vote); real clock not logged |
| Memory | row 5, decoded about 1708 MHz | 2092 / 2066 MHz | our kernel, same vote | PROVEN (vote); the decoding is LIKELY, real clock not logged |
| CPU 0-3 | 1593 MHz asked for, 1017-1593 seen | 1713 / 1551 MHz | nobody in our build; start-up firmware | values PROVEN (two looks per boot), who GUESS |
| CPU 4-6 | 2400 MHz | 1498 MHz | same | same |
| CPU 7 | 2496 MHz, once 1094 | 1642 / 1651 MHz | same | same |
| L3 cache | not known | not in the samples; max 1708.8 MHz | not known | our device tree has no address for it; mainline milos.dtsi has: 0x17d90000 (qcom,milos-epss-l3), read on bluekyeet's phone, not yet on ours |

- "Nobody votes for memory speed" is wrong here: we vote, one step below Android.
- Android's CPU values would slow down cores 4-7. **No CPU vote in sp1a.** No L3 vote either: the address is known (0x17d90000, corrected 2027-01-01), but bluekyeet's phone already ran it at 1497 of 1708 MHz, so there is little to gain. Read only, lowest priority.
- Android draws 1 fish at a lower GPU clock than ours. **A low GPU clock is not our problem with 1 fish** (as long as the real clock is near 763 MHz).

### Where the time goes with 1 fish (gr2b, gr2c; the aquarium windows are GUESSED)
| Part of a 43.5 ms shown frame | Time |
|---|---|
| WebKit on the GPU | at least 4.2-4.4 ms |
| Other apps on the GPU (backboardd, screen copy) | at least 6.1-7.1 ms |
| GPU without a job | at least 3.0-3.5 ms |
| Not known, the driver's lock was taken | 28.6-30.0 ms |

- GPU cycles per frame: at least 8-9 million, at most 31 million. Android: 219 million a second with 1 fish, which is 1.8 million a frame at 120 fps and 3.7 million at 60 fps.
  Its samples hold no frame rate, so "1.8 million" is true only at 120 fps.
- Busy GPU time or waiting: **not settled**. The outside clue (25 ms busy per frame) fits our range but is not proven for us.
- Rounding to screen refreshes: not settled. The panel runs at 120 Hz (8.3 ms), iOS gets 60 Hz (16.7 ms), and no row has the time a frame was shown.

### What sp1a changes: one thing
Every 30 s the memory vote changes by itself between row 5 (today) and row 7 (top), always at 763 MHz.
- Row 7 at 763 MHz was accepted in g8d2 (137 us) and ran for a minute, then for over 10 minutes at 895 MHz: PROVEN.
- The way back, row 7 to row 5, is written as the refusal path but has never run on the phone: NOT PROVEN. The first return is therefore the test:
  if it is refused, sp1a stays at row 7, logs it and stops changing.
- The GPU clock stays out: two changes at once could not be told apart, and the climb to 895 MHz is a stage of its own if sp1a shows busy GPU time.

Safety: changes only while the heat guard runs, has not lowered the clock and has not handed over. Every heat action wins and ends the current half minute.
**The guard's own way back must follow the current half** (today it returns to row 7 whenever the raise was made). A refused vote ends the changes for the boot.
The first change comes after 120 s, so start-up stays the same as gr2e. A half minute with a heat action or a killed job is marked and not counted.

### Rows, each per half minute with its memory row
1. GPU time per job and app: the GPU itself writes its 19.2 MHz counter at the start and the end of each job. This replaces the "not known" part.
   It adds words to our ring block, so it needs the room and wrap proofs, and the hang rules must not mistake it for progress.
2. GPU time by kind: WebKit, backboardd's drawing, screen copy, others, nobody.
3. Real GPU clock and busy share from the GPU controller's counter. The select and enable registers are in our tree, **the counter's own address is not**: look it up first, else leave the row out.
4. Per frame: work done, handed over, shown, with the panel's frame number. Answers the rounding question at 8.3 and 16.7 ms.
5. CPU clocks and busy share per group every 10 s instead of twice a boot.
6. Who holds the driver's lock and for how long.
7. JIT state of the page's process, if it can be read without a new patch.

Not in sp1a: the outside per-pass profiler. It belongs to the other driver, waits for each sampled job and slows it down. If row 2 shows WebKit's own GPU time is the big part, a pass profile in Turnip is the next step.

### Reading the result
| Result | Then |
|---|---|
| Row 7 gives at least 5 % more frames in most pairs of half minutes | keep it for g9 |
| No difference | leave it out |
| GPU time per frame over 25 ms | expensive passes: tile memory, compression, extra copies |
| GPU time per frame under 15 ms | waiting and turn changes: f2 and the lock come first |

The owner notes the time of each change of fish count: no row can see it. One fish needs at least 4 minutes for 4 pairs.
Switch: own bit or argument. The command line has 15 bytes left, so a free bit in an existing value is the way. Codes from the next free number (-881 is sp1, -882 planned for log1).
Tests before a build: the vote guard accepts exactly the two rows, change, refusal, heat during a change, heat return in each half, ring room with the extra words, and mutants for each.

## 20. sp1: no waiting for the drawing (2026-12-30)
Base: gr2e-on, the reset before every job stays on. Switch: bit 33 of amethyst-webkit-lc (17173313527). Code -881. Only the display driver changed.

**The wait (measured, old logs).** The display held every frame until the GPU had finished drawing it, polling every 200 us, and only then offered it to the GPU copy.
gr2b with 1 fish: 10.5 ms a frame (50 s, 1,299 frames). gr2c 5.4 and 2.5 ms a frame in two busy minutes, NOT its 1-fish part (corrected 2026-12-30: the snapshots run about 76 s behind the text log and start after it).
The wait counts every app's unfinished job; sp1 only removes it when just backboardd's own are left, so not all of it goes.
**Why it is not needed (code).** The copy goes into the same ring behind the drawing. With the reset on, each job first waits for the end of the job before it, and flushes the caches.
In gr2c 2,201 of 13,516 frames already skipped the wait, because the driver's lock was taken.
**What still waits:** the CPU copy, a frame behind another app's job, a frame the pacing holds, a frame with a newer one behind it, a busy presenter.
**Guess:** 1 to 5 ms a frame, more if most waits are for backboardd alone (the [sp1] row will say). That alone does not reach Android's 8 ms.

Row `[sp1]`, every 5 s in which a frame was shown: frames and frames/s; per frame the wait and the present time (offer to end of the copy, for an early frame with the rest of its drawing);
GPU busy and not known from about 90 looks a second; CPU of all cores and the busiest; frames sent early, refused, late.
-881: a copy ended before its drawing. The display then stops sending frames early by itself.

## 21. log1: the log keeps its start (plan 2026-12-30, nothing built)
**Owner 2026-12-30: goes into an image that is built anyway, no boot of its own.**
**Measured.** The kernel's text buffer holds 4096 KB. gr2c filled it in 23.1 min (177 KB/min) and lost its first 87 s; gr2e wrote 1192 KB in 8.4 min (142 KB/min, 173 in its busy minutes).
So 24 to 29 min fit at gr2e's rate, 23 at gr2c's; sp1's row adds at most about 4 KB/min (estimate): 23 to 28 and 22 to 23 min.
**Who fills it.** One message: Sandbox "com.apple.WebKit.GPU deny(1) syscall-mig" = 2076 KB of 4096 in gr2c (29,392 printed messages; the refusals behind them are far more, section 22), 1406 of 2901 in gr2b, 1517 of 3064 in gr2d, 252 of 1192 in gr2e.

1. **Keep the start (BootLog.c, log writer only).** The first round at uptime >= 120 s, or earlier when the text reaches 512 KB, writes the text so far once into its own 512 KB and never again. The first 2 minutes were at most 274 KB.
   Room: the last 8 of 447 text slots (439 stay, 14.6 min at one per 2 s); nothing else moves. Header version 5 with the place and length, 0 until written, so an old boot's start is never shown.
   Both places that work out slot_count must change. The pull tool writes it as start.txt and still reads version 4.
2. **Shorten the one message.** Print each kind (process, call, number) the first 5 times, then a count once a minute. Only WebKit.GPU's syscall-mig; every other refusal stays whole. The refusal itself does not change.
   Open: where this text enters the buffer (Apple's own sandbox code). Find that first; if it cannot be done in our kernel code cleanly, do only step 1.
   Expected: about 35 min at gr2e's rate, 45 at gr2c's.
**Order:** step 1 can go into the next image. Step 2 takes work off the CPU and could change the frame rate, so not together with a speed change that is being measured.
**Tests:** start written once, before a wrap, at the 512 KB limit, not at all in a boot under 2 min; a failed write tried again; old and new header read; slots never touch the start; mutants. Code -882 if the start could not be written.

## 22. sp2-ask: DROPPED (owner 2026-12-30). Safari's GPU process is refused two harmless questions
**Record only. Both questions come from the Turnip side's plugin; -883 stays reserved.**
Name (owner 2026-12-30): sp2-ask; the GPU clocks stay sp2-clocks. **Next image after sp1: log1 + sp2-ask, two switches, two log rows.** It is built only after "gr2e-on pulled" and "sp1 pulled".

**Measured** from the kernel's own counter of refusals (amethyst-mig-deny), not from the glued Sandbox text:
| Call | About itself | gr2c, 1 fish | For each shown frame |
|---|---|---|---|
| 3612 thread_info | own CPU time | 256/s | about 11 |
| 4815 mach_vm_region_recurse | own memory | 43/s | about 2 |

They follow Safari's GPU work, not the clock: few when the page rests. Not exactly once a frame.
**Who asks (code):** our own Metal plugin, inside com.apple.WebKit.GPU. Both calls are imported by the shipped plugin.
- thread_info: `threadCpuUs()`, when a command buffer is made, committed and waited for. Only for a trace that is off. After the no: returns 0 and goes on. No wait, no retry.
- mach_vm_region_recurse: `pages_identity()`, before and after each buffer made over existing memory (2 a buffer, so about 1 such buffer a frame). After the no the bridge cannot know whether the memory
  changed, so it calls `host_range_remapped` EVERY time: an import that is still alive is not shared, the memory is mapped for the GPU again. That is a slower path.

**Cost.** One refusal itself: not measured, no row times it. The slower path, gr2b with 1 fish: 2.25 maps a frame at 1.29 ms and as many frees at 1.44 ms = 6.1 ms a frame for ALL apps, waiting for the driver's lock included.
Safari's share is about a quarter to a third (estimate). How many of its maps would be saved is unknown: only those whose earlier import is still alive. The runtime's source is not on this PC.

**The change (kernel only, no CI).** Let these two calls through for exactly WebKit's GPU process (the check of amethyst_w5c_gpu_pass), and only when the port is its own task or a thread of its own task. Everything else stays refused.
It opens Safari's sandbox a little: the process may read its own memory layout and thread times. Own switch, on by default, next free code.
Rows, once a minute: both calls let through, still refused, time spent in a refusal (measured with the switch off), Safari's maps and frees with their time, apart from the other apps.
**Judge:** Safari's maps a frame go down and no picture is wrong. Risk: a live import is now really shared, so old pixels would show as a stale picture in the page.
**NOTE for the next Metal add-on build (CI, not now):** remove the useless thread_info call in the plugin itself: `threadCpuUs()` in NativeBridgeMetalFrontend.mm must ask only when the trace is on.
**Order:** after sp1 is judged. Letting the calls through also ends the log flood, so log1 step 2 is left out for now.

## 23. gr2f: a free no longer stops the driver (owner 2026-12-30)
**Why (gr2e-on's log, proven):** all three late frames that switched the presenter off fell into bursts of frees after iOS had killed Safari for memory: 210 to 272 buffers in 2 s, 1.2 to 2.1 MiB each, 6 to 9 ms per
free, all of it with the driver's lock held (up to 99 % of 2 s). 94 to 99 % of the unmap time was one memmove, `NativeAdrenoVm::erase()`: the driver kept one sorted array with an entry per 4 KiB page of every mapping and moved
everything behind the freed buffer. gr2d (late frame 2) and gr2e (late frame 1) show the same; so not KB-13 and not "newest frame shown again". -802 in gr2e-on = presenter off, there was no GPU fault.
**Image:** sp1's code + this, the reset before every job stays on. amethyst-webkit-lc = 85892790263 = sp1's 17173313527 + bit 36. log1 (34) and sp2-ask (35) stay out.
**Change (GPU driver only, NativeAdrenoVm):** one entry per mapping, in a balanced tree (treap). Nothing splits an entry: this driver maps and unmaps whole buffers only, before and now; an overlap is refused as before.
The page-table code is untouched. Order of a free as before: page-table entries cleared and read back, TLB flushed and waited for, then the entry leaves the list, then the memory may go. The lock is still held for the whole call:
what is left inside it is needed there. The array with the old code stays, chosen by the switch when an address space starts.
**Row:** [vmf] every 5 s with a free: buffers, MiB, total and longest time, the lock time of the free calls, verdict. Code -884: the tree did not hold a mapping it was asked to free.
**Separate symptoms:** tree wrong = GPU fault (-804) or -884. sp1 wrong = half-drawn picture or -881.
| Result | Means |
|---|---|
| no presenter off, longest free under about 2 ms, no -804/-884 | the frees were the cause; next: why backboardd holds over 3 GiB |
| frees short, frames still late | another holder of the lock; the [gpu methods] row names it |
| -804 or -884 | the tree: boot again with 17173313527 (tree off, sp1 on) |
| half-drawn picture or -881 | sp1: 77302855671 (tree on, sp1 off) |
**Open, its own bug:** gr2e's GPU fault at 0x0bd55000 (read of an address without a mapping, 14 ms after a free by backboardd, 5 jobs outstanding). This change is not meant to fix it and must not be judged by it alone.

## 24. gr2f-log: catch the fault, change nothing (owner 2026-12-30)
**Plan change (owner 2026-12-30):** NativeMetal (g9) comes now, no more fixes in the Turnip half. sp2-ask is dropped (its code stays on branch log1-sp2-ask, -883 is never reused). log1 stays planned. gr2f-log gets one boot.
**Why:** gr2f faulted at 0x0f44e180, gr2e at 0x0bd55000: both below 4 GiB, where no process has a buffer (app addresses start at 0x100000000). Proven from the code and gr2f's log: we read both halves of the fault address
(SMMU 0x20060 and 0x20064) and print 64 bits; the upper half was non-zero before the fault and 0 at the fault. The log drops nothing. The older idea "freed too early" does not fit these two addresses.
**Image:** gr2f's code, sp1 and erase() ON, + log. amethyst-webkit-lc = 223331743735 = gr2f's 85892790263 + bit 37. No variant with both off (owner: both stay on).
**Slot:** the last 15 blocks of the log window; no text slot ever reached them. Block 0: the raw registers with FAR high and low (read twice), written before anything else, without memory requests, with the storage lock only tried.
Then who had the address (live and freed buffers, + 0 to 7 x 4 GiB), native_adreno_stall_fault (the newer upstream driver's name and layout; ours had none) with every zero upper half, the job's parts, 9 blocks of its words,
the other buffers, the end. Every block has its own checksum and the boot's id. `fault.txt` after the pull.
**Also:** -804 on the screen at once, before -802 and the others; backboardd's exit reason, crash address and shared cache slide; code -885 = the record is not complete (the row says what).
**Normal frames:** one register read more every 100 ms by the watcher's thread; no lock, no row.
| Result | Means |
|---|---|
| ZERO UPPER HALF in a state group or the job's buffer | Turnip wrote that word: the row names place and neighbours |
| ZERO UPPER HALF in another buffer | a descriptor or constant: half written, stale or null |
| not found anywhere, the address + 4 GiB is a live buffer | the shader computed it, or the word changed after the read |
| no buffer at + 1 to 7 x 4 GiB | the low half is wrong too: not a lost upper half |

### Result of gr2f-log (booted 2026-12-30, 22 min): milestone "the toilet is free", for the lock fix only
| | gr2e-on (before) | gr2f-log (after) |
|---|---|---|
| GPU jobs | 8,756 in 8 min | 32,957 in 22 min |
| Safari's GPU process ended by iOS | 2 times | 11 times |
| Longest free of one buffer | 35.7 ms | 6.9 ms |
| Average free call, waiting inside included | 2.9 ms | 0.44 ms |
| Most lock time of free calls | 1.98 s in about 2 s | 0.25 s in 5 s |
| Frames over 1 s late | 3 | 0 |
| Presenter off (-802) | yes, stayed off | never |

- At the first kill (window at t=515 s): 2,522 MiB freed in 5 s, all processes together; free calls held the lock 64 ms.
- Limits: the longest single free is 6.9 ms, the goal was 2 (50 of 151 windows above it). sp1 was on too. Boot check FAIL on 3 missing rows.
  The GPU fault was not seen, that is not a fix. 2 real hangs with the reset on, both recovered (KB-2). 1 fish = 25 fps (owner). KB-16 is open.
- sp1 (owner's name: "fed the wrong food") stays in, no milestone.

## 25. noreset: gr2f-log with the reset before every job OFF (booted 2026-12-30): PASS, log entry only, no milestone
- Image boot-m5-noreset.img (442f6189), 221184260087, 10 minutes, power-off clean. 1 fish 25 fps, 5000 fish 10 fps (owner).
- 1 fish: 38.4 ms a frame, gr2f-log 38.1. GPU 21.0 and 21.3 ms a frame. Both within chance. The reset costs at most about 0.2 ms a frame (estimate from one pair of boots).
- 1 real hang (t=212 s, recovered in 215 ms) in 3,889 Safari jobs; gr2f-log 0 in 5,410 in its first 10 minutes, 2 in 6,816 in the whole boot. Within chance (p=0.42).
- iOS ended Safari's GPU process 9 times (t=410 to 461 s) for memory, with backboardd at 2.3 to 3.9 GiB (KB-16).
- Owner's decision: **the reset stays on for g9a.**

## 26. mem1: the memory limit of Safari's GPU process (KB-12), read 2026-12-30, PLAN ONLY, nothing built
- **Limit (proven):** 300 MB: ActiveSoftMemoryLimit and InactiveHardMemoryLimit of com.apple.WebKit.GPU in /System/Library/LaunchDaemons/com.apple.jetsamproperties.J120.plist
  (we run as iPad7,1). In front it is soft: iOS only ends the process over it when the whole phone is short of memory.
- **What it holds (jetsam reports of noreset):** 303 to 824 MiB at the kill. 265 to 609 MiB of that are kernel buffers mapped into it, 32 to 60 MiB its own pages (first kill: 275 + 43 compressed).
  Two seconds after its start it is already at about 270 MiB of mapped buffers.
- **Counted twice?** Probably not: xnu takes the overlap of both counters off again, and the driver's own count (455 MiB at t=300 s) fits the 504 MiB at the kill. The pages are real, the
  driver wires them. To prove it: one log row with the driver's live MiB next to the kernel's count for this process.
- **Smallest change:** in memorystatus_update() (bsd/kern/kern_memorystatus.c), only for the binary that amethyst_w5c_check_gpu_binary() accepts: active soft limit 300 -> 1536 MB (highest seen: 1,391 MiB
  in gr2f-log). The hard 300 MB in the background stays. Own switch (bit 39), log row, next free code. To check first: that no later call (RunningBoard) sets 300 again, and that the
  binary check works that early in the start.
- **Limits of the idea:** it frees nothing. With backboardd at 3.9 GiB iOS would end a page or Safari itself instead. KB-16 comes first; g9a shows whether it is still there with NativeMetal.
