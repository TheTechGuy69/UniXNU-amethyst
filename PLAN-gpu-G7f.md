# Plan: G7f, the Metal add-on and its hashes in the trust cache. 2026-11-29. PROPOSED (owner decisions in section 5); nothing built

Starting point: G7e-1b PASS (milestone/g7e1b-accelerator, db9221b). AGXAccelerator is registered with the three properties; 9 processes ask for
MetalPluginName; backboardd opens type 1 and is refused; 600 s hold with 1199 hangcheck ticks, nothing hung. G7f is the **trust-cache change**
(PLAN-gpu-G7.md section 0) and the first time user processes put work on the GPU.

## 1. What we have (host, checked)
| Item | State |
|---|---|
| Add-on | ~/unixnu/gpu-addon/asteroids-metal.addon 2d9c3790.. (unixnu bd4766ae, NativeAdreno 26c1da7 = our archive since G7e-0). 6 files, 2 Mach-O. Outside both repos; never committed or uploaded |
| Owner trust bundle | owner-trust.bundle 9f3e6ef7.. = 1 new module (2 entries) + the original static bundle's two modules byte-for-byte (7416ca4f..), REPORT-g7d-study S3 |
| The 2 hashes | ac372c31.. = NativeAdrenoMetal.bundle/libvulkan_freedreno.dylib; c09bf0ba.. = NativeAdrenoMetal.bundle/NativeAdrenoMetal (recomputed independently) |
| Delivery | pack-log.py `--gpu-addon` (NGPUADD2 -> Payloads/kernel.macho.gpuaddon, ADT GpuAddon via adt-add-gpuaddon.py), `--owner-trust`; kernel installs to /private/var/ngpu and mounts over /System/Library/Extensions only with `sheng-gpu-addon=1` |
| Command line | 842 bytes now; + `sheng-gpu-addon=1 sheng-gpu-irq=0` = 877 (warn 980, limit 1000) |
| Sandbox grant | NativeSandboxGrantProcess = backboardd (exact name; the V47 "*" lesson), already registered since G7e-1 |
| Open from S4 | a stale /private/var/ngpu on the persistent Data; the grant's exact matching |
| Not yet | user opens (refused by design), table switching (publish finds no board GPU context object, so no process can get an address space: `switching e00002d8`), stall handling (zero clock) |

Upstream on this phone (scripts/log/WORKING-BOOT.md V45-V52): the add-on installs only with sheng-gpu-addon=1 (V45/V47); backboardd composites on
the GPU once the grant names it (V48); the screen stays black until the seed's three CAEnable*Compression keys are false (V49/V50); with the CPU copy
the picture is right but slow, ~5-6 fps (V50); stalls happen and the driver's kick recovered all 24 of them in 326 s (V52).

## 2. Stages (one change per boot; each one logged image, --offset, its own approval)
| Stage | Content | PASS |
|---|---|---|
| **G7f-0** delivery + trust | G7e-1b + add-on payload + owner-trust.bundle (pack-time check, section 3) + `sheng-gpu-addon=1 sheng-gpu-irq=0`. Opens stay refused | add-on installed (6 files, mounted), both hashes logged as present in the loaded trust cache, the plugin bundle loads in at least one asker with no `cdhash not in trust cache` for it, open refused, CPU path, hold PASS as G7e-1b |
| G7f-0b host study | how to hand our GPU context to publish as the board context object (table switching mode 1: TTBR0 writes into CB0); the exact new device writes; SQE refusal of CP_SMMU_TABLE_UPDATE from a user IB | a table of writes and a design; a stop if the handover cannot be done without a second bring-up |
| **G7f-1** first client | accelerator forwards opens to native_adreno_new_user_client **for backboardd only** (others still refused); table switching on; write fence widened per decision 4; clock per decision 5; GPU on for the whole boot (no power-down), temperature watch kept | backboardd opens, composites on the GPU, 0 SMMU faults, 0 hangs (or every stall recovered), picture correct (owner), max temperature logged |
| G7f-2 all clients | the backboardd-only filter dropped (SpringBoard, Preferences, Spotlight as V52) | as G7f-1, crash list compared with G7e-1b's |

The display stays the CPU copy (slow). The GPU presenter and 120 Hz are G8.

## 3. Trust cache: pack-time check and boot log (owner decision 2 of PLAN-gpu-G7.md)
- Before packing: parse owner-trust.bundle and the original static bundle; build stops unless owner = one new module of **exactly** {ac372c31..,
  c09bf0ba..} + the original's modules byte-for-byte, **and** the two hashes are recomputed from the add-on file being packed. Both hashes and
  the three bundle sha256s go into the build log, the report and stages.toml expect lines.
- At boot: one line naming the trust-cache module count and whether each of the two hashes is present (read only, no change to AMFI).
- The image then contains a changed trust bundle: local only, as every image (never shared or uploaded). The milestone note says which bundle.

## 4. Risks
- a8xx has no hang recovery: a real hang (not a stall) means a reboot. The hold's temperature stop (70.0 C) stays.
- With live clients the GPU cannot be powered down at the end of the boot: GX stays on until reboot.
- User IBs run on the CP: bounded by the per-process page table (SMMU) and CP_PROTECT (47 writes); the SQE's handling of a user
  CP_SMMU_TABLE_UPDATE is unverified (G7f-0b).
- Stale /private/var/ngpu from a later or earlier add-on on the persistent Data partition.
- Black screen if the seed's CAEnable*Compression keys are not false (check seed-skipsetup.packed on the host before G7f-1).

## 5. Decisions for the owner (recommendation first)
1. **Split:** G7f-0 (delivery and trust only, opens refused) as its own boot, then the G7f-0b host study, then G7f-1. Alternative: G7f-0 + G7f-1 in one boot.
2. **Trust cache (asked again, as S3 required):** use owner-trust.bundle 9f3e6ef7 = original + exactly ac372c31 / c09bf0ba, with the section 3 check
   and logging. Alternative: build our own bundle from the original + the two recomputed hashes (same content, our own tool).
3. **First client:** backboardd only in G7f-1, all clients in G7f-2. Alternative: everyone the sandbox allows from G7f-1.
4. **Writes after publish (G7f-1):** widen the fence to what the driver needs and nothing more: TTBR0 of CB0 (table switch), and stall stage 1
   (TLBIALL + write pointer again). The GBIF halt (0xf114, stall stage 3) stays refused and logged. Alternative: no fence after publish (upstream: SMMU only).
5. **Clock (G7f-1):** give the service a real clock so stalls are kicked (V52 needed 24 kicks in 326 s; with the zero clock a stalled frame is never
   recovered). Alternative: keep the zero clock (waits capped at 50 ms, no kicks) and accept stuck frames.
6. **End of boot:** GPU on until reboot; at 70.0 C the service is closed (every driver store refused, clients get errors) and logged, no power-down
   while connections exist. Alternative: at 70.0 C request a reboot.
7. **Stale /private/var/ngpu:** G7f-0 logs what the install found and replaced; a host read of the kernel's install code first, and if it does
   not overwrite, the image clears the folder before install. Alternative: the owner wipes it from Android before each add-on change.

## 6. Owner decisions (2026-11-29): all seven as recommended. G7f-0 built (one logged image, NOT booted)
- Pack-time check: scripts/log/check-owner-trust.py (pins add-on 2d9c3790, owner 9f3e6ef7, original 7416ca4f; recomputes both CodeDirectory
  hashes from the add-on; owner = 1 new module of exactly those two + the original 2 modules byte-for-byte, 2554 Apple entries). Run by
  build-gpu-g7f0.py and again by build-g7f0.sh before packing.
- Boot (read only, AmethystGpuTrust.cpp, G7f-0 archive only): pmap_lookup_in_static_trust_cache for both hashes, an Apple control (original
  module 1, entry 0) and an absent control; the kernel's add-on counters and mounts. Verdict g7f0 (-210..-216), end screen `G7E OK CODE 1 T 1`.
- Image: build-routea.sh GPU_ADDON / OWNER_TRUST (unset = unchanged); boot args = G7e-1b + sheng-gpu-addon=1 sheng-gpu-irq=0 (nothing in this
  image reads sheng-gpu-irq; kept as planned).
- Decision 7 on the host: the kernel's install (zzy-native-gpu-addon-mount.patch) rewrites every add-on file whose content or mode differs and
  creates missing folders; it deletes nothing. Data here is the RAM seed (sheng-data-persist=0) and the seed holds no /private/var/ngpu (0
  occurrences), so every boot installs fresh: expect written 6, same 0. Revisit if Data becomes persistent.
- CA keys (before G7f-1): the seed seed-skipsetup.packed holds 4 property lists with the three keys (mobile and root backboardd and
  .GlobalPreferences, as its manifest lists), all 12 values false (host scan of the raw APFS data, heuristic: paths not readable on Linux).
- Built 2026-12-02: boot-m5-g7f0.img a9ec10cf, archive cb9a0057 (41 objects, 295 imports), chain --no-cache 25 values / 177 fault runs / 184
  mutants; args 876 bytes. Seed CA keys re-read from seed-skipsetup.packed 7796d4fc: 4 property lists, 12 values false, no other copies.

## 7. G7f-0 booted (2026-12-02, logs/m5-gpu-g7f0, --offset): PASS (check g7f0)
- Trust: apple 20001 vulkan 20001 metal 20001 absent 0 (both add-on hashes found as type 2, owner module); 3 external trust cache modules loaded;
  0 "not in trust cache" lines. Add-on: files 6 written 6 same 0 failed 0 error 0; mounts extensions 5/0, daemons 1/2, wallpaper 1/2. g7f0 verdict=1.
- Accelerator: 78 property reads, MetalPluginName 6; opens refused 278 served 0 (G7e-1b: 1). The jump means clients now get past plugin
  discovery and try to open (inference: no log line names the plugin loading). Hold 600 s, 1199 ticks, 0 hangs/faults, 0 timeouts in the hold
  (3 before = 3 service pauses), max 53.6/54.0 C. Home at 129.9 s. 0 crash reports. Owner: end screen G7E OK CODE 1 T 1 R 78 HC 1199, home.
- Clock WRONG: shown UTC 12-36-46 (log: offset 1795839970 + counter 115836 = 2026-11-29 12:36:46) at real 2026-12-02 ~10:01:43 UTC, i.e.
  2 d 21 h 25 m slow (not 2 h 35 m ahead: the date was also wrong). Cause: the PMIC RTC counter restarted about 2026-12-01 01:50 UTC (115836 s
  before the boot; G7e-1b on 11-29 read 102844 and was right to ~90 s), the second restart seen (the first: between G7c and G7d-2 on 11-28).
  The kernel's floor check (counter < learned floor 16965 -> -158) missed it because the new counter had passed the floor. What resets the
  RTC is not known (PMIC power loss / a forced reset; rtc-learn.py notes 7366 after a forced reboot). Fix: boot-stamped.py --offset raises the
  floor in the copy to now - offset - 300 s, so a restarted RTC is refused (-158, clock not set) instead of setting a wrong time (checked on
  the G7f-0, G7e-1b and G7d-3 numbers: refused / set / set). The saved offset is stale: next boot stamped, then rtc-learn.py LOG --save.

## 8. G7f-0b study done (REPORT-g7f0b-study-2026-12-02.md); G7f-1 plan (backboardd). PROPOSED, nothing built
Study result: no stop. publish's "board context" is a file-static only NativeAdrenoGpuContextBringup sets; our G5b context (guarded io) is
handed over by globalizing that one symbol at archive time. Table mode is 1 here (no SCM aperture call), so the ring never sends a table
update; the new writes are CB0 TTBR0, TLBIALL and fault cleanup (study section 3).

G7f-1 = G7f-0 +
1. Handover: NativeAdrenoGpuContext.o with `__ZL17board_gpu_context` globalized (checked: only that binding changes); the publish glue sets
   it to gGpuContext before native_adreno_publish. Expect `switching 0`, table mode 1.
2. User-IB table-update self-test (study section 4) before the first open; a changed TTBR0 = stop, opens stay refused (own verdict).
3. AGXAccelerator::newUserClient forwards to native_adreno_new_user_client when proc_selfname is exactly "backboardd"; every other opener refused
   and counted as now.
4. Fence after publish (decision 4 of section 5): + CB0 TTBR0 (64-bit; ASID 2 = exactly the kernel root recorded at publish, ASID >= 16 =
   4 KiB-aligned root below 2^40), + TLBIALL, + fault cleanup per decision 4 below. GBIF halt refused and logged. Every refusal logged.
5. Real clock for the service (mach_absolute_time, us), waits as the driver's; stalls kicked (section 5 decision 5).
6. GPU on until reboot; 70.0 C closes the service (every store refused, clients get errors), no power-down while connected (decision 6).
7. Log every 60 s: opens served/refused, live VMs, table switches [0..7], submits, fences, stalls/kicks, hangs, SMMU faults (FSR/FAR),
   fence refusals, temperatures; per-job TTBR0 read-back mismatches.
8. Boot STAMPED (the saved RTC offset is stale, section 7), then rtc-learn.py --save. Command line unchanged (876 bytes).
PASS: switching 0 mode 1; self-test TTBR0 unchanged; backboardd opens (served >= 1), composites on the GPU, 0 SMMU faults, 0 hangs (or
every stall recovered), 0 fence refusals, picture correct (owner), max temperature logged. Expect slow (CPU copy display, ~5-6 fps as V50).

## 9. Decisions for G7f-1 (recommendation first)
1. **Handover:** globalize the static symbol in the pinned object (source unchanged, checked). Alt: a setter commit in drivers/Adreno740 (new pin).
2. **Table mode:** 1 (CPU writes TTBR0, GPU idle). Alt: mode 2 (needs the SCM aperture call we do not make, plus checkCpSwitch): later stage.
3. **User CP_SMMU_TABLE_UPDATE:** the on-device self-test with the kernel's own table + per-job read-back. Alt: first a host disassembly of
   gen80300_sqe.fw (mesa afuc; download + build, gen8 support unknown), no device test.
4. **Fault cleanup writes (FSR write-back, CB_RESUME TnR):** allow, so a fault ends cleanly and is logged. Alt: refuse (a fault stays latched,
   the next table operation fails its bank proof and poisons the service).
5. **RTC:** G7f-1 boots stamped and re-learns; the host restart check (boot-stamped.py) stays. Alt: also a kernel fallback to the stamp when both
   offset and stamp are given (code change in this image).

## 10. G7f-1 decisions (2026-12-02): all five as recommended. Built (one logged image, NOT booted)
- boot-m5-g7f1.img b1ec2163, archive c1bc824e; chain 25 / 188 / 209 --no-cache; args 896 bytes (+ amethyst-gpu-live=1). REPORT-boot-m5-g7f1-2026-12-02.md.
- Gate: amethyst-gpu-live=1 (absent or other = G7f-0 exactly; the old 177 chain runs unchanged). AmethystGpuLive.cpp (handover, self-test,
  forward, counters); the accelerator forwards only exact "backboardd" once forwarding is on. Self-test failure modes: accepted -222 (no
  forward, G7f-0 hold), stuck -223 (clean stop, no hold), setup -224. Live verdict -225..-229 (AmethystGpuG7d.h).
- The stall stage 3 GBIF halt stays refused: a stall over 200 ms closes the fence for the boot (-227).

## 11. G7f-1 booted (2026-12-02, logs/m5-gpu-g7f1, STAMPED): check g7f1 PASS; partial in substance
- Clock: stamp 1796217501 = 2026-12-02 13:18:21 UTC, date and time right (owner). New offset learned: 1796089852-0000127649.
- Handover 0, switching 0, mode 1; self-test ignored (TTBR0 kept 001000098eb99000, kernel 000200096bc57000): the SQE does not take
  CP_SMMU_TABLE_UPDATE from an IB on this firmware. Fence: ttbr0 3, tlbiall 1, refused 0.
- backboardd (pid 51): 3 opens served (of 10053 forwarded calls; 10050 refused by the driver = progress markers and type-1 IOGPU opens),
  70 user jobs between ~60 and ~120 s, 1 never completed (submits 139 completed 138), one stall stage 1 (TLBIALL + write pointer), no stage 3,
  13182 zero-timeout polls; backboardd[51] flagged for 45199 CPU wakeups in ~72 s. No GPU work after ~120 s.
- 144.7 s Home press; 148.5 s backboardd AND SpringBoard respawned (runningboardd "backboardd respawn"). No backboardd crash report, no exit
  reason, no 0x8badf00d line: cause not in the log (inference: blocked on the stuck job, then killed without a corpse).
- The new backboardd (pid 244) read MetalPluginName but made no open at all (forwarded flat after 120 s): GPU unused for the rest of the boot.
  Picture as before (CPU copy) per owner. Verdict 1 at 600 s, max 56.4/56.8 C, 0 hangs/faults, 1 crash report (SiriSearchFeedback, unrelated).

## 12. Plan: G7f-1b (respawn and stuck job) and G7f-2 (all clients). PROPOSED, nothing built
What G7f-1 could not tell: which job stuck and why (no stall snapshot logged), why backboardd[51] died (no crash report or exit reason),
why backboardd[244] never opened (the plugin writes its own report lines into the driver; we never log them).

**G7f-1b = G7f-1 + diagnostics, no behaviour change** (one boot, stamped or --offset):
- Every 10 s while live, and once on any stall/fence-timeout change: the driver's stall snapshot (native_adreno_unstick[15], native_adreno_stall_mem:
  FSR/FAR + the BR/BV IB words), the ring log of the last 4 submissions (native_adreno_ring_log), fence written vs. newest.
- The plugin's own report: native_adreno_metal_diag (report, report2, attach/check fields, grants, foreign/busy counts), native_adreno_metal_rows
  (48 text rows the plugin streams), native_adreno_open_log (last 8 opens: name, type, MACF, resolver, attach); per-name client records.
- Connection opens/closes (native_adreno_publish_stats) and live VMs every row; the first backboardd exit seen by our exit-reason hook logged with
  the GPU state at that moment.
- Same verdict as G7f-1 plus: -230 a stuck job (submitted > completed for 10 s), so the check no longer passes this case.
Expect: the stuck job's IB and fault words, the plugin's last line before the hang, and the second instance's reason for not opening.

**G7f-1c = the fix**, chosen from what G7f-1b shows (cannot be designed before): e.g. a missing cache flush/IB size rule in the driver, the
stall stage 3 decision (GBIF halt now refused), the plugin's re-open after a respawn, or the service's polling (45199 CPU wakeups in 72 s).

**G7f-2 = all clients**: after G7f-1c shows backboardd compositing for the whole hold with 0 stuck jobs and survives a respawn. Drop the
backboardd-only filter; the plugin's NativeAdrenoMetal.clients list decides who loads it (as V52: SpringBoard, Preferences, Spotlight...).
PASS: every listed client served, 0 stuck jobs, 0 faults, the crash list no longer than G7f-1's, max temperature logged.

## 13. Decisions for the owner (recommendation first)
1. **G7f-1b diagnostics-only** (one boot, no behaviour change) before any fix. Alt: try blind fixes (stage 3 allowed + re-open) in one boot.
2. **Stuck job = fail:** add -230 so the check catches what G7f-1 passed. Alt: keep the G7f-1 verdict, log only.
3. **Boot mode:** --offset (tests the newly learned offset and the restart check). Alt: stamped again.
4. **G7f-2 entry rule:** only after a full 600 s of backboardd compositing with 0 stuck jobs and a survived respawn. Alt: G7f-2 right after G7f-1c.
5. **Milestones:** tag G7f-1b only if it adds information (diagnostic boots get a folder but no push). Alt: every passing boot pushed, as now.

## 14. G7f-1b decisions (2026-12-02): all five as recommended; owner: diagnostic boots use a 300 s window (amethyst-gpu-hold=300), 600 s
only for pass boots (G7f-1c, G7f-2, G8). Built: boot-m5-g7f1b.img 56f04ec8, archive 1aeb4c4e, chain 25/190/216 --no-cache, args 918 bytes. Not booted.

## 15. G7f-1b booted (2026-12-03, logs/m5-gpu-g7f1b, --offset): check g7f1b FAIL as designed (verdict -230)
Owner: clock right (UTC 07-57-19), one backboardd respawn ~2 min in, back in ~10 s, end screen G7F1 FAIL CODE -230, BB 3. 0 faults, 0 panics, max 58.4 C.
- **Stuck job = fence 91** (job 85 of the boot): backboardd[51]'s 118-word submission (8 IBs, the largest of the boot), about 1 s after Home press 1
  (157.5 s). Fence 90 completed; 91 never did. Stage 1 of the stall handler ran on it (unstick[0]=1, [1]=0x5b: TLBI + WPTR kick); stage 3
  (GBIF drain) never ran; `stall`/`stall_mem` are all zero in every dump, so **no CP snapshot**: the GPU-side cause of the hang is not in this log.
  Same shape as G7f-1 (one stuck job ~2 min in, then a respawn).
- **Respawn:** runningboardd ends backboardd[51] at 159.77 s ("backboardd respawn", no crash report), ~1 s after the stuck submission.
- **Why the new backboardd[243] has no GPU:** its clientClose for [51]'s live connection waits for the job (releaseAll, 2 s), times out, and by
  design leaves the connection live ("a failed teardown leaves the objects live"): connections opened 5 closed 4, row 0, the process VM and the BOs
  stay held. [243]'s open (open 8, type 4147) goes through mount(), which fails, and the open is answered kIOReturnBusy (e00002d5; client record
  backboardd refused 1). The plugin then reports `PUB no device: Vulkan(VkResultCode(-3))` (VK_ERROR_INITIALIZATION_FAILED); backboardd stays on
  CPU rendering and never retries (forwarded calls frozen at 9852 after t=120 s). Which step of mount() failed is not logged (native_adreno_mount_fail
  is not in the G7f-1b dump).
- **Why nothing recovered it:** the driver's msm-style hangcheck (500 ms) counted 0 hangs in 220 s with fence 91 pending (cause not known yet), and
  amethyst installs no board restart hook (native_adreno_set_restart is never called), so even a counted hang would only be counted.
- Side note: 9849 of backboardd's 9852 forwarded opens were refused by the driver (types it does not serve), 6111 of them before the respawn.

## 16. Plan: G7f-1c (recover from a stuck job; the respawned backboardd gets the GPU again). PROPOSED, nothing built
Goal: a hang costs a short pause, not the GPU for the rest of the boot. It does NOT fix why fence 91 hangs (no snapshot yet); it makes the next hang
show its CP state and survives it.
1. Diagnostics fixes (no behaviour change): find why the stall snapshot stayed zero (host test of noteStall/stallState on a stuck fence) and fix it;
   log native_adreno_mount_fail, native_adreno_recovery[8] and the hangcheck inputs (last submitted, observed fence, progress retries) in each dump.
2. Hangcheck: host test that reproduces "fence pending, hangs 0"; fix the rule so a fence pending >2 s with no CP progress counts as a hang.
3. Board restart hook (amethyst): native_adreno_set_restart() with the a6xx/a7xx recover sequence: CP halt, GBIF drain, RBBM_SW_RESET, then the
   G5/G6 hw-init path again (SQE, ring, protect, the 29 guarded stores of G4b where needed), GMU kept up. The driver's recover() already marks the
   guilty job's VM, retires the fence and replays the other submissions.
4. Dead-client teardown: after a recovery, a pending clientClose finishes (the guilty fence is retired), so row 0, the VM and the BOs are freed and
   the next backboardd mounts. If teardown still fails, mount() logs which step refused.
5. Verdict: 1 only if backboardd is served across the whole 600 s window, every stuck job recovered (count logged), and a respawned instance (if any)
   is served again; -231 a hang that did not recover, -232 a respawned backboardd refused.
Chain: new host tests for 1, 2, 4, fault runs for the restart hook (reset refused, SQE reload fails, GMU not ready), mutants on the new rules;
final build --no-cache. One logged image, --offset, 600 s (pass boot).

**Time estimate:** diagnostics 1-2 h; hangcheck 1-2 h; restart hook 6-10 h (the risky part: a reset path on real A740 hardware has never run);
teardown 2-3 h; chain + build ~1 h. About 12-18 h of work, two sessions, then one boot.

## 17. Decisions for the owner (recommendation first)
1. **Recovery depth:** CP/RBBM soft reset + hw-init replay, GMU stays up. Alt: full GX power cycle through the GMU (slower and riskier, but the G5
   bring-up path already exists). Alt: no reset, only free the dead client's slot (useless while the ring stays hung).
2. **Split or one boot:** one boot with diagnostics + hangcheck + restart hook + teardown (all needed for the respawn to get the GPU). Alt: G7f-1c1
   diagnostics + hangcheck only (300 s, still -230), then G7f-1c2 the reset.
3. **Hang threshold:** 2 s with no CP progress. Alt: 10 s, as the -230 rule.
4. **Pass rule for G7f-1c:** recovered stuck jobs allowed (count logged, at most 3); G7f-2 still needs 0 stuck jobs in 600 s (decision 13.4 stays).
   Alt: 0 stuck jobs for G7f-1c too (it fails whenever the hang comes back).
5. **Boot mode:** --offset, 600 s. Alt: stamped.

## 18. G7f-1c decisions (owner, 2026-12-03) and G7f-1c-a
Decisions: 1 soft reset (CP/RBBM, GMU stays up); 2 split: **G7f-1c-a** = fixed stall snapshot + open-failure logging + hang-check fix (300 s
diagnostic boot), then **G7f-1c-b** = the reset, designed after we see the GPU state at a hang (the cause may be fixable without one); 3 a hang =
2 s with no progress; 4 up to 3 recovered hangs allowed in G7f-1c, 0 for G7f-2; 5 --offset.

**Root cause found while building G7f-1c-a (host-checked, not yet seen on hardware):** amethyst's GPU read list (AmethystGpuG5e.h
ag5f_read_listed) holds 8 offsets. NativeAdrenoRing::stallState reads 22 registers from RBBM_STATUS (0x0210) on, none listed; the first read is
refused and stallState called poison(). So 50 ms into any long job (stage 1 of the stall handler takes the snapshot), the ring was poisoned:
every later wait returned "poisoned" (job 85 never seen to complete), hangCheck returned NotReady (0 hangs), the dead client's teardown failed
and mount() refused the next backboardd (core open checks submit->poisoned()). One cause for G7f-1 and G7f-1b alike; fence 91 may never have hung.

G7f-1c-a (one logged image, 300 s, --offset; no GPU reset):
- NativeAdreno (new local commit, pinned as .scratch/gpu-src/NativeAdreno-<rev7>; diff vs 26c1da7 exactly Publish.cpp, Ring.cpp, Submit.cpp,
  Submit.h, tests/XnuMemoryFixture.h, tests/test_submit.cpp): stallState returns kIOReturnNotReadable on a refused read (no poison); drainBus
  returns kIOReturnNotPermitted when its first GBIF write is refused (nothing halted, no poison); native_adreno_snapshot[4] (taken, refused,
  register, drains declined); hangCheck = 4 checks in a row (2 s) with the fence unchanged, work pending and the CP state not moving;
  native_adreno_health(out[8]) (unlocked scalars: ring/submit poisoned, fences, outstanding, hangcheck count, hangs, restart hook).
- Board: ag7j_diag_read_listed (the 24 status registers stallState/progressState read), allowed only once the live hold forwards backboardd;
  the GBIF halt (0x3c45) declined in g7eStore before the guard (never on the bus, not a refusal: G7f-1b's stage 3 would otherwise end in -227);
  "g7f1c health" line in every dump; "g7f1c ring dead at N s" + a dump (why 3) once; verdict -233 = ring or submit poisoned.
- Host: test_submit (refused snapshot and drain leave ring and submit alive, the job completes; hangcheck needs 4 still checks); chain fault
  live-poisoned (-233), read-gate and decline checks, 7 new mutants; the live-refused fault now uses RBBM_INT_CLEAR (the GBIF halt is declined).
- Expect: "g7f1c health: ring poisoned 0 submit poisoned 0" in every dump. If long jobs were the whole story: no stuck job, verdict 1 at 300 s,
  a respawned backboardd (if any) served again. If the GPU really hangs: hangcheck counts it after ~2 s (verdict -228), and the dump shows the
  CP snapshot (stall/stall_mem non-zero, snapshots >= 1, refused 0). A declined drain is counted, not a failure.
Built 2026-12-03: boot-m5-g7f1ca.img 986afc08 (read-only), archive 47b433d4 (42 objects, 295 imports, none new), NativeAdreno 52d3532 (local
commit, pinned), chain --no-cache 25/191/223, args 918 bytes. Not booted. Main repo changes and the submodule pointer not committed yet.
Known: tests/test_submit.cpp's existing recovery case (restart replay) fails on this Linux host on 26c1da7 too; everything before it passes.

## 19. G7f-1c-a booted (2026-12-03, logs/m5-gpu-g7f1ca, --offset): end screen G7F1 OK CODE 1, BB 27; check FAIL (log lost, not behaviour)
Owner: clock right (UTC 10-00-06); backboardd resprings on and off, rendering glitches between.
- **Check FAIL only because the msgbuf wrapped:** 1 MiB kept 366-494 s (memorystatus/jetsam spam). Every expect line before 366 s is gone,
  the verdict line too (end screen = 1). Slots hold no kernel messages.
- **GPU (surviving dumps t=320..350 s):** ring/submit never poisoned; fences 2225 -> 2479 all completed, outstanding 0; hangs 0, restart hook 0;
  64 stalls, all ended at stage 1 (unstick[9]=64), stage 3 0, drains declined 0; snapshots 64, refused 0; mount failures 0.
- **The stall snapshot (fence 2188):** RBBM_STATUS..3 = 0 (idle), INT0 0, CP_HW_FAULT 0, RPTR 0x12aa, WPTR 0x12f5, IB1 base 0, registers from
  0x092a on read 0xdeafbead; SMMU FSR 0x400 (format bits only, no fault). The CP sits idle with work in the ring: it never took the write
  pointer; the stage-1 re-kick ends it. **No GPU hang.** Each costs >= 50 ms (frame-gpu: 14 frames 64-128 ms, 7 frames 128-256 ms).
- **Every respring = Turnip writing through NULL after a failed allocation:** 7 backboardd reports, all SIGSEGV in libvulkan_freedreno
  (UUIDs match the unstripped copies): tu_init_hw, tu_emit_subpass_begin, write_fence_cs (autotune), tu_cmd_render each store to cs->cur right
  after tu_cs_reserve_space returned x0 = -2 (VK_ERROR_OUT_OF_DEVICE_MEMORY); tu_bo_init_new_explicit_iova reads a NULL device at +0x1b20. Two threads
  (metal2vulkan-scheduler, native-metal-encode).
- **Why allocations fail: memory.** 19 jetsam events (killing daemons, never backboardd); wired 3974 -> 4138 MiB of ~5 GiB, free 7-16 MiB,
  backboardd resident 390-453 MiB. backboardd connections opened 18 closed 10 (8 live; the live one sits in shared row 4, so row 0 is still held by
  a dead instance): dead instances' teardowns fail and their wired BOs stay. Teardown status is not logged; candidates: releaseAll's zombies_
  (deferred frees, 26c1da7) or a 2 s wait timeout. Exactly when the first allocation failed is in the lost part of the log.
- Glitches, likely in this order: frames recorded into a command buffer whose allocation failed (partial/garbage before the crash, then the
  respring blank); the 64 write-pointer stalls (frozen frames, 50-250 ms); the plugin's linear-texture-over-host-pages path (W row: A8Unorm 119x29
  over a buffer with unaligned rows; no-copy ranges remapped 19 of 137: possible stale content). Not formats: nothing points to a swap.

## 20. Plan: G7f-1d (keep the log, free dead clients, account memory, shorter stalls). PROPOSED, nothing built
1. Log that survives: a [gpu] line in every 2 s slot round (health, fences, stalls, snapshots, connections live/closed, teardown failures, BO
   bytes, wired MiB, alloc failures), and the verdict line copied into the slot; the msgbuf stays as it is.
2. Teardown of dead clients: log clientClose's status and step; a reaper (the hangcheck thread, every 1 s) retries a failed teardown once the
   client's fences have passed and its deferred frees drained; counts leaked connections and bytes. New verdict -234: a dead client's connection
   still live 10 s after its process exited.
3. Memory accounting: driver counters for BO bytes per client (system vs pool), allocation failures (size, step, status), and the deferred-free
   backlog; wired MiB from the VM stats, every slot.
4. Write-pointer stalls: re-kick WPTR after 4 ms without progress (register write only); TLBI + kick stays at 50 ms. Expect the hitches to drop.
5. Not in G7f-1d: the Turnip NULL writes after a failed tu_cs_reserve_space (user space: rebuild of asteroids-metal.addon in the device repo and new
   cdhashes in owner-trust.bundle). If memory is no longer exhausted, they stop on their own; the add-on fix is a later stage.
Expect: no leaked connections, wired flat, no jetsam storm, no resprings; hitches rare. Time: log line 2-3 h, reaper + teardown logging 3-4 h,
memory counters 2 h, early kick 1 h, chain + build ~1 h: about 9-11 h, one session, then one boot.

## 21. Decisions for the owner (recommendation first)
1. **Scope:** kernel only (items 1-4); the add-on fix later if crashes remain. Alt: add the Turnip fix (check every tu_cs_reserve_space result) now.
2. **Dead-client policy:** reaper retries until the teardown succeeds (nothing forced). Alt: once the GPU is idle, force-free the dead client's BOs.
3. **Early kick:** 4 ms. Alt: 10 ms; or keep 50 ms and only count.
4. **Window:** 300 s diagnostic. Alt: 600 s pass boot.
5. **G7f-1c-a record:** commit as booted "verdict 1 on screen, check FAIL: log wrapped", no milestone. Alt: re-boot G7f-1c-a once with the
   slot line added before moving on.

## 22. G7f-1d decisions (owner, 2026-12-03) and what was built
- **Decisions:** all 5 recommendations of §21 accepted.
  1. Kernel only.
  2. The reaper retries, nothing forced.
  3. The early kick is at 4 ms.
  4. The window is 300 s.
  5. G7f-1c-a was committed (0759216) with no milestone.
- **Owner additions:**
  - (a) Investigate the missed WPTR write, log it, and put a safe fix behind its own boot arg.
  - (b) Plan the 12 GB DRAM map as its own stage: ~/unixnu/PLAN-dram-map-D-2026-12-03.md.

### (a) Why the CP misses the WPTR write: what the code shows
- **Ordering is already correct.** The ring is a cacheable kernel mapping, and each step is followed by `dsb sy`:
  1. `g5ePublish` cleans the whole ring to memory (DC clean of the owned pages).
  2. The kit's `io_.barrier`, then the WPTR store.
  3. `g7eStore` ends with another `dsb sy`.
  - A missing DSB before the WPTR write is therefore not the gap.
- **The register windows are mapped `kIOMapInhibitCache`** (Device memory), not write-combined. Only BO payloads, the framebuffer and the zap region are write-combined.
- **What G7f-1c-a's snapshot showed:**
  - The WPTR register held the new value (0x12f5), RPTR was 0x12aa, and RBBM_STATUS was 0.
  - Registers from 0x092a on read 0xdeafbead.
  - So the write landed, and the CP did not act on it. The 0xdeafbead reads mean part of GX was clock-gated or collapsed, which is consistent with IFPC or a CP that went idle and missed the wake.
- **A remaining hardware cause:** a Device-nGnRE write can be acknowledged early by the interconnect, before the register block sees it.
- **The safe fix, behind `amethyst-gpu-wptr-sync=1`** (only with the live forward; the default is off):
  1. A `dsb sy` before the store.
  2. The store, then `dsb sy`.
  3. A read-back of WPTR. The read cannot complete before the write has arrived.
  4. If the read-back differs, one more write.
  - Counters: gG7kSync [0] synced writes, [1] read-backs that differed, [2] second writes, [3] the last read-back.
- **Logged in every boot (driver `native_adreno_wptr_diag[10]`).** At the 4 ms early kick, before the kick, the driver reads:
  - CP_RB_WPTR versus the driver's value: landed or lost;
  - the AHB fence status;
  - CP_IB1_REM_SIZE: 0xdeafbead means the CP clock is off.
  - It also counts stalls that cleared before 50 ms and stage-1 runs after an early kick.
  - All of this is reads on the G7f-1c-a diagnostic list only, and a refused read never poisons.

### Built
- **NativeAdreno e373257** (branch amethyst-gpu, local only). The diff against 52d3532 is Publish, Ring(.h), Submit(.h), UserClient and test_submit.
  - **Early re-kick at NativeAdrenoEarlyKickUs = 4 ms:** a register write only, preceded by `wptrEvidence()`.
  - **Teardown:** clientClose's teardown is factored out. A failed one is kept (retained) on a list of 16, and the hangcheck thread retries it every 500 ms. That is twice as often as planned; the retry is cheap, with a 1 ms wait.
    - The retry runs releaseAll, which waits for the client's fences and reaps deferred frees, then forgetVm, then destroyVm.
    - native_adreno_teardown[8]: failures, last status and step, finished by retry, pending, retries, oldest and longest pending (s).
  - **BO counters**, native_adreno_bo_alloc[7]: made, failed, last status and KiB, pool full, system failures, MiB made.
  - **Not built:**
    - per-client live BO bytes (the per-client peak MiB stays in the client records);
    - leaked bytes per connection (pending count and age only).
- **Board:**
  - **Two slot rows**, `boot_progress_ext_wide` W0 and W1, written every second and copied by every 2 s slot round:
    - W0: verdict, poison, fences, outstanding, stalls/stage3/hangs, snapshots, early kicks (landed/lost/unreadable/clock off/stage1), sync counters.
    - W1: verdict, connections opened/closed, pending/oldest/longest, teardown failures, BO made/failed/MiB, last failure, deferred frees, wired and free MiB.
  - **New dump lines:** `g7f1d wptr:` and `g7f1d clients:`.
  - **Verdict -234:** a connection still live AG7I_LEAK_S = 10 s after its close. It is logged once, with a dump.
  - **`amethyst-gpu-wptr-sync`** as above.
- **Check:** `unixnu_build.py check` now also matches the `slot_expect` / `slot_forbid` lines against slots.txt, so the verdict survives a wrapped msgbuf.
- **Chain:**
  - New live faults: `live-leak` (verdict -234 at 60 s) and `live-wsync` (read-back counted, no mismatch).
  - `live-off` now runs with wsync=1, which is refused.
  - 7 new mutants caught. "The read-back on every register" was dropped as an equivalent mutant: the guard passes only WPTR.
- **The image boots with the sync off.** The compare boot is the same archive with `amethyst-gpu-wptr-sync=1` added to the command line, which needs a second image (command line only, about 10 minutes) when the owner asks.

## 23. G7f-1d booted (2026-12-03, logs/m5-gpu-g7f1d, --offset): G7F1 OK CODE 1, BB 30 SW 19; check PASS
Details are in ~/unixnu/REPORT-boot-m5-g7f1d-2026-12-03.md. In short:
- **The WPTR write always lands** (2593 of 2593, 0 lost). The CP does not fetch until WPTR is written again; the 4 ms kick clears 94%.
- **The HFI table has ifpc=0,** so the GMU's IFPC is off. The 0xdeafbead "clock off" reading has no baseline yet.
- **Memory pressure comes from the compressor being inactive** (vm_compressor_mode 8, so FREEZER_COMPRESSOR_NO_SWAP). 3.2 GiB of anonymous pages are stuck on the throttled queue.
- **The resprings are Turnip NULL writes** after user-side allocation failures under page shortage.
- **The slot rows' MiB figures are 4× too high** (they assumed 16 KiB pages; the kernel uses 4 KiB).

## 24. Plan: next fixes (owner accepted all 6 recommendations 2026-12-04; g7f1dc built, see 25)
### Memory first (the resprings)
- **M1 compressor on:** add `vm_compressor=2` (VM_PAGER_COMPRESSOR_NO_SWAP: the in-core compressor active, no swap, because swap file creation fails). The boot arg takes precedence over the ADT. The alternative is `kern.vm_compressor` in the ADT /defaults, which is where Apple's devices carry it.
  - Expect: throttled pages turn into compressed ones, no page-shortage jetsam storms, and far fewer Turnip allocation failures, so fewer resprings.
  - Cost: CPU time for compression.
- **M2 live BO accounting:**
  - Count frees, and live bytes per client (pool versus system).
  - A size histogram of BOs, and where they come from (Metal heap, IOSurface import, command streams).
  - Fix the slot rows to use the kernel's page size.
  - This shows how much of the memory is GPU buffers (backboardd's window peak is 4.7 GiB).
- **M3 the 514 MiB kalloc.type.var4.4096 zone:** count the driver's own 4 KiB kernel allocations to see whether they are ours.

### Power: the CP that does not act on WPTR
- **P1 baseline:** read 0x092a, RBBM_STATUS and the CP status words on healthy submits (1 in 64) and just after a kick clears a stall. This shows whether "clock off" is specific to stalls. Reads only.
- **P2 power state at the stall:**
  - GMU_AO_AHB_FENCE_CTRL;
  - the GMU AO GX/CX busy status and the RPMh power state;
  - RBBM clock control (hardware clock gating).
  - These are new reads on the diagnostic list, still reads only.
- **P3 `amethyst-gpu-wptr-twice=1`:** write WPTR a second time right after the first, with a read-back in between. It is the same register and the same value, so the write guard is unchanged. This tests whether an immediate rewrite does what the 4 ms kick does, without the 4 ms hitch.
- **P4, later and only if P1/P2 point at clock gating:** turn off the CP's hardware clock gating. That is a register write outside today's write guard, so it needs your gate relaxation.
- **g7f1dw (read-back, then a rewrite only if it differs):** in G7f-1d the read-back would never have differed (2593 landed), so g7f1dw would most likely behave like G7f-1d. Skip it, or boot it once as a control.

### Order and time
1. **g7f1dc:** the g7f1d archive plus `vm_compressor=2`, a command-line-only image (about 15 min), booted alone so its effect stays isolated.
2. **G7f-1e:** M2, M3, P1-P3 and the slot fix. About 6 to 8 h, plus about 1 h for chain and build. One boot.
3. **DRAM D0:** its own boot, as already decided.

### Decisions for the owner (recommendation first)
1. **Compressor:** `vm_compressor=2` as a boot arg. Alternatives: `kern.vm_compressor=2` in the ADT /defaults, or mode 0x20 (compressor plus freezer with swap; swap creation fails today).
2. **M1 alone first** as g7f1dc, command line only. Alternative: bundle it into G7f-1e.
3. **g7f1dw:** skip. Alternative: boot it as a control.
4. **P3 in G7f-1e** behind its own boot arg: yes. Alternative: no.
5. **P4 (clock-gating write):** decide after the P1/P2 data. Alternative: plan it now.
6. **D0:** after G7f-1e. Alternative: right after g7f1dc.

## 25. Owner decisions (2026-12-04) and g7f1dc
- Accepted, all six as recommended:
  1. `vm_compressor=2` as a boot arg.
  2. M1 alone first as **g7f1dc** (command line only).
  3. g7f1dw skipped (its stage stays in stages.toml, not built).
  4. P3 in G7f-1e behind `amethyst-gpu-wptr-twice=1`.
  5. P4 decided after the G7f-1e P1/P2 readings.
  6. DRAM D0 after G7f-1e.
- **g7f1dc** = the g7f1d archive and overlay, command line plus `vm_compressor=2` (stage `g7f1dc`, script ~/unixnu/verify-g7f1dc/build-g7f1dc.sh, image ~/unixnu/boot-m5-g7f1dc.img, boot `--offset`). Gate expect/forbid are g7f1d's: no kernel line echoes the boot arg.
- Expect, read in the report: compressor_size and compressions above 0; throttled pages falling well under 3.2 GiB; free pages above the 6-20 MiB floor; fewer JetsamEvent files and fewer backboardd resprings than G7f-1d (9). The GPU lines should match G7f-1d (verdict=1 at 300 s, ring/submit not poisoned).

## 26. g7f1dc booted (2026-12-04, logs/m5-gpu-g7f1dc, --offset): G7F1 OK CODE 1, check PASS; G7f-1e built
- **Compressor on:** the log has `"vm_compressor_mode" is 2` (G7f-1d: 8, mapped to FREEZER_COMPRESSOR_NO_SWAP). No compressor_size or compressions figure exists in this log: no JetsamEvent was written, and the kernel prints no compressor counters. G7f-1e's [mem] row reads them.
- **No memory pressure:** 0 memorystatus lines and 0 JetsamEvents in about 350 s (G7f-1d: pressure from 281 s, 2 JetsamEvents with about 100 kills).
- **Same 9 backboardd resprings.** They are the same Turnip NULL writes (libvulkan_freedreno +0x85c80 five times, +0x4dbb0 three times, +0x4ea64 once). The first comes at about 100 s, before G7f-1d's first page shortage (281 s). **Page shortage does not cause them.**
- **Slot rows, corrected to 4 KiB pages:**
  - wired about 0.42 to 1.39 GiB, flat from 150 s;
  - free about 3.8 GiB at boot, down to 5 to 50 MiB from 150 s on;
  - BOs made: 3235 (6209 MiB in all), 0 failed.
- **Not settled:** whether the memory went to GPU buffers, or whether the 514 MiB kalloc.type.var4.4096 zone is ours. G7f-1d's figure came from a JetsamEvent, and g7f1dc wrote none. Not yet tested: freed system BOs whose pages stay allocated (6.2 GiB made, wired flat at 1.4 GiB, 3.8 GiB of free memory gone). G7f-1e's live counters settle it.
- **0x092a on A810:** this is the A7xx CP_IB1_REM_SIZE offset. G7f-1d's 0xdeafbead "clock off" reading may only mean the address has no register on Gen8. The P1 healthy readings settle it.

### G7f-1e (built 2026-12-04, not booted)
- **NativeAdreno 9ec8910** (branch amethyst-gpu, local; diff from e373257 in Submit, UserClient(.h), test_submit, the new test_bo_live):
  - native_adreno_bo_live[5][8]: per client slot, the pool, system and imported KiB that are live, the peak, and BOs made and released.
  - native_adreno_bo_size[2][8]: BO count and MiB per size bucket.
  - native_adreno_power_probe(why): healthy (1 in 64 submits), early kick, stall cleared after the kick, stage 1.
- **Board:**
  - g7kPower reads 12 words at the hook, reads only, only after the forward and with GX held:
    - RBBM_STATUS, INT_0, CLOCK_CNTL_GLOBAL, CGC_P2S_STATUS;
    - RPTR, WPTR, 0x092a, CP_INTERRUPT_STATUS_GLOBAL;
    - GMU AHB_FENCE_CTRL, fence status, CX busy, RPMh state.
  - The slot rows alternate every 2 s:
    - [pwr]: counts, and the healthy and stall words;
    - [mem]: live MiB, peak, frees, largest zone and its MiB, zone map, throttled, compressed.
  - The g7f1b dumps add "g7f1e bo live slot", "bo sizes", "vm (MiB)" and "power <why>" lines.
  - The MiB figures use the kernel's page_size.
  - amethyst-gpu-wptr-twice=1 is P3. It is off in this image and refused when wptr-sync is on.
  - New imports, all present in the kernel: page_size, VM page counters, the c_segment counters, get_zone_map_size, get_largest_zone_info.
- **Command line:** g7f1d's, plus vm_compressor=2.
- **Tests:**
  - Chain (--no-cache) on 9ec8910: PASS. New cases live-twice and live-twicesync; 11 new mutants, all caught. On the default tree, the 5 mutants that need the hook are skipped.
  - Host driver tests: test_bo_live PASS. test_submit's new hook checks pass; the run then stops at the restart-replay case already known to fail on this host. test_userclient already fails at line 155 on e373257 (freeBo now defers), unchanged.
- **Expect:**
  - g7f1d's lines, plus "g7f1e power readings: at the driver's hook", "g7f1e bo sizes", "g7f1e vm (MiB)";
  - slots W0 [pwr] and W1 [mem].
- **Read in the report:**
  - live system/imported MiB against frees over time;
  - whether the largest zone grows with BOs;
  - healthy 0x092a: deafbead means the register does not exist;
  - CX busy and RPMh at stalls against healthy readings.
- **Next:**
  - g7f1et: the same archive with amethyst-gpu-wptr-twice=1, command line only.
  - P4 after these readings; D0 after G7f-1e.

## 27. G7f-1e booted (2026-12-04, logs/m5-gpu-g7f1e, --offset): G7F1 OK CODE 1, check PASS
Details are in ~/unixnu/REPORT-boot-m5-g7f1e-2026-12-04.md. In short:
- **The GPU buffers are not the memory problem.** The live peak was 361 MiB, and frees keep up.
- **The largest zone is not ours.** It is kalloc.type.var3.4096, flat at 484 MiB after 122 s while BO churn continued.
- **0x092a reads 0xdeafbead on healthy submits too.** It is not a clock signal. RPMh state and fence control were 0 everywhere, so P4 (the clock-gating write) is dropped.
- **The resprings are refused maps, not memory.** The 6 crash reports (7 corpses) follow kIOReturnBusy from mapBo: map-waits 27, timed out 27. The wait on a deferred free at a reused address is passive (observeFence, 500 ms, no noteStall), so the stalled CP is never kicked.

### Proposed fix: G7f-1f (PROPOSED, nothing built)
1. **F1 wait kicks:** waitZombiesAt waits with submit_->wait(free_fence, clock, 1000) in 1 ms slices, up to 500 ms. Each timed-out slice runs noteStall, so the early kick comes at 4 ms and stage 1 at 50 ms, the same handling Turnip's own fence waits get.
   - Host test: a map over a deferred free with a CP that acts only on a WPTR rewrite succeeds after the early kick.
   - Expect: wait-timeouts at 0, no AF e00002d5, and the resprings gone or much fewer.
2. **F2 counters:** add the map-wait and timeout counts and the longest wait in ms to the [gpu] row.
3. **Later (Turnip patch):** check tu_cs / BO allocation results so an OUT_OF_DEVICE_MEMORY becomes an error, not a NULL write.
4. **Root cause still open:** the CP does not act on WPTR until it is written again (1678 early kicks). g7f1et (amethyst-gpu-wptr-twice=1, command line only) can test it alongside or after F1.
5. **Command line:** keep vm_compressor=2.

## 28. G7f-1f (owner accepted F1/F2 2026-12-04; built, not booted)
- **NativeAdreno 4e8eb8d** (branch amethyst-gpu, local; diff from 9ec8910 in UserClient(.h) and test_bo_live):
  - waitZombieFence waits up to 500 ms in 1 ms slices through NativeAdrenoSubmit::wait, so each timed-out slice runs noteStall (early kick at 4 ms, stage 1 at 50 ms).
  - native_adreno_map_wait[4]: waits, timeouts (refused maps), longest wait in ms, timed-out slices.
- **Host test (test_bo_live):**
  - A CP that finishes a job only when WPTR is rewritten: the map over its zombie lands after about 5 ms, cleared by the 4 ms kick.
  - The same test fails with the old passive wait.
  - A CP that never finishes is still refused after 500 ms.
- **Board:**
  - The [mem] row ends in `mw<waits>/<timeouts> l<longest ms>`; the zone name drops its "kalloc.type." prefix.
  - The dumps add "g7f1f map waits ... timed out ... longest ... ms".
- **Command line:** g7f1e's, so vm_compressor=2 stays and wptr-twice stays off.
- **Expect:**
  - mw timeouts 0, or far below G7f-1e's 27;
  - longest wait mostly under 50 ms;
  - no plugin AF reports with e00002d5;
  - resprings gone or much fewer than 6;
  - G7F1 OK CODE 1 and the gate's lines as for G7f-1e plus "g7f1f map waits".
- **Limit:** the early kick and stage 1 run once per stalled fence. A fence they do not clear is still refused after 500 ms (the second host case).

### Next: g7f1et (separate boot after G7f-1f)
- **What:** the G7f-1f archive and overlay with `amethyst-gpu-wptr-twice=1` added to the command line only, the same pattern as g7f1dc.
- **Expect:**
  - "amethyst-gpu-wptr-twice=1: every write pointer store written twice";
  - the W0 row shows tw<n>/<0>;
  - the question is whether the early kicks (ek) and the map waits drop against G7f-1f.

## 29. G7f-1f boot 1 (2026-12-04): no test, the hold was cancelled
- **What happened:** the first tsens read had sensor4 raw 010001ba, a plausible 44.2 C but with valid bit 21 clear. "g7d NO TEMPERATURE" ran the boot as G7c: the G6c test frame was drawn, GX was powered down, and nothing after that ran (no live stage, no slot rows; 0 crash reports carry no information).
- **This is the first such reading in all G7 logs.** Report: ~/unixnu/REPORT-boot-m5-g7f1f-2026-12-04.md.
- **Next:** boot the same image again.
- **Proposed (not built):** g7dFirstRead retries up to 5 reads 2 ms apart before cancelling the hold, plus a chain case with one invalid first read.

## 30. G7f-1f boot 2 (2026-12-04): check PASS, 3 resprings; g7f1et built
- **Results:**
  - Map waits 5, timed out 3, longest 19 ms. Each corpse follows one timed-out map wait; the chain started with the first touches.
  - The waits end early: the board's idle gate (ag7f_idle_poll: polls under 5 ms apart = one wait, stopped at 50 ms) stops the back-to-back 1 ms slices. After that every slice returns at its first poll, so the 500 ms bound is never used and stage 1 never runs in a map wait.
- **g7f1et** (built, owner request): G7f-1f's driver and board, with g7dFirstRead taking up to 5 reads 2 ms apart (chain case hold-notemp-once, 3 mutants) and amethyst-gpu-wptr-twice=1 on the command line.
- **Proposed next, not built (G7f-1g):**
  - The map wait passes a clock of its own whose idle never stops the wait, or g7fIdle starts a new wait for each NativeAdrenoSubmit::wait call, so the slices really span 500 ms and stage 1 can run.
  - The counters gain the actual elapsed ms per refused wait.
- **Replay:** S3/S4 (G7f-1b corpus, unproven poison assumption) FAIL on e373257, 9ec8910 and 4e8eb8d alike. They predate this change.

## 31. g7f1et booted (2026-12-04): wptr-twice no help; G7f-1g built
- **g7f1et:** 0.86 early kicks per fence against G7f-1f's 0.87, so wptr-twice is dropped. 5 resprings, all after refused map waits (14 timed out, longest 27 ms), each chain started by touches. 20 wallpaper extension crashes, not on the GPU path. Report: ~/unixnu/REPORT-boot-m5-g7f1et-2026-12-04.md.
- **G7f-1g:**
  - **NativeAdreno 4cc9104:** the map wait polls through native_adreno_map_idle and keeps each refused wait's length (newest 8). Host test: with a merged board idle the map is refused early; with the hook it lands when the job finishes at 200 ms (the test fails when the hook is ignored).
  - **Board:** g7lMapIdle has g7fIdle's pause and stops without the 50 ms merge. It is installed at the forward and removed at the close. The dump line is "g7f1g refused map waits (ms ...)".
  - **Display:** amethyst_gpu_fence_now (probe, forward only) feeds the swap timeline (package/AmethystDisplayOnlyProbe.cpp):
    - a header line "F read N copy-before-gpu N still-after-copy N max-behind N";
    - per swap " f<newest> r<at copy start>><at copy end>".
  - **Command line:** G7f-1f's (no wptr-twice). The 5-try temperature read is kept.
- **Present fix plan (decide after G7f-1g's numbers):**
  1. **If copy-before-gpu is high:** the CPU copy waits for the swap's fence first.
     - Export native_adreno_fences from the driver (as UniXNU's Adreno740 has it), so NativeLegacyDisplay's gpuWrote works.
     - Call gpuWrote on the copy path too (device fork drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp), with the 200 us fence timer instead of copying at once.
  2. **If the copy and fence are clean but frames still tear:** it is the unsynchronised copy into a scanned buffer (24 ms copy, no vsync). Options: the DPU direct flip (sheng-dpu-scanout=2, already fence-aware) or a copy timed after the panel's scan start.
  3. **Flicker** that keeps up with clean fences points at a surface being reused before its copy ended (sheng-early-retire on the GPU offer path only); check with the timeline.

## 32. G7f-1g boot 1 (2026-12-04): verdict -228; G7f-1h built
- **G7f-1g boot 1** (offset boot, image 82402563; check FAIL; log ~/unixnu/logs/m5-gpu-g7f1g/untagged-716d67b8):
  - **Verdict -228 at 300 s: hangs.** Healthy to t=190 s (fences 809/809, hangs 0, no refused map). At t=200 s two maps were refused at 511/510 ms (kIOReturnBusy); backboardd reported an allocation failure ("AF ... ke00002d5"); 2 fences outstanding (829/827).
  - **t≈203 s:** backboardd SIGSEGV, a read at 0x1b20 in libvulkan_freedreno +0xa672c (lr +0x905f0); runningboardd respawned it.
  - **t=210 s:** stuck job (821/823), the driver reported DeviceLost, teardown failed for 3 clients (e00002d8, dead client leak), hangs 5, later ~60.
  - **The map wait works as built:** all 8 refused waits ran the full 509-511 ms (g7f1et: longest 27 ms). The job still had not finished at 500 ms, so the map was refused anyway and the client crashed on it.
  - **Memory:** free fell to 9 MiB (t=190 s), then 5 MiB (t=200 s), with 1.6 GiB wired, just before the failures. Not ruled out as a cause.
  - **Display:** F read 1168, copy-before-gpu 1164, still-after-copy 1070, max-behind 18. Fix plan item 1 applies.
  - **Other:** temperatures 41.4/41.0 C at start, max 53.6/53.6 C (the first read was valid). The RTC restarted (counter 1569 below the floor 309405), so the next boot is stamped. One crash report (backboardd). Replay scenario m5-gpu-g7f1g-hang-counted approved (expect pass: stuck fence 828, written 827, hangs >= 1).
  - **Summary fix:** "WRAPPED" came from the first timestamp alone (95 s). The kernel's timestamps run ~95 s ahead of uptime (uptime 342 s, last line 441 s) and the buffer held 671456 of 1048576 bytes. unixnu_build.py now calls it wrapped only when msg_bytes fills msg_blocks x 4096.
- **G7f-1h (fix plan item 1):**
  - **NativeAdreno 790834d:** native_adreno_fences(_detail) gives the newest fence and the CP's fence word, read once without waiting (observeFence with no clock) under a try-lock. False before publication, on a busy lock or when poisoned.
  - **Display (drivers/NativeMobileDisplay):**
    - Before the CPU copy, the newest fence at the swap's first poll becomes the target. The work loop polls every 200 us (transferred holds the queue), at most sheng-fb-fence=<ms> (default 500).
    - After a give-up it copies at once until the fence word moves, so a hung GPU does not cost 500 ms per frame.
    - The wait comes before validation and the scanout claim, so a poll is one fence read.
    - The decision is native_legacy_fence_step in NativeLegacyRequest.h, covered by host tests in Test/request-state.c.
  - **Readings:** the slot line "FW n waited ok gaveup unknown stalled max sum" (AmethystDisplayOnlyProbe.cpp). The board logs "g7f1h display copy: waits for the swap's fence".
  - **Checks:** the archive builder (build-gpu-g7f1h.py) requires the export. The chain checks the board's marker line; the chain does not compile NativeAdrenoPublish.cpp (stand-in), so the export's body is checked only by the target compile and by matching amethyst_gpu_fence_now, which the chain does test.
  - **Image:** G7f-1g's command line. Boot stamped.
- **Next after G7f-1h: DRAM D0** (owner 2026-12-05), because free memory fell to 5 MiB with 1.6 GiB wired right before the G7f-1g failures.

## 33. G7f-1h boot 1 (2026-12-05): display froze at t=95 s, a lost retirement; G7f-1i built
- **G7f-1h boot 1** (stamped, image 601c5718; log ~/unixnu/logs/m5-gpu-g7f1h/untagged-8217053d; check FAIL only on the slot forbid "FW n 0 ", which every slot before the first swap prints):
  - **Owner:** no flicker (fix plan item 1 works), the blur visible for the first time, then a fully frozen screen with no touch response. End screen G7F1 OK CODE 1, BB 3 SW 3, 0 resprings; g7f1 verdict=1 at 300 s. The RTC offset was learned again: amethyst-rtc-offset=1796399935-0000034751.
  - **Fence wait (FW):** 54 swaps decided, 42 waited, 53 ok, 1 no reading, **0 give-ups**, longest 91.6 ms, 731 ms in all. still-after-copy 1 of 55 (G7f-1g: 1070 of 1168).
  - **Not a fence that never completes:** at the freeze the GPU had retired everything (f131/131, 0 outstanding, hangs 0). A swap that kept polling would have given up at 500 ms. Touch still reached the driver (lifts 1 -> 28 after t=95 s), so the input was delivered and never drawn.
  - **The freeze:** W55 was submitted (t=207.743 s kernel clock) while W54 was still in its fence wait (offer at +90 ms). W54 copied, then finishTransfer's activateOnlyPendingSwap refused it, because it only accepts a single-entry queue (W55 linked behind). finishTransfer returned with transferred still set and nothing kicked the queue again. W55 never offered, never done; the family's counters stayed at 55 submitted / 53 retired. No swap after t=95 s, no GPU submission after t=121 s.
  - Before G7f-1h the copy started at the kick, so the window for a second submission was a few ms. The wait made it the wait's length (up to 91 ms here, frames 40-50 ms apart).
- **G7f-1i (display only; same GPU archive, NativeAdreno 790834d, g7f1h.overlay, same command line):**
  - **native_legacy_take_head** (NativeLegacyRequest.h, used by finishTransfer instead of activateOnlyPendingSwap): it retires the head with followers queued, the BSD TAILQ removal of the head at +2960/+2968. The follower's back link becomes the head field, the tail stays. The retired request is left in the single-entry shape (next null, previous = head field) the completion body has run with. Every link is checked before anything is written; a refusal writes nothing.
  - **Counters:** native_legacy_copy_fence[8] = retired with a follower queued, [9] = retirement refused (the queue stays held, as before). Slot line "FW n ... queued q refused r".
  - **Bound:** sheng-fb-fence default 50 ms (was 500), as the owner asked. G7f-1h's waits averaged 17 ms with the longest at 91.6 ms, so a few give-ups (one possibly torn frame each) are expected.
  - **Not done: the 4 ms/50 ms CP kicks inside the display's wait.** The log shows no CP stall in the wait (0 give-ups, everything retired). It would need a NativeAdreno export called from the display work loop, and noteStall takes the submit path's locks, so it is left out until a log shows give-ups with a stalled CP.
  - **Host tests:** Test/request-state.c (one, two and three entries; refusals write nothing). Four hand mutants of the helper all killed. `cc -std=gnu11 -I. Test/request-state.c`.
  - **Check:** unixnu_build.py slot_last_re (regexes on the last slot only); g7f1i requires "^FW n [1-9][0-9]* .* refused 0$" there.
- **Built 2026-12-05, not booted:** image 2ab13f82, chain gate full --no-cache PASS on NativeAdreno-790834d (tree 92da8617; replay S3/S4 still FAIL as before, unchanged). **Boot G7f-1i --offset.** On the phone, what matters is that frames keep coming after the first queued retirement (queued > 0, refused 0) and touch draws until 300 s. Then DRAM D0.

## 34. G7f-1i boot 1 (2026-12-05): check PASS, milestone; S3/S4 flipped; next DRAM D0
- **G7f-1i boot 1** (--offset, image 2ab13f82; log ~/unixnu/logs/m5-gpu-g7f1i/untagged-3a10e085): check PASS, g7f1 verdict=1 at 300 s, ring/submit poisoned 0, 913/913 fences, hangs 0.
  - **Owner:** most flicker gone (only minor ones), blur visible, touch and redraw kept working past 95 s. One backboardd respring after heavy lag.
  - **Fence wait:** FW n 817, waited 675, ok 596, **gave up 161** (all at the 50 ms bound, max 50.3 ms), no reading 28, stalled 32. **queued 246, refused 0**: the queued retirement ran 246 times, where G7f-1h froze on the first one.
  - **Copy vs GPU:** still-after-copy 82 of 819 (G7f-1h: 1 of 55 with the 500 ms bound; G7f-1g: 1070 of 1168). The 161 give-ups are the likely minor flickers. Most of them fell between t=97 and 177 s, when free memory was under 170 MiB.
  - **Respring = memory pressure again:** at kernel 215.96 s, free was 6 MiB, wired 1669 MiB, speculative 1421 MiB, compressed pages 0 (vm_compressor=2 is set, but nothing was compressed). One map wait was refused at 511 ms. At 221.31 s backboardd took SIGSEGV, a write to NULL in libvulkan_freedreno +0x85c80 (via NativeAdrenoMetal). That is the same chain as G7f-1g (a failed allocation, then Turnip writes through NULL). After the respawn: free 291 MiB, wired 1037 MiB; the client reopened (opens 4, refused 0).
  - **Memory over time:** free 3863 MiB (t=16 s), 528 (97 s), 164 (113 s), 7 (161 s), then 291 after the respring, and 5 to 50 MiB to the end. Wired 415, 1187, 1523, peak 1669 MiB.
  - **Managed RAM:** vm_page_bootstrap 1187251 free + 57933 wired pages = 4.75 GiB, exactly owned_memory_size 0x130000000. This is the cap the DRAM plan found.
- **Milestone g7f1i-queued-retire:** blur, no major flicker, touch drawn through the GPU path, check PASS.
- **S3/S4 (owner delegated the decision): flipped to pass.**
  - Their phone-match lines reproduced the G7f-1b bug: the stall snapshot read poisoned the ring, so the respawn was refused and hangs went uncounted. G7f-1c fixed that, so the host no longer diverges into it, even with the assumed halt-write fault.
  - Today they meet their desired lines: respawn open 0, client refused 0, hangs 109.
  - Hardware agrees: ring poisoned 0 on every boot since G7f-1c; G7f-1g counted hangs; G7f-1i's respawned backboardd reopened.
  - The old match lines stay in scenarios.toml as retired_match (history, not checked). Keeping them as known-fail would have failed every gate forever on a fixed bug, and dropping them would have lost the guard.
  - Replay: 6 scenarios, 0 failed.
- **Next: DRAM D0**, its own boot (~/unixnu/PLAN-dram-map-D-2026-12-03.md section 7).

## 35. After D1a (2026-12-05): brown material and G7f-2. PROPOSED, nothing built
- **D1a:**
  - 8 GiB live, check PASS, milestone/d1a-dram-8g (local).
  - The respring at 183 s had 3.3 GiB free: a Turnip NULL write on native-metal-encode at libvulkan_freedreno +0x59d48 (D0 +0x85c80).
  - Memory is ruled out as the cause; this is a Turnip/bridge bug that low memory only made more frequent.

**Brown material** (App Library, Today View, Control Center: every blur material; the D0 Control Center blur worked once).

*What the logs give:*
- The bridge warns: "a MTLPixelFormatRGB10A8_2P_XR10 texture of 1220x2712 over a surface's two planes...".
  - 1220x2712 is the full panel.
  - The device identity is an iPad Pro with an XDR panel, so CoreAnimation captures backdrops in extended range: a 10-bit RGB plane + an 8-bit alpha plane, values biased (384 = 0.0, 894 = 1.0).
- A second warning: a compute kernel whose translation records lowered precision ("`Precisi...").
- Both rows are cut by the kernel at 95 characters: NativeAdreno native_adreno_metal_rows[48][96]. The plugin sends the whole text, two characters per open marker.

*Hypotheses:*
- **H1 (likely):** the XR10 two-plane backdrop is read or written as a one-plane format without the XR10 bias/scale, or with only one plane. The result is a lifted, desaturated, warm-shifted backdrop that the material's tint turns brown.
- **H2:** an R/B swap in the backdrop copy (BGRA vs RGBA). A blue wallpaper turns orange-brown.
- **H3:** reduced-precision blur. It would give banding, not a colour cast, so it is the least likely.

*Stages:*
- **M0 (diagnosis, kernel only, one boot):**
  - NativeAdreno keeps full rows: [48][96] becomes [48][384]; the log prints %.384s.
  - Plus one line per IOSurface backboardd creates at panel size: pixel format FourCC, planes, bytes per row.
  - No add-on rebuild. Settles H1 against H2 from the full warning text and the surface formats.
- **M1 (fix, chosen after M0):**
  - (a) Workaround, kernel only: the display stops claiming extended range / wide colour (the NativeLegacyDisplay properties CoreAnimation reads), so backdrops are BGRA8. It fixes H1 without touching the bridge.
  - (b) Proper fix: metal2vulkan maps RGB10A8_2P_XR10 as two Vulkan images with the bias/scale in the generated shader. This needs a translator patch and the gpu-addon CI build (the owner runs gh).
  - (c) For H2: swap the component mapping of that view in the bridge (also CI).

**Turnip NULL write (blocks a clean G7f-2):**
- The add-on is packed and its dylib is stripped here, so +0x59d48 and +0x85c80 cannot be named.
- The gpu-addon CI run can keep an unstripped libvulkan_freedreno.dylib (or its symbol map) as an artifact.
- With it, both sites can be symbolized before G7f-2 adds clients.

**G7f-2 (all clients):**
- Drop the backboardd-only forward (AmethystGpuAccelerator.cpp: `!strcmp(name, "backboardd")`).
- Grant the sandbox to the plugin's NativeAdrenoMetal.clients list (SpringBoard, Preferences, Spotlight, as V52) instead of NativeSandboxGrantProcess=backboardd.
- Keep the per-client slots, the D1a memory and the G7f-1i display path.
- PASS (§12): every listed client served, 0 stuck jobs, 0 faults, the crash list no longer than G7f-1's, max temperature logged.

**Decisions for the owner (recommendation first):**
1. **Order:** M0 → M1 → G7f-2, one change per boot. Alt: G7f-2 first (brown is cosmetic) and the material work after.
2. **M1 route:** decide after M0. If H1, take (a) the kernel workaround first, then (b) as the lasting fix. Alt: go straight to (b) in CI.
3. **Turnip symbols:** you run the gpu-addon workflow once with an unstripped dylib/symbol-map artifact and download it, so I can name the crash sites before G7f-2. Alt: G7f-2 without symbols.
4. **G7f-2 entry rule (§13.4 asked 600 s):** accept D1a/G7f-1i (300 s, respawn survived, 0 stuck jobs) as enough. Alt: one 600 s backboardd-only run first.
5. **G7f-2 crash allowance:** at most 1 respring per client in 300 s, counted against G7f-1i's list. Alt: 0 resprings (blocked until the Turnip bug is fixed).
6. **Push:** milestones g7f1i and d1a stay local until you say to push. Alt: push both now (images stay local; they hold the trust bundle).

## 36. Owner decisions on §35 (2026-12-05)
1. M0 → M1 → G7f-2, one change per boot.
2. Decide M1 after M0; if H1 (XR10), the kernel workaround (a) first.
3. Yes: the owner runs the gpu-addon workflow once with an unstripped Turnip library (symbol artifact), to name +0x59d48 / +0x85c80.
4. 300 s is enough for the G7f-2 entry rule.
5. G7f-2 allows at most 1 respring per client in 300 s.
6. Push milestones g7f1i and d1a now (unixnu_build.py push: scan, no force; images stay local).

## 37. Turnip crash named; M0 built (2026-12-05)
**Turnip symbols (decision 3) are already local:** every gpu-addon run packs NativeAdrenoMetal.unstripped and libvulkan_freedreno.unstripped. Those from the deployed add-on (2d9c3790, inputs device f6cf2a50, unixnu bd4766ae) are in ~/unixnu/gpu-addon/. No new run is needed.

**The crash sites:**

| Boot | Offset | Function | Fault |
|---|---|---|---|
| D1a | +0x59d48 | tu_cmd_render+0x504 (from tu_CmdEndRenderPass2) | `str d0, [x8], #8` with x8 = cs->cur |
| D0 | +0x85c80 | tu_emit_subpass_begin+0x380 (from tu_CmdBeginRenderPass2) | the same store pattern |

- Both store right after tu_cs_reserve_space, whose failure Mesa ignores. cs->cur is NULL because the command stream could not get a new BO.
- The kernel says bo failed 0. But in both boots the single refused map wait (510 ms, NativeAdrenoUserClient::waitZombieFence → kIOReturnBusy, which Turnip turns into VK_ERROR_OUT_OF_DEVICE_MEMORY) lies in the same 10 s window as the crash: D1a 180-190 s with the crash at 183.0 s; D0 132-142 s with the crash at 135.6 s.
- **Chain:** a map over a zombie waits for the zombie's free fence; it does not pass in 500 ms; the map is refused; the cs BO is lost; Turnip writes through NULL.
- This is the G7f-2 blocker to fix next to the material. Candidates: a longer wait or no refusal for cs BOs; choosing another address instead of waiting on the zombie; why the free fence stalls 500 ms.

**The material text cannot come from the kernel:**
- The plugin (package/AsteroidsMetalPlugin.mm telemetry thread) cuts every row to 90 characters before sending it.
- The bridge binary names the source: the XR10 warning comes from metal2vulkan-runtime src/texture/twin_decode.rs. The bridge decodes the two-plane surface through a "twin" texture.
- The bridge also answers `supportsExtendedXR10Formats`, which is how CoreAnimation chooses XR10.

**M0 as built (kernel only, one change):**
- NativeLegacyDisplay logs, with amethyst-color=1 and at most every 2 s, the average colour of a 3x3 grid of each presented frame (CPU copy, every 8th pixel of every 8th row): "AMETHYST M0: color t=<ms> grid RRGGBB x9" (rows top to bottom, | between rows).
- Helper native_legacy_frame_grid in NativeLegacyRequest.h, with host tests in Test/request-state.c (channel order, bands, sampling, bounds, step 0; 3 mutants caught).
- **Reading the results:** compare the cells under the material (Control Center top right, Today View left column, App Library everywhere) with the same cells on the home screen.
  - R and B exchanged against the wallpaper: H2.
  - Every channel pulled toward 0x60-0xdf (lifted blacks, dimmed whites, low saturation) plus a warm cast: H1, the XR10 bias not applied.
- Stage m0: D1a with amethyst-color=1 in place of amethyst-dram-map=1 (951 bytes); the D0 FD and archive (survey gated off), 8 GiB.

## 38. M0 booted (2026-12-05, --offset, f820d49c): check PASS, 0 resprings; H1 and H2 rejected
- **Grid:** 18 samples (only CPU-copied frames, at most 1 per 2 s).
  - Home (140 s): top row teal 4c6864 a8c2bb 6caa98, middle cream/orange e1cca3 f3daa3 fca36c, bottom pink ec4478 fb5a94 ec4e8b.
  - Average R199 G143 B142, saturation 0.29.
- **Full-screen material:**
  - 188 s: all 9 cells bf9293 (R191 G146 B147, sat 0.24) = the wallpaper's average colour.
  - 212 s: 7b504b-9a7571 (R134 G93 B88) = the darker home page's average (R163 G115 B111) dimmed by ~0.8.
  - An R/B swap would give B≈199 (bluish): rejected. A missing XR10 bias would give R195 G167 B167, sat 0.15: rejected.
- **H4 (new, matches every number):** the blur result is spatially constant. Every cell is the screen-wide mean, as if the blur sampled the smallest (1x1) mip level, or the downsample chain collapsed to one texel, and no saturation boost was applied.
  - The stock wallpaper's mean is mauve-brown, hence "brown".
  - 183 s: a dimmed but unblurred copy of the home (cells kept): a transition frame. 200 s: right-middle and bottom cells only: a partial panel.
- **Suspects in the bridge:**
  - sampler LOD (lodMinClamp/lodMaxClamp/mip filter/lod bias) or a texture view's level range translated so that the last level is read;
  - generateMipmaps (blit) or the material's downsample passes writing every level from the smallest;
  - the XR10 twin decode giving only level 0 / one texel.
  The kernel workaround (M1a) does not apply: it is not XR10 colour.
- **Respring chain:** 0 refused map waits (2 waits, longest 55 ms) and 0 resprings, consistent with section 37.
- **Display:** FW n 259, gave up 112 (43%, against D1a's 16%), stalled 8, queued 116, refused 0. More give-ups on fewer frames, cause unknown; watched in the next boot.

**M1 proposal (decisions for the owner, recommendation first):**
1. **M1 = a diagnostic add-on build (CI, the owner runs gh):** the plugin's telemetry gains rows for CoreAnimation's blur chain:
   - generateMipmaps calls (texture size, levels);
   - samplers made (min/mag/mip filter, lodMin/lodMax, bias);
   - texture views (level range);
   - the render targets' sizes per pass in a material frame.
   Rows stay at 90 characters (compact codes). Alt: patch a guessed fix (LOD clamp) blind in the same build.
2. **The colour probe stays on (amethyst-color=1)** in every material boot until the material is fixed. Alt: off after M1.
3. **G7f-2 waits for the material fix.** Alt: G7f-2 now (the respring chain is understood; brown is cosmetic) with the map-wait fix first.

## 39. G7f-2a: map waits outside the GPU lock (built 2026-12-05, image aa31e1f3)
- **Owner 2026-12-05:** M1 = a diagnostic add-on; the colour probe stays on in material boots; the G7f-2 path starts now with the respring-chain fix, one change per boot, alternating with M1 boots.
- **Cause found in the code:**
  - BoMap ran its whole dispatch inside g.lock (NativeAdrenoPublish.cpp runCore), including waitZombieFence's 500 ms wait.
  - int-147 had already moved fence waits out of the lock because "every other thread's submit, map or allocation waited".
  - So for up to 500 ms nothing else on the GPU path moved, and then the map was refused.
- **Fix (NativeAdreno e999be7, branch amethyst-g7f2a, local):**
  - The core hands the zombie wait back (deferZombieWaits/takeZombieFence).
  - runCore waits in 1 ms slices (zombieSlice: the same submit wait and stall handling), with the lock released between slices, and maps again once the fence passed.
  - It refuses only after 2 s.
  - Counters: native_adreno_map_outer {waited, passed after >500 ms, longest}, native_adreno_map_slow_ms; dump line "g7f2a map waits outside the lock".
- **Stage g7f2a:** M0 + this archive (libAmethystGpuG7f2a.a, D0 objects kept).
- **Give-ups (M0 43%):** not a regression.
  - They come in bursts while a blur material is on screen: M0 gave up on 110 of 222 frames at 122-154 s (slot time); D1a's material burst at 330-336 s gave up on 40 of 97 (41%); D1a's plain stretch at 85-93 s had 226 frames and 0 give-ups.
  - M0's session was material-heavy by design.
  - A blur whose kernel spans the screen (section 38, H4) would explain both the flat colour and frames over 50 ms; M1 measures it.
- **PASS rule:** check PASS; no refused map wait, or a refusal only after 2 s with its counters; the respring count per client at most 1 (decision 5).

## 40. M1: blur-chain telemetry add-on (plugin commit 1ac6456, local; needs CI)
- **package/AsteroidsMetalPlugin.mm, only with asteroids-blur-trace=1.** It hooks the frontend:
  - NBDeviceMethods/NBHeap newTextureWithDescriptor: (mipmapped textures: size, format, levels, usage);
  - newSamplerStateWithDescriptor: (min/mag/mip filter, lodMin-lodMax, anisotropy);
  - NBTexture newTextureViewWithPixelFormat:...levels:slices:[swizzle:] (partial level ranges);
  - NBBlitEncoder generateMipmapsForTexture:;
  - NBCommandBuffer renderCommandEncoderWithDescriptor: (colour target size at the rendered level, the newest 16 passes).
- **Rows:** B1-B6, after the bridge's rows, as rows 48..63.
- **Kernel side, in the M1 image (G7f-2b, cumulative on G7f-2a):**
  - NativeAdreno keeps 64 rows (native_adreno_metal_rows[64][96], row < 64); AmethystGpuLive prints 64.
  - AG7H_VULKAN/AG7H_METAL in AmethystGpuG7d.h take the new add-on's code hashes, proven by the pack-time check-owner-trust.py.
  - Command line + asteroids-blur-trace=1 (about 974 bytes).
- **CI blocker found:** the workflow checks out submodules.
  - drivers/Adreno740 on the fork's log-routea pins 790834d, which IOS4Amethyst/NativeAdreno does not have, so the owner pushes branch amethyst-g7f2a there first.
  - Scanned 26c1da78..e999be7: clean, noreply author.

## 41. G7f-2a booted (2026-12-05): check PASS, 0 resprings, milestone; plans for buffering (G7f-2c) and clients (G7f-2d)
- **Boot:** aa31e1f3, --offset. Check PASS, verdict 1, BB 3 SW 3, 0 resprings, 0 crash reports; no freezes under heavy blur use.
  - 29 map waits outside the lock, longest 632 ms. Two passed after >500 ms (632, 541): each was a respring before. 0 refused.
  - milestone/g7f2a-map-wait-unlocked (local). Report: REPORT-boot-m5-g7f2a-2026-12-05.md.
- **Still open:** severe flicker when an app opens; FW gave up 184 of 539 (34%).
- **Order (alternating, one change per boot):** M1 = G7f-2b (needs the CI add-on) → G7f-2c (buffering) → G7f-2d (SpringBoard).

**G7f-2c: buffering (display only; NativeLegacyDisplay).**
- **Today:** the CPU copy waits for the swap's GPU fence up to sheng-fb-fence=50 ms. At the bound it copies anyway (GAVE_UP), so the scanout gets a half-drawn frame: the app-opening flicker.
- **Change:**
  1. **Give-up = skip:** a given-up swap is not copied. The scanout keeps the last completed frame (the boot framebuffer is the scanout, and the differential copy's shadow stays valid). The swap is still retired as now, so CoreAnimation never blocks (the G7f-1h lesson).
  2. **Late present:** the skipped swap's surface and fence are remembered. If its fence passes before a newer swap is copied and the surface has not been queued again, it is copied then, from the fence timer. An animation's last frame is therefore never lost.
  3. **Newer swap waiting = drop:** when a give-up finds the next swap already queued (G7f-1i's queue), the late frame is dropped and the newer one is waited for. Frames are skipped, not torn.
  4. **"Triple-buffered" here means:** up to CoreAnimation's own three surfaces in flight. The scanout itself is one buffer (no page flip on this display path), so the copy only ever writes completed frames.
- **Counters (FW slot line + dump):** skipped, late-presented, late-dropped (newer swap), late-lost (surface re-queued first).
- **Host tests:** the fence state machine in NativeLegacyRequest.h (skip, late, drop, re-queue cases, with mutants).
- **PASS:** check PASS; the owner sees no half-drawn frames when opening apps; late-presented > 0; 0 resprings.

**G7f-2d: clients, SpringBoard first (icons; CoreImage needs the GPU).**
- AmethystGpuAccelerator.cpp forwards only `backboardd`. It becomes a list, by default {backboardd, SpringBoard}.
- Sandbox: NativeSandboxGrantProcess (one name today) becomes the same list.
- Plugin: the NativeAdrenoMetal.clients file lists the same names.
- NativeAdreno keeps 4 client windows (slots 0-3, then the shared overflow row 4): enough for backboardd + SpringBoard + 2.
- **PASS (owner decision 5):** check PASS; both clients served; at most 1 respring per client in 300 s; 0 stuck jobs; icons drawn by the GPU (the Accessibility/icon CoreImage path).

**Decisions for the owner (recommendation first):**
1. **G7f-2c late present:** yes (skip + late present + drop on newer). Alt: skip only (simpler; an animation's last frame can stay stale until the next swap).
2. **G7f-2c bound:** keep 50 ms. Alt: 33 ms (two frames at 60 Hz; more skips, less lag).
3. **No fence reading (STALLED/UNKNOWN):** copy at once as today. Alt: skip as well.
4. **G7f-2d first list:** backboardd + SpringBoard only. Alt: + Preferences + Spotlight at once (V52's list).
5. **Order:** M1 (when the CI add-on is in) → G7f-2c → G7f-2d. Alt: G7f-2c now, without waiting for CI.

## 42. Owner decisions on section 41 (2026-12-05)
1. Skip + late present + drop on a newer swap.
2. The bound stays 50 ms.
3. No fence reading: copy at once (as today).
4. G7f-2d starts with backboardd + SpringBoard.
5. Build G7f-2c now; M1 when the CI add-on arrives; then G7f-2d.

## 43. G7f-2c booted (2026-12-05): flicker mostly gone, slow; next steps for speed and the G7f-2d plan
- **Boot:** REPORT-boot-m5-g7f2c-2026-12-05.md. The check failed only because the slot width cut the FW line. No milestone.
- **Results:** 225 skipped, 19 late, 195 dropped, 11 lost, 243 stalled (copied at once, half-drawn).
  - Median swap gap 41 ms, mean 64 ms, 9 per second at most.
  - The retired fence trails by 3-4 frames; GX is fixed at 264 MHz.

**G7f-2c-2 (display, small; decision 1):**
- (a) Move skip/late/drop/lost to their own slot line `FL …` so the FW line keeps its G7f-2a shape and the check reads `refused`.
- (b) Stalled = skip unless the word has not moved for 1 s (a real hang copies at once, as before).
- (c) A submit-to-retire latency histogram per frame (CP time), to confirm where the frame time goes.

**Speed, in order:**
1. **G7f-2e GPU clock:** the live hold pins GX at 264 MHz. Raise it to one fixed higher GMU power level (recommended: 492 MHz).
   - Watch the temperatures; fall back to 264 MHz above 70 C.
   - The biggest lever: up to about 1.9x per frame, if the GPU time scales with the clock.
2. **M1 (blur telemetry):** waits for the CI add-on. It measures whether the full-screen blur dominates the material frames.
3. **The CP stall root cause:**
   - Every one of 627 submissions needed the early kick (ek627 ok627, the G7f-1d finding: the CP idles until re-kicked).
   - (c) above shows whether the latency sits in the CP or in the shaders before anyone touches the kick path.

**G7f-2d: backboardd + SpringBoard (owner decision 4, section 42):**
- **Kernel:** AmethystGpuAccelerator forwards a list of names (backboardd, SpringBoard) instead of the backboardd-only comparison. Each forwarded opener has its own counters in the dump.
- **Sandbox:** NativeSandboxGrantProcess grants the same list.
- **Plugin:** the NativeAdrenoMetal.clients file holds `backboardd SpringBoard`.
- **Driver:** 4 client windows (slots 0-3), unchanged.
- **PASS:** check PASS; both clients forwarded and served; at most 1 respring per client in 300 s (decision 5); 0 stuck jobs; 0 dead-client leaks; icons drawn (the CoreImage path).

**Decisions for the owner (recommendation first):**
1. **G7f-2c-2:** (a)+(b)+(c) as one display image. Alt: (a) only.
2. **G7f-2e clock:** 492 MHz fixed. Alt: 615 MHz; or the full DCVS range (larger change, later).
3. **Order:** G7f-2c-2 → G7f-2e → G7f-2d, with M1 slotted in when the add-on arrives. Alt: G7f-2d before the clock.
4. **The G7f-2c milestone:** recorded only after G7f-2c-2 passes (that image carries the same change).

## 44. Owner decisions on section 43 (2026-12-05)
1. G7f-2c-2 carries all three fixes: (a) the FL line, (b) stalled = skip unless the word has not moved for 1 s, (c) the latency histogram.
2. G7f-2e: GX fixed at 492 MHz, back to 264 MHz above 70 C; temperatures logged under load, so a higher level can be tried later.
3. Order: G7f-2c-2 → G7f-2e → G7f-2d; M1 when the add-on arrives.
4. The G7f-2c milestone is recorded when G7f-2c-2 passes.

## 45. G7f-2c-2 booted; G7f-2b (M1) built (2026-12-05)
- **G7f-2c-2:** REPORT-boot-m5-g7f2c2-2026-12-05.md.
  - Stalled copies 0 (was 243); 204 of 319 skipped (26 late, 171 dropped, 7 lost); about 141 finished frames shown.
  - Swap to retire: 35% under 50 ms, median 100-200 ms, longest 10.3 s. Backlog 1-5 frames.
  - Check FAIL on the clock only: the RTC restarted (counter 58 against the floor 55232); the offset image refused it as designed. No milestone (owner rule: only on a passing check).
- **G7f-2b (M1):** G7f-2c-2 + the M1 add-on (CI run 47489867581; d5c82129, owner trust 563df7ce; cdhashes bb3f8fd7/041f6ed2; old add-on in ~/unixnu/gpu-addon-2d9c3790).
  - NativeAdreno be9fc24: 64 telemetry rows, plus native_adreno_metal_row_count for the live dump.
  - Command line + asteroids-blur-trace=1 (974 bytes).
  - Booted stamped, so the RTC offset re-learns (rtc-learn.py after the pull).
  - Replay stand-in hash for new_user_client updated (only the marker rows changed; the stand-in models no markers).

## 46. G7f-2b (M1) booted (2026-12-05): blur rows read; blur fix proposal; G7f-2e corrected
- **Boot:** REPORT-boot-m5-g7f2b-2026-12-05.md. Check PASS; trace data complete. No blur and slower with the trace on: the hooks keep every new texture and sampler alive until an autorelease pool drains.

**Blur fix (proposal):**
1. Every later image drops asteroids-blur-trace=1. The hooks are then never installed, so the M1 add-on behaves like the previous one.
2. Confirm in metal2vulkan (pinned commit from scripts/data/gpu-metal-vulkan-inputs.json, read-only local fetch) how a sampler with mipFilter = notMipmapped is created.
   - Expected bug: mipmapMode NEAREST with maxLod = lodMaxClamp (inf).
   - Fix: minLod = maxLod = 0 (Vulkan's spelling of "level 0 only"), and mipmapMode NEAREST.
   - Also check generate_mipmaps: a blit chain with linear filtering, each level from the previous one.
3. The fix goes into drivers/AdrenoMetal/bridge/patches (CI applies them), then one add-on CI run (the owner runs it), with a host test in the bridge for the sampler mapping.
4. If the trace is ever needed again: plain C IMPs marked ns_returns_retained (no extra reference, no autorelease), no NSString per call.

**G7f-2e, corrected:**
- The GPU's level table has no 492 MHz. Levels: 264, 362, 510, 644, 688, 763, 895, 960, 1050 MHz; the top is 1050, not about 680 as section 43 said.
- This build already votes 264 (level 1), 510 (level 3) and 763 (level 6), with verified votes and bandwidth rows (G7b/G7c; 763 MHz booted in G7c). amethyst-gpu-level=3 = 510 MHz.
- **Changes:**
  - (a) The live hold starts only at level 1 (AmethystGpuCxProbe.cpp: gG7dHold requires perf == 1). Allow 3.
  - (b) At 70 C the hold closes the service (AG7D_HOT) today. With level > 1, vote level 1 (264 MHz) once instead and keep serving; close only if it still reaches 70 C at level 1.
  - (c) Log the level and the GPU/CPU temperatures in each 10 s dump (the "temps under load" record).
- **Decision for the owner:** 510 MHz (level 3, the closest to 492). Alt: 362 MHz (needs a new verified table row), or 763 MHz.

## 47. Owner decisions on section 46 (2026-12-05)
1. G7f-2e at 510 MHz: the live hold runs at level 3; at 70 C it drops to 264 MHz and keeps serving; the level and temperatures are logged every 10 s. 763 MHz in a later boot if the temperatures stay well under 70 C.
2. Read-only fetch of the pinned metal2vulkan commit: check the "not mipmapped" sampler LOD (clamp to 0) and mipmap generation; prepare the bridge patch + host test; the owner starts the add-on CI run when told.
3. asteroids-blur-trace=1 is dropped from all later images.

## 48. G7f-2e built; metal2vulkan read (2026-12-05)
- **G7f-2e (image 360bd2eb, chain gate PASS):** amethyst-gpu-level=3.
  - The live hold now runs at level 1 or 3.
  - At 70 C (level above 1) the probe votes level 1 once through G4f's HFI transport. The new guard rule ag5_check_revote allows exactly one armed doorbell for exactly the level-1 packet (host test check-gpu-g7f2e.c, 14 cases, 9 mutants killed). If that vote fails, or 70 C comes back at 264 MHz, the service closes as before.
  - A "g7f2e t=N s level K kHz temps … max …" line every 10 s.
  - Chain test updated: hold-level3 now holds (same device accesses as the held runs); two mutant sites moved to the new text.
  - Not exercised on the host: the hot re-vote itself (the chain has no level-3 live-hot scenario with an HFI reply); only the guard rule is tested.
- **metal2vulkan @624bab3 (read-only fetch, ~/unixnu/.scratch/m2v-624bab3):** the section 46 hypothesis is refuted.
  - NotMipmapped samplers get NEAREST with maxLod 0.25 (Vulkan's recommended emulation, base level only), or [0, 0] for Metal's own anisotropic case.
  - generate_mipmaps is a blit chain (a compute filter where blits cannot filter).
  - So no bridge patch yet, and no add-on CI run.
  - Next suspects: the blur shader's own sample LOD (constexpr samplers or level()/bias() operands in the AIR to SPIR-V translation, which B4's runtime-sampler trace cannot see), and CoreAnimation choosing a level for a backdrop that is already tiny (32x8). Needs a shader-side look (the blur's pipeline functions) before any patch.

## 49. G7f-2e booted (2026-12-05): 510 MHz PASS, milestone; DVFS + thermal plan; blur status
- **Boot:** REPORT-boot-m5-g7f2e-2026-12-05.md. Check PASS, 0 resprings. milestone/g7f2e-gx-510 (local).
  - 82% of frames ready (264 MHz: 34%); 14% skipped (64%).
  - FT: 85% inside 50 ms, longest 346 ms (10.3 s). Backlog 0-1 for 423 of 474 frames.
  - Peak 58.8 C during start-up and first use, then 43-50 C.

**Level table:**
- Built in: 264 (1), 510 (3), 763 (6), with vote, dependency and bandwidth rows verified against the firmware's acknowledged tables.
- 895 (7), 960 (8), 1050 (9): their bandwidth rows are in the acknowledged table (indices 6, 7). Their vote and dependency words come from the same performance table the firmware acknowledged at start-up, re-derived as G7c did for 763, with a host test against the logged table.
- One new level per boot, as the owner set: 763 → 895 → 960 → 1050.

**G7f-2f (next boot): fixed 763 MHz.**
- The hold accepts levels 1, 3, 6; amethyst-gpu-level=6.
- The 70 C re-vote to 264 stays. The 10 s line shows the headroom.

**G7f-2g: dynamic DVFS + thermal (needs 763 PASS first).**
- **Guard:** the armed re-vote generalizes from "level 1 only" to "any level of the closed table at or below the boot's cap". Still one armed doorbell per vote; at most one vote per second.
- **Load signal (1 s tick in the hold):** from the display's counters already in the kernel (FD backlog at each swap's first poll, give-ups) and the fence lag (submitted - retired).
  - Up one level after 2 s with backlog >= 2 at most swaps or give-ups above 10%.
  - Down one level after 5 s with backlog 0 and no give-ups.
- **Thermal, on the hottest GPU sensor, overriding load:**
  - At 70 C: one level down every 5 s while still at or above 70 C; no step up until below 65 C (5 C hysteresis).
  - At 75 C: straight to 510.
  - At 80 C: 264 and stay there (the cap).
  - At 85 C: the service closes (Linux's first trip).
- **Log:** each change as "g7f2g t=N s level A -> B kHz (load|heat) temps …", plus the 10 s line.
- **Host tests:** the governor as a pure step function (load and heat traces in, levels out) with mutants; the guard with every level, the cap and the rate limit.

**Blur:**
- The section 46 patch idea does not apply: metal2vulkan already clamps NotMipmapped to level 0 and builds mipmaps correctly (section 48). There is no LOD-clamp patch to make, so no add-on CI run yet.
- Next: find the blur's own sampling, via the shader functions CoreAnimation's blur pipelines use and how metal2vulkan-air translates their sample level()/bias()/min_lod_clamp operands.
  - The bridge already names pipelines in its telemetry; the next diagnostic is a pipeline-name row for passes into the tiny targets (32x8, 64x128), with no hooks: the bridge's own counters.

**Decisions for the owner (recommendation first):**
1. Next boot G7f-2f = fixed 763 MHz. Alt: go straight to DVFS with cap 763.
2. DVFS load signal = display backlog and give-ups. Alt: GPU busy time from the RBBM performance counters (more accurate, new reads).
3. Thermal thresholds 70 / 75 / 80 / 85 C as above.
4. The blur: a pipeline-name diagnostic (bridge counters, needs one add-on CI run). Alt: read the AIR translation first, without a boot.

## 50. Owner decisions on section 49 (2026-12-05)
1. G7f-2f: fixed 763 MHz next.
2. The DVFS load signal = the display's queue depth + give-ups.
3. Thermal 70 / 75 / 80 / 85 C.
4. Blur: read metal2vulkan's shader translation first (no boot, no CI); a diagnostic CI run only if needed.
5. Order after G7f-2f: G7f-2d (backboardd + SpringBoard, icons), G7f-2g (DVFS), then the climb 895 → 960 → 1050.
6. Push the g7f2e milestone (scan, no force).

## 51. G7f-2d booted (2026-12-05): SpringBoard on the GPU, milestone; icons still missing; G7f-2h proposal
- **Boot:** REPORT-boot-m5-g7f2d-2026-12-05.md. Check PASS, 0 resprings, SW 7. 94% of frames ready. milestone/g7f2d-springboard (local).
- **Accessibility crash:** Preferences takes CoreImage's EAGL path (no Metal device: not on the client list) → CI::GLContext → NULL.
- **Icons:** the opener record names only the first 3 openers, so the refused icon process is not visible.

**G7f-2h (proposal): name every refused opener, then widen the list to 4.**
1. **Telemetry:**
   - The accelerator keeps up to 8 distinct refused process names with counts, logged at 30 s and 300 s as "g7f2h refused openers: NAME xN ...".
   - No behavior change; it shows exactly who asks for a Metal device (iconservicesagent, lsd, Preferences, widgets...).
2. **amethyst-gpu-clients=4:** backboardd, SpringBoard, iconservicesagent, Preferences, in both the forward and the sandbox grant.
   - Process names hold 16 characters, so "iconservicesagent" appears as "iconservicesagen". The forward must compare the first 16 characters, as the zzw grant already does; a host test case and a mutant cover it.
   - The argument is the same length, so the command line stays at 995 bytes.
3. **Risks:**
   - A third and fourth client each map their own address space: the slot peaks are 4.1-4.9 GiB per client today, so VM/wired pressure is watched in the W1 [mem] slot.
   - The dead-client path runs when Preferences is closed.
   - Before building, check that NativeAdreno's client slots and the board context allow 4 connections; refuse the build otherwise.
- **PASS:** check PASS, at most 1 respring, Accessibility opens, the icons appear (or the refused-opener line names the process still missing).

**Decisions for the owner:**
1. Build G7f-2h with both parts in one boot (recommended), or the telemetry alone first.
2. The 4 clients: backboardd, SpringBoard, iconservicesagent, Preferences (recommended). Alternative: give the 4th slot to whatever the telemetry names first.

## 52. Owner decisions on section 51 + touch preset (2026-12-05)
- G7f-2h: both parts in one boot (refused-opener names + amethyst-gpu-clients=4: backboardd, SpringBoard, iconservicesagent [16-character match], Preferences). The driver's connection limit is confirmed first. Built before the touch preset.
- Touch preset (PLAN-touch-preset.md): 1 sheng-touch-hid=1 stays explicit (saves 143 bytes, no UniXNU change); 2 explicit arguments override the preset; 3 order G7f-2h → touch preset → G7f-2g.
- Push the g7f2e/g7f2f/g7f2d milestones (scan, no force).

## 53. G7f-2h booted (2026-12-05) + G7f-2i: every process on the GPU
- **G7f-2h:** REPORT-boot-m5-g7f2h-2026-12-05.md. Check PASS, Accessibility opens, icons still missing.
  - iconservicesagent never opened.
  - Refused: mediaserverd, WidgetRenderer_D, CollectionsPoste, PhotosPosterProv.
- **G7f-2i (owner request):** amethyst-gpu-clients=9 forwards every named process.
  - **Grant:** the zzw patch has no wildcard (the v47 lesson), so the grant lists the system askers: backboardd, SpringBoard, iconservicesagent, Preferences, Spotlight, mediaserverd, WidgetRenderer_D, CollectionsPoste, PhotosPosterProv. Apps open through their own profiles (as SpringBoard and Preferences did on V47).
  - **Limits checked:**
    - no connection cap (sheng-gpu-metal-opens unset);
    - an address space per connection (65536 ASIDs);
    - queue ranges 4 GiB each, by a 32-bit counter;
    - 4 memory rows plus a shared overflow row;
    - 8 named client records (null when full; every caller checks).
    - Overflow therefore degrades to shared rows and unnamed records, never a refusal or a write past a table.
  - **Telemetry at 30/120/300 s:** forwarded openers by name (16 names, opens/refusals, the plugin's marker opens included); GPU memory per slot (named) + overflow, live/peak MiB, total; refused openers (expected: none).

## 54. G7f-2i booted (2026-12-05): FAIL -234; G7f-2h milestone; fixes (G7f-2j)
- **Boot:** REPORT-boot-m5-g7f2i-2026-12-05.md. milestone/g7f2h-four-clients recorded (local); G7f-2i gets no milestone (check FAIL).
- **Stage fix:** the G7f-2i expectation named backboardd as the first opener; mediaserverd opened first. It now expects only the line's start.

**Proposed fixes:**
1. **Teardown retry resumes where it failed (NativeAdreno, new commit on be9fc24):**
   - The connection remembers its finished steps (released, forgotten, destroyed), so a retry starts at the first unfinished step instead of releaseAll again.
   - Host test: a teardown failing at step 2 then retried finishes; mutants for re-running step 1 and skipping step 2.
   - The -234 verdict should then clear within the retry window.
2. **WidgetRenderer off the GPU until its crash is understood:** clients=9 minus a deny list of one name (WidgetRenderer_D, by 16 characters).
   - It is refused as in G7f-2h, where widgets didn't crash it.
   - The NULL call in RenderBox's encode is symbolicated offline from the crash's RenderBox offset (the call site's target names the missing Metal/bridge entry point), then fixed in the bridge.
3. **Respring evidence:**
   - Log every exit of backboardd/SpringBoard with its signal and exit reason from the kernel's proc-exit path (existing amethyst-exit-reason hook, extended to exits without a reason string: pid, name, signal, uptime).
   - Also log the first 10 s of opens by new processes after a respawn.
4. **Icons:**
   - Log process launches and exits of iconservicesagent, lsd and the icon-cache XPC services (the same hook).
   - Count lsd's sandbox denials by operation (one row), to see whether lsd fails on the icon-cache store, so the next boot shows why the icon renderer never runs.
   - No GPU change until that shows a GPU cause.

**Decisions for the owner:**
1. Build G7f-2j with fixes 1-4 in one boot (recommended), or the teardown fix alone first.
2. The WidgetRenderer deny list (recommended), or keep it on the GPU to reproduce the crash.

## 55. G7f-2j built (2026-12-05): owner decisions on section 54 (all four fixes, one boot)
1. **Resumable teardown:** NativeAdreno fe5f340 (branch amethyst-g7f2j, local).
   - The connection records the finished steps (released, forgotten); a retry resumes after them.
   - Replay S5 reproduces G7f-2i: a second connection's forgetVm times out on another client's stuck job, then 20 hangcheck retries. With the old behaviour (mutant): RETRY_STEP 1, e00002d8, the phone's exact signature. Fixed: step 2, timeout until the job retires.
   - teardown and nativeAdrenoReap are now pinned by hash, so the stand-in cannot drift.
   - Remaining risk: forgetVm waits for every client's work (waitAll), and the retries get 1 ms, so under continuous load from many clients a retry can keep timing out. Watch "pending"/"oldest" in the g7f1d line.
2. **amethyst-gpu-clients=8:** every process but WidgetRenderer_Default (16 characters: WidgetRenderer_D). Its grant drops the renderer.
3. **Exit watch:**
   - The accelerator records backboardd's and SpringBoard's pids at their opens. The probe checks proc_name(pid) every second and logs "g7f2j exit: NAME pid N gone by t=..., uptime ...". A respawn whose open lands before the check counts as an exit too.
   - The signal itself needs a kernel hook (no XNU source here); an exception or exit-reason line just before means a crash or a reasoned exit, none a plain kill.
4. **Icon processes:** scripts/log/icon-report.py (host) groups starts, corpses, EXC_RESOURCE, exit reasons and Sandbox/Protobox denials by operation.
   - On G7f-2i: iconservicesagent never started.
   - lsd: pid 89 from 79 s, a corpse at 117 s, ActiveSoft 16 MB at 118 s, 185 Protobox denials, 184 of them "syscall-mig 139" (a MIG message its protobox filter refuses).

**WidgetRenderer crash decoded (for later):**
- All 3 reports are identical: RenderBox (uuid 947fcce5-1883-3b77-8d1e-04625b7e8eb4) +0x29080 in RB::RenderFrame::encode, pc 0, x0 = 0 (the receiver), x1 = setDepthStencilState:.
- RenderBox calls the encoder's setDepthStencilState: through an implementation pointer it took from the encoder's class; the encoder is nil, so the pointer is NULL.
- So the bridge returned nil from the render-command-encoder creation for RenderBox's pass. The likely cause is a pass descriptor it refuses (a depth/stencil attachment: format, memoryless storage or MSAA). The missing piece is not setDepthStencilState: itself.
- Next: the plugin's encoder-creation failure path should log the refused descriptor (one B row: attachments, formats, storage modes, sample count), with WidgetRenderer back on the GPU for that boot.

## 56. G7f-2j booted (2026-12-05): PASS, 0 resprings; next order
**Result (offset boot, check PASS, g7f1 verdict=1, msgbuf not wrapped, 406 s):**
- Owner: OK CODE 1, BB 15 SW 37, lock screen survived 30 s, apps open/switch/swipe away cleanly, icons still missing.
- Teardown: "failed 0 ... pending 0 retries 0" on every g7f1d line. No "g7f2j exit" line: backboardd and SpringBoard never died.
- WidgetRenderer_D refused 44x by t=120 s as designed; it ran without the GPU and did not crash.
- Map waits 15, 0 timed out, longest 176 ms. Peak 58.0/58.4 C at 763 MHz.
- Crash reports: 7 WebContent = EXC_CRASH SIGKILL CODESIGNING (JIT/code signing, not GPU); 2 SiriSearchFeedback = parsecd feedback stubs. Neither one is new to the GPU work.
- Watch: bo made climbs 12 -> 1852 (2661 MiB) by 300 s, with deferred frees mostly 0 and wired ~1.7 GiB. The pool is the free list (pool full = made), but by the next boot confirm that made minus freed stays bounded (a fully reaped client's BOs return).
- Icons (icon-report.py): unchanged from G7f-2i. iconservicesagent never seen. lsd pid 85 from 77 s, corpse 115.9 s, EXC_RESOURCE ActiveSoft 16 MB (non-fatal) 116.9 s, 185 Protobox denials: 184 "syscall-mig 139", 1 "syscall-mig 63".

**Milestone:** milestone/g7f2j-eight-clients (all clients but WidgetRenderer on the GPU).

**Next, in order (owner, 2026-12-05):**
1. **Icons (no GPU change, own stage G7f-2k):**
   - a. Name MIG 139 and 63. Protobox numbers the kernel's MIG routines by their index in the filter's table, not the msgh_id. Map them from the kernelcache's MIG subsystem tables (offline, no phone), then decide whether the refusal comes from our kernel (a routine we stub or renumber) or is stock behaviour that lsd tolerates on real hardware.
   - b. lsd memory: 16 MB ActiveSoft is the stock jetsam limit. Check whether the 184 refused calls make lsd retry and grow (the corpse comes about 40 s after the denials start). If they do, fixing 1a fixes the limit too. Fall back to a debug boot-arg that raises lsd's limit only, so the two causes can be told apart.
   - c. iconservicesagent never starts. It is launch-on-demand (a Mach service that SpringBoard/lsd look up). Log the launchd lookups of com.apple.iconservices* and their result (one probe line per lookup) to see whether nobody asks or the ask fails. Likely chain: lsd is stuck, so the icon database never gets an answer and nobody requests icons.
2. **WidgetRenderer encoder (G7f-2l):** the plugin's render-command-encoder failure path logs the refused pass descriptor as one B row (attachments, pixel formats, storage modes incl. memoryless, sample count, load/store actions). WidgetRenderer goes back on the GPU for that boot (clients=9) with the RenderBox crash expected. 3 crash reports + the B row = the PASS signal; then fix the refusal in metal2vulkan.
3. **Touch preset** (PLAN-touch-preset.md, decided in section 52): build after 1-2. The command line is at 995/1000, so check `cmdline` first.
4. **G7f-2g DVFS** (section 50: 70/75/80/85 C steps, load = queue depth + give-ups), then the climb 895 -> 960 -> 1050.

**Decisions for the owner:**
1. Icons first as planned, or WidgetRenderer first (it is one plugin change with a known crash, so the boot is cheaper)?
2. 1b fallback: allow a debug-only lsd memory-limit raise if 1a doesn't explain the growth?
3. Can 1c (launchd lookup probe) ride in the same boot as 2 (one image, two independent probes)?

## 57. G7f-2k built (2026-12-05): owner decisions on section 56
**Decisions:** 1 icons first (G7f-2k, kernel/log only); 2 yes, a debug-only lsd memory-limit raise, but only if the denials don't explain the growth (a later stage, not in G7f-2k); 3 separate images (WidgetRenderer back on the GPU changes behaviour: G7f-2l on its own). Added: G7f-2k logs whether a closed client's GPU buffers are freed.

**Offline findings (no phone):**
- The stock root (044-76040-038.dmg) has /System/Library/CoreServices/iconservicesagent, plus `_iconservices` (uid/gid 276) in passwd and group.
- LaunchDaemons/com.apple.iconservices.iconservicesagent.plist: MachServices com.apple.iconservices, RunAtLoad false, UserName _iconservices. So launchd starts it only on the first lookup of com.apple.iconservices.
- In G7f-2j's slots, BO "made" is a running total. Live at 300 s was 643 MiB (backboardd 491), and backboardd's row alone had made 1850, freed 343. So the 1852/2661 MiB figure is creations, not live memory. What remains open is whether a closed client's row drains.

**G7f-2k (image boot-m5-g7f2k.img, G7f-2j otherwise unchanged, cmdline 995 bytes):**
1. **Kernel patch patches/xnu/amethyst-icon-watch.patch.** No new boot argument: it reads bits of amethyst-exc-log, which goes from 1 to 7 (bit 1 is the old exception log).
   - Bit 2 is in osfmk/kern/ipc_kobject.c, where mac_task_kobj_msg_evaluate refuses a kobject MIG call (this is what makes the Protobox "syscall-mig N" line). It logs `amethyst-mig-deny: pid (name) msgh_id M filter idx I kotype K kr X; this pair n, all N; footprint KiB` for the 1st, 2nd, 4th, 8th ... refusal of each (msgh_id, name), 32 pairs.
   - Bit 4 is in bsd/kern/kern_exec.c: every failed posix_spawn by launchd (pid 1) gives `amethyst-spawn-fail: launchd spawn of PATH failed errno E`. First 64, then every 64th.
2. **GPU probe (archive libAmethystGpuG7f2k.a, NativeAdreno fe5f340 unchanged):** `g7f2k close` lines.
   - The row each client record had while live; at the close, that row's live KiB and made/freed; the same 5 s later, with "row unowned" or the new owner.
   - At 300 s: `g7f2k closes t=300 s: N seen; unowned rows drained to 0: D; kept: K rows X KiB`.
   - Host test check-gpu-g7f2k.c (ag7f2k_* in AmethystGpuG7d.h).
3. **icon-report.py** groups the new lines: MIG refusals by msgh_id with first time, idx, kotype and count; lsd's footprint at each logged refusal; launchd spawn failures.

**How to read G7f-2k:**
- lsd msgh_id: 3400s = task, 200s = host, 4800s = mach_vm, 2800s = io_* (IOKit), 3200s = mach_port. The kotype says which object.
- Footprint climbing with the refusal count means the denials drive lsd's growth, so fix the refusal and the limit goes away. If the footprint is flat but the limit is still reached, decision 2 applies (debug-only lsd limit raise, its own stage).
- An `amethyst-spawn-fail` for iconservicesagent means launchd tried and the kernel refused. No such line and no start means nobody asked, which points back at lsd.
- No amethyst-mig-deny line at all, while Protobox lines still appear, means the refusal comes from another path (not the kobject filter): the hook moves next time.
- Buffers: "kept" > 0 for an unowned row = a closed client's BOs never freed (driver fix). "drained 0 ... kept 0" = freed; then the wired gap is the render server's own 1500 live BOs.

## 58. Plan order from G7f-2k on (owner, 2026-12-09)
1. **Finish G7f-2:** the icon fix (only if it is simple; it follows from G7f-2k's log), then the touch preset (PLAN-touch-preset.md).
2. **Then alternate Wi-Fi and G8:** W0 → G8a → W1 → G8b → W2 → G8c → W3 → G8d → W4 → W5 (sub-stages as needed).
   - G8a is host only, so the first boot after W0 is W1.
   - Buffering improvements (G7f-2c/2c-2 backlog, skipped frames) go into **G8b**, together with the 60 Hz presenter.
   - Before W0, pull filipnavara's latest asteroids Wi-Fi changes (done 2026-12-09: 73838fd → 699a7b7, PLAN-wifi.md section 20).
3. **Parked until after W4 and G8d:** the WidgetRenderer encoder (G7f-2l), brown blur, DVFS (G7f-2g), and the clock climb above 763 MHz (895/960/1050).
   This replaces the order in sections 50 and 56 where they differ.

## 59. G7f-2k booted (2026-12-09): check PASS, 0 resprings; icon lines read
Owner: --offset, OK CODE 1, BB 15 SW 35. Log ~/unixnu/logs/m5-gpu-g7f2k/untagged-364e6256 (374 s, msgbuf not wrapped, max 61.9/63.1 C, 1 crash report = SiriSearchFeedback).

**Icon lines (amethyst-exc-log=7):**
- **launchd spawn failures:** one, /usr/libexec/HorizonSetup errno 2 (absent binary, harmless). No line for iconservicesagent, and iconservicesagent never ran. launchd was never asked for com.apple.iconservices (RunAtLoad false, on-demand only), so the gap is upstream of launchd: no client looked it up.
- **MIG kobject-filter refusals:**
  - lsd: msgh_id 2884 = io_service_add_notification_bin_64 on the IOKit main device port (kotype 19, filter idx 139), >= 128 times from 83 s to about 100 s, then it stops (no 256th). Once, 2806 = io_registry_create_iterator (idx 63).
  - Also CloudKeychainProxy 2880 io_service_get_matching_service_bin x2 and DumpPanic 1000 clock_get_time x4: unrelated.
- **lsd footprint at the refusals:** 10.5 MB at the first one, then 4.9-6.5 MB flat through refusal 128. The refusals do not drive lsd's growth.
- **The 16 MB limit:** lsd hit ActiveSoft 16 MB at 121 s (corpse at 120.3 s), marked non-fatal. lsd was not killed (started once, pid 90).
- **So neither hypothesis explains the missing icons:** denials don't grow lsd, and the limit doesn't kill it. Decision 2 (lsd limit raise) is not warranted: a soft limit raise would change nothing visible.

**Buffer close lines:** 8 closes, every one "row not seen while live", so the 300 s summary (drained 0, kept 0 rows 0 KiB) proves nothing either way.
- The record is per process name, and the closes seen are short connections that open and close within one probe second (the discovery opens; backboardd's and mediaserverd's refused re-opens, 59052/59049 and 57/55, the same counts as G7f-2j).
- The long connections never closed. Live rows at 300 s: backboardd 553, mediaserverd 36, SpringBoard 40, CollectionsPoster 0, overflow 81 = 711 MiB total.
- Not a leak signal. Buffer-reclaim questions move to G8b (buffering).

**Tool:** icon-report.py timestamps fixed (it read -1 s when msgbuf glued the line), and msgh_ids are named.

**Icon fix: not simple, so not done.** What we know: lsd wants an IOKit notification for some service that it is refused, and no client asks iconservices. The service lsd waits for is unknown.

**Proposal G7f-2k2 (kernel log only, no behaviour change):** at a refused 2884/2880/2806, unserialize the matching dictionary (OSUnserializeBinary on the request's inline data, kernel side, bounded to 512 bytes) and log the IOProviderClass/IONameMatch/IOPropertyMatch keys, once per (process, dictionary).
- That names the service lsd (and possibly SpringBoard's icon path) is waiting for.
- The fix is then either a stub service/property, or proof that icons need something else.
- Recommended: ride in the touch-preset image (both are low-risk: one is log-only, the other command-line only), so G7f-2 still closes in one boot. Alt: its own boot before the touch preset. Alt: park icons with the other parked items.

## 60. G7f-2t, the G7f-2 closing boot (owner, 2026-12-09)
**Decisions:** icons option 1 (the lsd IOKit-request log rides in the touch-preset image); the lsd memory-limit raise is dropped (§59: the limit is non-fatal). Wi-Fi upstream re-fetched: still 699a7b7.

**Image boot-m5-g7f2t.img = G7f-2k with two changes:**
1. **Touch preset** (PLAN-touch-preset.md, §52 decisions: hid explicit, explicit wins).
   - scripts/log/AmethystTouchPreset.h: table snapshot 2, preflight 1, loopback 1, gate 3, goodix 1, events 2. amethyst_touch_arg(): explicit, else the table when amethyst-touch=1 exactly, else absent.
   - Five call sites in the touch archive. package/AmethystHomeOnce.cpp carries the gate entry inline (built in the UniXNU tree), and the host test checks it against the table.
   - Line at the touch start: `AMETHYST TOUCH: preset 1: snapshot 2 preflight 1 loopback 1 gate 3 goodix 1 events 2 hid explicit (explicit: none)`.
   - Touch archive rebuilt into touch-build-g7f2t (build-touch.py AMETHYST_TOUCH_OUT). The Nov 20 touch-build archive stays as it is for older stages.
   - Objects: only Snapshot, LoopbackStage and GoodixStage differ, with the same 58 globals.
   - Command line 995 → 855 bytes.
2. **amethyst-exc-log=15** (bit 8 in amethyst-icon-watch.patch): at a refused IOKit request 2880/2884/2806, one `amethyst-mig-match: pid (name) msgh_id M type|plane T; matching N bytes: s1|s2|...` line.
   - The line holds the printable runs of the binary-serialized matching dictionary: keys such as IOProviderClass/IONameMatch and their values.
   - Once per distinct (process, id, request), at most 32.
   - Reads are bounded by req_data..trailer and the MIG limits (128 / 4096).
   - Host test under ASan: decodes all three kinds; silent on a duplicate, a truncated request, counts over the limits, a bogus length or another id; stops at 32.

**Tests:** check-touch-preset.c PASS, 5 mutants caught (dropped entry, changed value, explicit not winning, any non-zero preset, HomeOnce gate); check-touch-snapshot/goodix PASS.

**How to read G7f-2t:**
- An amethyst-mig-match line for lsd 2884 names the class or property it waits for. Is that service absent from our ADT/IOKit? If so, the icon fix is a stub service or property (G7f-2 follow-up or parked, the owner's call).
- No mig-match line while the mig-deny lines still appear means the request layout differs: the dictionary is out-of-line (the _ool variants), and the hook moves next time.
- Touch: the preset line with "explicit: none", the loopback match=1 and DMA rc=0 lines, and the owner's taps and swipes.

## 61. G7f-2t booted (2026-12-09): check PASS; 2 resprings = SpringBoard's Metal device lost (not touch)
Owner: touch tap/swipe/keyboard work; respring #1 on the first keypress, #2 on its own on the home screen. Log ~/unixnu/logs/m5-gpu-g7f2t/untagged-5d297d28.

**"backboardd 8 s slower" is a misreading:** the summary's BB/SW are counts from the g7f1 verdict line (served opens / CPU switches), not seconds. 23 served vs 15 = the two SpringBoard respawns and the new clients' opens.

**(a) Touch preset: no effect.**
- Touch lines are identical to G7f-2k except DMA addresses and one IRQ sample count (486 → 489 of 500).
- Touch starts 4.4 s after the msgbuf's first line (G7f-2k: 4.5 s).
- Preset line present with "explicit: none".

**(b) Memory: no jetsam line, no memorystatus kill.** SpringBoard's GPU peak is the same as G7f-2k; vm free 3 GiB at the crash.

**(c) GPU:**
- The ring is healthy: hangs 0, faults 0, poisoned 0, submits 1832/1832 completed, map waits longest 91 ms with none refused.
- One teardown timeout (e00002d6 step 2) at 216.8 s, finished by its retry.

**The resprings (crash reports):**
- **#1** (uptime 260): SIGABRT in RenderBox `RB::Device::Device` ← `+[RBDevice sharedDefaultDevice]` ← `RBSymbolLayer updateForTime:` (an animated SF Symbol). The precondition, read from the 21H461 dyld cache at RenderBox+0x28224, is "unable to create quad buffer" (a nil newBufferWithBytes).
- **#2** (uptime 330): SIGSEGV pc 0 at RenderBox+0x29080 `RB::RenderFrame::encode`, a call on a nil encoder: the WidgetRenderer signature (G7f-2i), now in SpringBoard.
- **Driver client text for SpringBoard:** "surface import refused: no-copy buffer: DeviceLost" (256.8 s), "buffer refused: buffer: DeviceLost" (266.8 s), "commandBuffer refused: DeviceLost" (336.9 s).
- Metal2vulkan refuses every creation once its device is marked lost, and RenderBox aborts or crashes on the nil it gets.

**Timeline:**
- 254.6 s: the keyboard processes start (kbd, InputUI).
- 255.5 s: MobileSMS starts; its GPU device fails: "no-cachedir device: Vulkan(-3)". RecentsAvocado is also refused, by the sandbox (iokit-open-user-client).
- 256.8 s: SpringBoard's device is lost, then crash #1.
- The respawned SpringBoard reports DeviceLost again within about 10 s (266.8 s), then crash #2.
- G7f-2k had no keyboard use, and its GPU archive is identical, so this is not a G7f-2t regression. G7f-2k most likely just never hit it.

**What marks a metal2vulkan device lost (m2v 624bab3):**
1. A read of a released host import, i.e. a no-copy buffer whose pages are gone (buffer.rs `pages()` → mark_lost, counter host_imports_lost).
2. Turnip returning VK_ERROR_DEVICE_LOST from a submit or wait (device/submit.rs, completion.rs, group.rs).
- The first symptom logged is a surface import, which points at (1): SpringBoard hosting the new CPU-rendered keyboard/Messages surfaces. Not proven: neither the plugin nor the driver logs which path fired.

**Proposal G7f-2u (log only, driver side, no CI):**
- Per connection, record the first non-zero status the driver returns for submit / wait / map / import selectors (process, selector, status, t), and log it at the next dump.
- No error returned to SpringBoard before its DeviceLost means path (1) (host-import residency), which is fixed in the plugin/m2v residency policy. An error means path (2), which is fixed in the driver.
- Repro: open Messages, press one key, return home.
- Alternative: park it with the WidgetRenderer encoder (same nil-encoder family) and go to W0. That leaves typing → respring in place.

**Icon clue:**
- lsd: `amethyst-mig-match: pid 87 (lsd) msgh_id 2884 type IOServiceMatched; matching 52 bytes: IOProviderClass|IONetworkController`, plus 2806 io_registry_create_iterator on plane IODeviceTree.
- lsd keeps asking to be told when a network controller appears; there is none (no Wi-Fi). Others: CloudKeychainProxy 2880 IOProviderClass AppleKeyStore (unrelated).
- So the icon question now ties to networking. It costs nothing to re-check icons after W3 (en0 present): if icons appear then, no stub is needed. Alt: an IONetworkController stub before then (behaviour change, its own stage).
