# Plan: G7d, keep the GPU on and hand it to NativeAdreno. 2026-11-28. Decisions taken (section 5); host-only study started; nothing built

Done before it: G7a logging, G7b 510 MHz, G7c 763 MHz (all PASS). Owner decisions that bind this stage (PLAN-gpu-G7.md section 6): the SMMU
replaces the per-write guards in G7d only; the old guards stay behind `amethyst-gpu-guards=1`; the trust cache gains only the add-on's hashes,
logged (owner 2026-11-28: the new path only with `amethyst-gpu-guards=0`). **First step is a host-only study: no image, no phone.**

## 0. One thing to be clear about: what the SMMU does and does not replace
- The SMMU limits **what the GPU can reach in memory**: only pages mapped in its context. It does that for any work a client submits.
- It does **not** limit what the **kernel driver** writes to registers. Our guards check CPU writes against closed lists; after G7d those writes
  are trusted driver code (NativeAdreno), checked by reading it, not at run time.
- What a submitted command stream can write inside the GPU is limited by CP_PROTECT (47 writes in hw_init) and the secure-mode exit.
So G7d trades run-time checks of our writes for review of NativeAdreno's writes. The study must list them.

## 1. What is known now (quick read, not the study)
- `native_adreno_publish` (NativeAdrenoPublish.cpp) wants a live VM, submit object, ring, clock, timer, device info and address sizes. Our chain
  leaves a VM, ring and a started CP; it has no submit object or timer attached, and forces NativeAdreno's BO pool off.
- publish switches page tables per process (TTBR0 writes into the GPU's SMMU bank) and starts a hangcheck thread. a8xx has no hang recovery.
- Our archive (G7c) holds NativeAdreno's memory, VM, ring and context code, **not** publish or the user client.
- Our chain ends by releasing GX and powering the GPU down. G7d must not do that.
- **No temperature is read or logged anywhere.** GX has been on about 3 s per boot so far; G7d leaves it on for the whole boot.
- Drivers are at 26c1da7, the revision the add-on (2026-11-19) was built against. (correction 2026-11-28, PLAN-gpu-G7e.md section 2: that is the drivers/Adreno740 checkout; the GPU archive has always compiled NativeAdreno **5e2b23e** from .scratch/gpu-src, two commits before 26c1da7. G7e-0 moves the archive to 26c1da7.)
- Trust bundles, checked on the host: owner-trust.bundle = one new module with **2 entries** (cdhash ac372c31.., c09bf0ba..) in front of the
  original two modules, byte-for-byte unchanged. Which add-on files the two hashes belong to is not yet checked.
- The kernel already has the add-on mount hooks (native_gpu_addon*, sheng-gpu-addon=1); adt-add-gpuaddon.py and pack-log.py add the payload.

## 2. Study (S), host only
| # | Question | Done when |
|---|---|---|
| S1 handoff | Exactly what state publish and the user client expect, against what our chain leaves (GMU, OOB request, ring pointers, fences, VM, pool, submit, timer, IRQ off). Reuse our state, or let NativeAdreno bring up after G5-level steps? | a table, with the chosen design and every function to link |
| S2 writes and limits | Every device write after publish (file, register, when): submit, TTBR0 switch, hangcheck, memory maintenance. Context banks, stream IDs, CP_PROTECT coverage, GMU pool reach | the list; anything outside the SMMU and CP_PROTECT is named |
| S3 trust cache | Which add-on files give ac372c31 and c09bf0ba; a pack-time check "owner bundle = original + exactly these" ; how the boot logs them | both hashes matched to files, or a stop |
| S4 add-on and boot args | NGPUADD2 contents, mount path, ADT property, sandbox grant naming backboardd, seed CA keys; command line room | checklist with our tree's status |
| S5 temperature | Can a GPU temperature be read read-only (TSENS) on this phone? Sources, address, risk | a read proposal, or "not available" |
Output: REPORT-g7d-study and a revision of this plan. No code that runs on the phone.

## 3. Stages after the study (each one logged image, its own approval; sizes may change with S1)
| Stage | Content | PASS |
|---|---|---|
| G7d-1 | G7c's chain, then **no power-down**: GX stays on, idle; periodic health (and temperature, if S5 finds one) in the log | home reached, 10 minutes with no fault, owner: not hot |
| G7d-2 | submit object, timer, BO pool; an **in-kernel** client (upstream's mode 17 test), no publish | all steps pass, fences, no SMMU fault |
| G7d-3 | `native_adreno_publish`; hangcheck; nothing in user space opens it yet | service registered, system as before |
| G7e | accelerator for Metal discovery | discovered; system as before |
| G7f | add-on + trust cache (2 hashes, logged) | backboardd composites on the GPU, picture correct |

## 4. Rules for all of G7d
- **`amethyst-gpu-guards=0` is the only way into the new path.** Absent (or any other value) = G7c behaviour: the guarded chain with power-down,
  nothing of G7d runs. Every G7d image keeps this fallback.
- A GPU fault or hang: no retry, no restart; log it, stop submitting, leave the system on the CPU display. Reboot to try again.
- Images stay local. Nothing from the add-on, firmware or trust bundle goes into git.

## 5. Owner decisions (2026-11-28)
1. 264 MHz while GX stays on (no `amethyst-gpu-level`; 510/763 only for short tests).
2. The new path only with `amethyst-gpu-guards=0`; leaving it out = G7c behaviour (the safer default).
3. The visible-frame test stays in G7d-1 and is dropped from G7d-2 on.
4. A temperature reading and a stop value if S5 finds a safe read; otherwise G7d-1 is a 10-minute run the owner watches.
5. The existing owner-trust.bundle is approved once both hashes are matched to add-on files; asked again before G7f.
Study rules: up to 2 Sonnet subagents, read-only research in their own worktrees; handoff design, proofs and commits by the main model (Opus).

## 6. Study result (REPORT-g7d-study-2026-11-28.md) and the G7d-1 build plan. NOT built
**G7d-1, only with `amethyst-gpu-guards=0`** (absent = G7c exactly). Logged image only. Mode 22 chain at 264 MHz (no level arg), frame test kept.
1. Before any GPU work: map tsens1 TM read-only, uncached; read sensors 4 and 5 once with a log line before the read (a bus hang names it).
2. After G6c's frame and read-back: report G6c and restore the console **then** (today that happens after the power-down), screen "G7D HOLD".
3. Hold, instead of release + slumber: every 1 s read GMU health (AO, INTR_INFO, SYSRESET, HFI), GX status, RBBM status, SMMU FSR/GFSR,
   both temperatures. Reads only, all on today's allowed-read lists: **no new device store in G7d-1.** Log a row every 30 s; screen row every 5 s
   ("GPU 54.3 C 54.0 C T+120 S").
4. Stop -> the proven release + slumber: a fault bit, GX lost, a temperature >= 75 C (10 C under Linux's passive trip), an invalid or impossible
   reading (< 0 or > 125 C) for 3 s in a row, or 600 s elapsed. Each stop logged with its reason; verdict 1 only for the 600 s end.
5. If the first temperature read is invalid: no hold; the boot behaves like G7c plus a "NO TEMPERATURE" line (then decision 4's watched run
   needs a new image without the temperature stop: asked then).
Host: chain cases for each stop reason, guards absent/1/0, no store during the hold (device hash equal to G7c's up to the hold), mutants.
Boot args: drop amethyst-gpu-level=6, add amethyst-gpu-guards=0 (same length, 986 bytes). Hold time, interval and 75 C are compiled in.
Address confirmed on the phone (tsens1@c229000; Android gpuss-0/1 52 C at idle). Owner sees: G7c's screens, then "G7D HOLD" with temperature rows for 10 minutes, then the power-down lines and home. Watch the phone too.

## 7. G7d-1 as built (2026-11-28): built and proved, NOT booted
As section 6 with a **70.0 C** stop (owner). Changes found while building: (a) the Home press waits for the GPU verdict, so the bring-up publishes 1
when the hold starts (the final verdict replaces it); (b) the boot's GPU verdict is the hold's ("g7d verdict="), since the frame's verdict would
otherwise hide a fault in the hold. Command line 987 bytes.

## 8. G7d-2 plan: the in-kernel test client (PLAN ONLY, not built; needs the G7d-1 log first)
Basis: upstream mode 17 steps 2, 4, 5 (GpuPowerProbe.cpp:1063-1075, 1423-1460), **without step 3 (publish)**: the client core
(NativeAdrenoUserClient: open(abi, vm, submit, ring, ...), allocBo, mapBo, cpuMap, submit, waitFence) runs directly in the kernel on the kernel VM.
No IOService, no hangcheck thread, nothing in user space can reach it.
- Only with `amethyst-gpu-guards=0` (absent = G7c); 264 MHz; no visible frame (decision 3); RTC placeholder `0000000000-0000000000` in (998 bytes).
- Order after G6b's fill: NativeAdrenoSubmit attached to our VM and ring; NativeAdrenoTimer on CP_ALWAYS_ON_COUNTER (reads); one client core;
  round 1 and round 2 (2 system BOs each: IB and target; map, CPU map, an IB of three CP_MEM_WRITEs, submit, wait, check, close = slot reused);
  a burst of 32 submissions, then one wait: all 32 words. Then G7d-1's hold (temperature stop) for the rest of the 600 s, then the power-down.
- **New device writes, all from NativeAdreno** (study S2): CP write pointer per submit; SMMU TLB invalidations + sync on BO unmap/free
  (kernel VM); stall handling (TLBIALL + write pointer again at 50 ms, GBIF halt at 200 ms). No SMC, HFI, clock or power write.
- Link: NativeAdrenoSubmit, Timer, UserClient core, Client into the GPU archive; NOT NativeAdrenoPublish. To check while building: that the core
  compiles without the IOService/IOUserClient parts.
- Host: the chain test's CP model must follow CP_INDIRECT_BUFFER through the GPU page table and run CP_MEM_WRITE; fences in order; a stall model.
  This is the largest piece of work.
- PASS: round 1 and 2 checks, burst 32/32, fences in order, no SMMU fault, then the hold as G7d-1. Verdicts -180..-189 (to be fixed in the build).

### Decisions for the owner
1. **Fence on the driver's writes.** Recommend: the adapters our chain already passes to NativeAdreno (ring writes, SMMU MMIO) enforce a closed
   list of register offsets (write pointer; the GPU bank's TLBIASID/TLBIVA/TLBIALL/TLBSYNC; the GBIF halt only if decision 2 allows it), values not
   checked; anything else is refused, logged and stops the test. Alternative: audit only (count and log every offset, refuse nothing).
2. **Stalls.** Recommend: a job stuck for 50 ms stops the test (clean stop, no GBIF halt). Alternative: allow NativeAdreno's own stall handling
   (TLBIALL + write pointer again, then the GBIF halt).
3. **After the test:** recommend keeping G7d-1's hold (temperature stop, 600 s). Alternative: power down right after the test.
4. **Size:** recommend upstream's two rounds + the burst of 32. Alternative: round 1 only first.
5. **RTC: decided (owner, 2026-11-28): yes.** The G7d-2 build includes the re-learnable offset (2145995) and carries the zero placeholder;
   its first stamped boot learns the offset, `boot-stamped.py --offset` uses it after that.

## 9. G7d-1 on hardware (2026-11-28, logs/m5-gpu-g7d1): PASS
GX held 600 s at 264 MHz after a clean frame; reads only. TSENS first 43.0/42.6 C, max 54.8/54.8 C (iOS start), then 42.6-44.9 C; the two
sensors within 0.8 C at every row (numbering confirmed); gx 0, rbbm 1, fsr 0x400 (format field), gfsr 0 throughout; "stop: time after 600 s";
power-down; g5f..g7d verdict 1; Home pressed at 124 s (gate opened at the hold); log 853 s, 0 write errors. Owner: phone not hot.
RTC: counter 7366 after the forced reboot, clock=-158 (the old compiled floor; fixed in 2145995 for the next image).

## 10. G7d-2 as built (2026-11-28): built and proved, NOT booted
Owner decisions 1-4 as recommended (offset fence, 50 ms clean stop with no bus halt, the hold after, the full test); decision 5 the RTC placeholder.
- With `amethyst-gpu-guards=0`: after G6b's fill (no frame), NativeAdrenoSubmit + Timer on our VM and ring, then three client cores straight on the
  kernel VM (no publish, no IOService, no hangcheck thread): round 1, round 2, a burst of 32 (upstream mode 17 steps 2, 4, 5); then G7d-1's hold.
- Fence (AmethystGpuG7d.h ag7e_*): GPU write pointer 0x201c; SMMU bank 0 TLBIASID 0x20610, TLBIVAL 0x20620 (64-bit), TLBSYNC 0x207f0. Enforced
  in g5eStore (ring) and g5bwWrite32/64 (SMMU), the only two paths. Timer reads 0x8e7/0x8e8 only.
- Stall: the driver's clock reads 0 (its stall handling needs now != 0); each wait is bounded by 2500 polls x 20 us = 50 ms; a stuck job stops the
  test with no further wait, then G4f's clean stop. A refused write, GX loss: clean stop. Wrong words: power-down, no hold.
- Found by two read-only research agents (Sonnet) and checked in code: the client core builds without NativeAdrenoPublish (+4 objects, +1 import
  proc_selfpid); G5b's closed guard would have refused the driver's unmap TLBIVAL and poisoned the kernel VM.
- Host: the CP model follows CP_INDIRECT_BUFFER through the VM's mapping records (permissions, physical span, a page-table leaf) and writes the
  framed fences; the expected writes appear exactly: 34 write pointers, 6 TLBIVAL, 6 TLBSYNC.

## 11. Command-line space before G7d-3 (998/1000). PLAN ONLY
Measured groups: display `offline-*` 230 bytes (10 args, read in NativeLegacyDisplay.cpp and the display probe); touch stages 176 (7);
diagnostics 129; home press 44. G7e/G7f will need about 35 more (`sheng-gpu-addon=1 sheng-gpu-irq=0`).
1. **Display preset (recommended first, about 200 bytes):** `offline-legacy=1` stands for today's nine offline-legacy-* values and
   offline-mobile-graphics-load=1 (unchanged since display6). One helper replaces each PE_parse_boot_argn("offline-legacy-X") with "the arg if
   given, else the preset value when offline-legacy=1". Host check: every value read equals today's. Its own boot with nothing else changed.
2. **Touch preset (about 150 bytes):** `amethyst-touch=1` for snapshot=2, dma-preflight=1, loopback=1, goodix=1, events=2, sheng-touch-hid=1,
   home-touch-gate=3, the same way. Later, if needed.
3. Not recommended: dropping `-enable_kprintf_spam` (21 bytes): it puts kprintf lines (initialize_screen, etc.) into the log we read.
Decision for the owner: approve 1 (as its own image and boot before G7d-3), and whether 2 should follow.

## 12. G7d-2 on hardware (2026-11-28, logs/m5-gpu-g7d2): PASS
Stamped boot; unixnu_build.py check g7d2: PASS. Client test: rounds 4/4 + 4/4 (fences 7, 8), burst 32/32 (fence 40); driver writes wptr 34,
TLBIVAL 6, TLBSYNC 6, refused 0 (as the host model); hold 600 s, GPU 48.5 C first, max 59.9/60.3 C during iOS start (owner: phone warm from
gaming before boot), then ~45 C; Home at 137 s; log 672 s, 0 write errors. RTC learned: amethyst-rtc-offset=1795839970-0000016965.
Owner: "Booted stamped; reached home at 137 s; G7D HOLD with temps showed over the UI, then G7D DONE CODE 1, MAX 59.9/60.3 C (phone warm from
gaming before boot). Missed the G7D2 OK line on screen. First GPU jobs from NativeAdreno: rounds 4/4 + 4/4, burst 32/32."

## 13. Display preset (owner approved, 2026-11-28): built, NOT booted (REPORT-boot-m5-g7d2p-2026-11-28.md)
offline-legacy=1 replaces seven args; 842 bytes. Image boot-m5-g7d2p-2.img = G7d-2 + the preset only. Touch preset: not yet (owner).

## 14. G7d-2p on hardware (2026-11-28, logs/m5-gpu-g7d2p): PASS. The display preset and the learned RTC offset work
unixnu_build.py check g7d2p: PASS. Clock by offset + counter 18266 (floor 16965) = 09:30:36 UTC; client test as G7d-2; hold 600 s, max
57.2/57.6 C; Home at 122 s; log 939 s, 0 write errors. Owner: "Unstamped --offset boot; UTC 09-30-36 BY OFFSET, matched real UTC; display normal, home at 122 s; G7D2 OK CODE 1, R 4 4 BURST 32/32; hold to G7D DONE CODE 1, MAX 57.2/57.6 C."

## 15. amethyst-gpu-hold=<seconds> (owner, 2026-11-28): in the source, in no image yet
Default 600; 30..1800 accepted; any other value is refused with a log line and 600 is used. Read only on the amethyst-gpu-guards=0 path.
Host: hold-short (60 s, verdict 1), hold-too-short (5: refused, 600 s); mutants: the argument ignored, a hold below 30 s accepted.
On an image it costs 21 bytes of command line when given (842 now).

## 16. G7d-3 plan: publish NativeAdreno (no user-space client yet). PLAN ONLY, not built
After G7d-2's in-kernel client test passes, `native_adreno_publish(vm, &gSubmit7, gRing, clock, &gTimer7, &gInfo7, ias, oas)` registers
the NativeAdrenoGpu service. Nothing in user space opens it in this stage (Metal discovery needs the accelerator, G7e).
What publish adds (study S2, the agent reports, checked in code):
- IOService NativeAdrenoGpu on the platform, its AGXDeviceUserClient class, a hangcheck thread (every 500 ms: RAM fence read; on no progress
  8 GPU register reads; no restart hook, so a hang is only counted), a mailbox thread; table switching mode 1 (stores a callback only).
- No new device write at publication itself in mode 1 (mode 2 needs the CP-aperture SMC, which we never make).
- NativeAdrenoPublish.o has static initializers (its OSMetaClass constructors); the archive rule forbids them.
- Hangcheck register reads go through the ring's read callback (our closed read list): refused reads make its progress check return false
  (counted, no write), they do not poison the ring (that is only the stall snapshot, which needs now != 0).
PASS: service registered, publish stats sane, hangcheck running with 0 hangs, then the hold; the home screen as before.

### Decisions for the owner
1. **Static initializers:** recommend the repo's pattern (as for the display, HID and keystore objects): strip __mod_init_func from
   NativeAdrenoPublish.o, globalize its init symbol and call it from our probe once IOKit is up, just before publish.
2. **Driver clock after publish:** recommend keeping the zero clock (no stall handling; every wait bounded at 50 ms). It caps user-space waits
   at 50 ms, which matters only from G7e on; revisit there.
3. **Test through the service:** recommend repeating rounds 1-2 + the burst through the published service (newUserClient(kernel_task),
   externalMethod, clientMemoryForType), as upstream mode 17 did, after the direct-core test. Alternative: publish only.
4. **GX after publish:** recommend the hold (temperature stop, amethyst-gpu-hold seconds), then the usual power-down even though the
   service stays registered (nothing uses it in G7d-3; afterwards it is marked unusable). Alternative: GX on for the whole boot, with only
   the temperature stop.
5. **Fence after publish:** recommend keeping the offset fence for the rest of the boot; TTBR0 writes (process switches) stay refused until
   G7e decides how user-space clients get their own address space.

## 17. G7d-3 built (2026-11-28): one logged image, NOT booted
Owner decisions 1-5 as recommended (strip + explicit constructors in the display probe's OSMetaClass window; zero clock; rounds repeated
through the published service; hold for amethyst-gpu-hold then power-down; fence kept). Added on review:
- The service keeps the probe's clock for the boot, so G7d-2's per-call poll counter could not bound later waits: g7fIdle bounds each wait
  itself (ag7f_idle_poll: 2500 polls or 50 ms, a 5 ms gap starts a new wait).
- gG7fClosed: set after the hold (or at a clean stop); from then on every driver access (ring read/write, AHB fence status, timer, SMMU
  read/write) is refused without touching the bus, for the service that stays registered.
- Publication finds no board context (nothing calls NativeAdrenoGpuContextBringup; checked by the builder): table switching off.
Host: the stand-in for AmethystGpuPublish.cpp runs the same rounds through the client core's dispatch() with the service's clock (the real
file needs IOKit and is not host-run). New cases service-publish/-stuck/-wrong; the wait bound unit test; 14 mutants.
Archive libAmethystGpuG7d3.a 0e34de1b3430f708 (chain --no-cache: 163 fault runs, 158 mutants; 275 imports, reviewed list
gpu-g7d3-imports.txt). Image ~/unixnu/boot-m5-g7d3-2.img sha256 91aaf389194246978fa17942ae0be2f47986d77065ec75f953d46f901221235f, 842-byte command
line (= G7d-2p). Report: ~/unixnu/REPORT-boot-m5-g7d3-2026-11-28.md.

## 18. G7d-3 on hardware (2026-11-28, logs/m5-gpu-g7d3): PASS
unixnu_build.py check g7d3: PASS. Unstamped --offset boot: counter 28287 -> 12:17:37 UTC (owner: "UTC 12-17-37 BY OFFSET", correct).
G7d-2's direct test as before (refused=0 code=1); publish status 0, service 1, switching e00002d8 (kIOReturnNotReady: no board context, as
planned), 107 steps, 3 client cores opened and closed; through the service: rounds 4 4, burst 32, fences 41 42 74, waits 1 stopped 0;
driver writes wptr 68, TLBIVAL 12, TLBIASID 0, TLBSYNC 12 (= twice G7d-2), refused 0. Hold 600 s at 264 MHz: first 43.4/43.8 C, max 55.2/55.2 C
(iOS start), 41-42 C from 150 s; gx 0, rbbm 1, gfsr 0 at every row; power-down 12/12, service closed; g5f..g7d3 verdict 1. Home at 121 s.
Log 708 s, 0 write errors, 0 crash reports. Owner screen: G7D2 OK CODE 1, G7D3 OK CODE 1, hold to DONE CODE 1.
Not seen: no hangcheck statistic line is logged by this build (the thread runs silently; 0 hangs is not directly shown).
