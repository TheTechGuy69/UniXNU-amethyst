# PLAN-gpu-GR: GPU hang recovery (2026-12-23, plan only, nothing built)

**CLOSED (owner 2026-12-30), last boot gr2f-log.** Open: the GPU memory fault below 4 GiB, and hangs despite the reset before every job. Both are checked again with NativeMetal (PLAN-min-boots.md section 0). The kernel parts (hang recovery, capture, fault record) stay in.

Base: A9 tree (w5c 1ff03cc, image boot-m5-w5c-a9.img 55ae1a87 stays untouched). Driver used by A9: NativeAdreno ba74198.
Log: logs/m5-w5c-a9/untagged-72455544/msgbuf.txt (L = line). Linux = torvalds master drivers/gpu/drm/msm, Turnip = mesa main.
GOAL: a stuck WebKit GPU job costs only that page. No respring, no -802, the home screen keeps working.

## 1. Why did fence 4545 hang?
- **Not "our 2 s limit too short".** PROVEN: completed fence stays 4544 from 352.9 s (L3339) to the last row at 376.8 s (`completed fence 4544,
  last submitted 4552`, 24 s). A longer limit would only have delayed the same failure.
- **The CP was not making progress.** PROVEN (code + log): hangcheck counts a hang only after 4 x 500 ms with no change in IB1/IB2 base,
  remaining words or ROQ (NativeAdrenoSubmit.cpp:597-624). `hangs` reached 4, then 6 (L3548, L3697). The stall words `00000bd8 00000bf7` are
  identical at 362.8 and 365.8 s (L3567, L3716). Reading those two words as rptr and wptr is a GUESS.
- **No fault.** PROVEN: gpu faults 0 (L3506). The stall_mem rows hold no SMMU fault (deadbeef fill).
- **Whose job:** WebKit's (conn 13, com.apple.WebKit.GPU). PROBABLE: the owner tag "com.appl" matches it, it is the only com.apple client with
  a GPU connection, and a table switch needs an idle GPU (useVm), so nobody else could run in front of it.
- **Real GPU hang or a wait that is never signalled?** UNKNOWN. Nothing logged tells them apart: a shader loop, or CP_WAIT_REG_MEM/semaphore
  on memory that never changes. GR-1 (below) logs the CP opcode at rptr to answer this. Either way, recovery is the same.

## 2. Fixes, smallest first
| | Works with the CP stuck? | Risk | Size |
|---|---|---|---|
| a. Longer limit for non-display clients | **No.** The job never finished (24 s+). No preemption: one ring, one TTBR0 switched by the CPU after a drain (PROVEN: no ring switching or context save in the driver). Linux cannot preempt a stuck draw either: its preemption waits 10 s, then recovers (a6xx_preempt.c:294). | low | ~5 lines |
| b. Fail only the owner's context | **Only half.** The display's frames queue behind the stuck job on the same ring (PROVEN: single ring). Blaming the right client stops the wrong one dying, but the screen stays frozen until the CP moves. | low | ~60 lines |
| c. Reset the GPU, run bring-up again, replay the healthy clients | **Yes.** This is the only option that moves a stuck CP. Most of the replay already exists: recover() finds the guilty job, retires its fence and replays the rest (Submit.cpp:625-680, PROVEN), but nothing installs the hook (`restart hook 0`, L3548; native_adreno_set_restart has no caller, PROVEN). | **high**: a reset path has never run on this GPU | ~400-600 lines + host tests |

**Why everyone got DeviceLost today.** PROVEN by code:
- The 2 s busy bound is one counter for the whole driver (busy_, Submit.cpp:176-186). It answers kIOReturnTimeout to **whichever waiter
  submits next**, here backboardd and SpringBoard, never to WebKit.
- Turnip turns a failed submit into a lost device (vk_device_set_lost "submit failed", tu_knl_drm_msm.cc:1286 per agent 2; I have not read the
  Mesa line myself, so its exact place is UNKNOWN).
- msm blames the job at memptrs->fence+1 instead (msm_gpu.c recover_worker).

**Reset method on this chip.** Linux a8xx does not soft-reset. PROVEN in upstream copy: a6xx_gpu_sw_reset returns early for a8xx
(a6xx_gpu.c:2145), and a8xx_recover (a8xx_gpu.c:896-962) does this:
1. SQE halt (CP_SQE_CNTL=3).
2. CX GDSC collapse through the GMU, waiting up to 1 s.
3. GMU resume.
4. Full hw_init (zap re-auth included).

So the G7f §17 choice (RBBM_SW_RESET with the GMU kept up) is wrong for Adreno 810. RECOMMEND following a8xx_recover. Do we have the parts?
- GBIF halt: busHalt exists (Ring.cpp:380). PROVEN.
- GMU power-up, zap, SQE and ring bring-up exist as the G5/G6 path. PROVEN.
- A GMU-driven power-down and a second bring-up in one boot have never run. UNKNOWN; this is the main risk.

## 3. What backboardd and WebKit must see
- **backboardd survives** if it never gets a failed submit and its fault count never changes (Turnip polls MSM_PARAM_FAULTS:
  tu_knl_drm_msm.cc:140-151 per agent 2; ours = counts.faults + vm->faults, UserClient.cpp:614-619, PROVEN).
  So during recovery a waiter gets **Busy, never Timeout**. Its queued submits are replayed. The global fault count stays unchanged.
- **The presenter must stay on.** NGS_FAILURE_LIMIT 3 turns it off for the rest of the boot (NativeGOPSwap.h:15, PROVEN). Expiries during a
  recovery window must not count, and the count restarts after a successful recovery.
- **WebKit gets the loss, alone.** Our noteHang deliberately does not ban the VM (NativeAdrenoVm.h:158-162, PROVEN; reason: backboardd as
  culprit once ended the session). New rule: **ban the guilty VM (msm behaviour) unless it is the display client**; the display client keeps
  today's replay-without-ban. A banned VM gets NotPermitted on submit (Submit.cpp:246-247) plus vm faults+1, so Turnip in the WebKit GPU
  process reports DEVICE_LOST.
- **What WebKit then does** is a GUESS: the GPU process exits, WebKit relaunches it and the tab reloads or shows its "a problem occurred"
  page. GR-1 records it.

## 4. Safety: never power off or reset while the GPU may touch memory
Order, each step gated on the one before. Any refusal stops recovery **without** a power-off: GPU left hung, CPU-copy display, stop code.
1. **Stop new work.** Every submit answers Busy, and the hangcheck thread holds g.lock.
2. **SMMU check.** If the context bank shows a stalled fault, resume or terminate it first; Linux bails here (a8xx_fault_detect_irq).
   Not seen in A9, but it must be handled.
3. **SQE halt** (CP_SQE_CNTL=3), then **GBIF halt**: client mask, then ARB mask, each spinning for the ACK (busHalt).
   **No ACK means no power-off** (-842). This is stricter than Linux, which skips the bus halt on its hung force-off path.
4. **Hold memory.** No BO of any VM (guilty included) goes back to the kernel until hw_init has passed and the guilty fence is retired. The
   dead-client teardown already waits for that fence (G7f-1c design).
5. **Power.** CX collapse through the GMU, then the G5/G6 bring-up. GBIF_HALT=0 is cleared in hw_init as Linux does.

Proof: host model where each step refuses (no ACK, collapse timeout, GMU not ready, zap refused). Each case must end with no power-off and a
stop code. Mutants on every gate. Also fix the host recovery test that already fails (tests/test_submit.cpp restart replay, PLAN-gpu-G7f.md:246).

## 5. Trigger a hang on purpose
- **Mask bit.** New mask bit 1048576 on amethyst-webkit-lc: A9 784375 becomes 1832951. Still 7 digits, so the command line stays 998/1000.
- **Injection.** At 300 s the driver appends, to WebKit's next submit, one CP_WAIT_REG_MEM on a driver-owned word that never changes. That is
  the "never signalled" kind of hang. It is aimed at WebKit by owner name.
- **Safety valve.** If recovery refuses, the CPU writes the word after 10 s, so the CP continues and the boot is not lost.
- **Host first.** The injected packet is encoded and decoded on the host, and the valve is tested on the host model.

## 6. WebKit memory, garbled text
- **Leak?** UNKNOWN, leaning no.
  - Growth was about 500 MB in 45 s (L2780 to L3169), before the hang: a heavy page or deferred frees.
  - After the hang, slot 4 shows made 1551 against freed 173 (L3555). Frees wait for GPU completion, and completion had stopped.
  - A2's slot 4 freed 256 of 288. Its WebKit footprint was never logged.
  - GR-1 logs slot made/freed every 10 s. No fix planned.
- **Garbled live text, same bug?** GUESS: possibly. A buffer reused before the GPU finished with it could garble text and also feed bad
  state to a job. Not proven. GR does not try to fix it: if the garbling stays after recovery works, it becomes its own item.

## 7. Stages (3 boots, one goal each)
| Boot | Goal | Pass | Stop codes |
|---|---|---|---|
| GR-1 inject | Injected WebKit hang at 300 s is recovered | All of: GPU recovered (fence passes 4545-like, frames resume <3 s); backboardd and SpringBoard 0 exits; presenter on; only WebKit faults+1; 600 s | -840 waiter got Timeout; -841 recovery not entered; -842 no GBIF ACK (no power-off); -843 GMU/hw_init failed after collapse; -844 innocent client lost; -845 presenter off |
| GR-2 natural | A9 scenario (Safari, Google, live text) with no injection | 600 s, 0 resprings; every hang (if any) recovered as in GR-1 | same codes |
| GR-3 reserve | Only if GR-1 stops at -842/-843: one fix, then the GR-1 test again | as GR-1 | same codes |

If GR-1 fails twice in the reset path itself (-843), 3 boots are not enough. I would stop and re-plan rather than add boots.

**Not needed: CI.** All changes are kernel-side: NativeAdreno local commit, presenter, injection. GUESS: Turnip is unchanged.
**Build gate:** full no-cache gate, chain mutants.

## Recommended path (one)
**b + c together, a8xx-style:**
1. The busy bound blames the owner of the stuck job; waiters get Busy.
2. A restart hook does SQE halt, gated GBIF halt, GMU CX collapse, then our G5/G6 bring-up again.
3. recover() replays the healthy clients.
4. The guilty VM is banned unless it is the display client.
5. Presenter failures do not count during recovery.
6. Proven first on the host with the injected-hang model, then GR-1.

Drop (a): it cannot help a job that never ends.

## 8. Owner additions (approved 2026-12-23) and the point-2 answers
GR-1 has two parts in one boot:
- (a) ~240 s: a planned reset with the GPU idle.
- (b) ~120 s after (a), and only if (a) fully passed: the injected WebKit hang.
- If (a) fails, (b) is skipped and the screen falls back to CPU copy.

Rules for both parts:
- One row per recovery step, with its time and result.
- Total recovery time must be under 2 s to pass.
- Every new behaviour sits behind its own mask bit:
  - 1048576 = recovery (blame the owner, the hook, the ban, the presenter window);
  - 2097152 = the planned reset (a);
  - 4194304 = the injection (b).
- A9's mask plus all three is 8124407, still 7 digits, so the command line stays at 998 bytes.
- With all three bits off, the code paths are identical to A9.

**After the CX power-down, how does each piece come back?** Linux = upstream copy, read; ours = scripts/log/AmethystGpuCxProbe.cpp.

| Piece | Linux a8xx | Ours | Verdict |
|---|---|---|---|
| Zap / TrustZone PAS | Loaded **once per kernel lifetime**: a6xx_zap_shader_init has `static bool loaded`, so later calls return 0 with no SCM call and no resume call (a6xx_gpu.c:1135-1147, PROVEN). Each hw_init only sends CP_SET_SECURE_MODE 0 on the ring (a8xx_gpu.c:819-826, PROVEN). | g5fZap makes the PAS calls (init image, mem setup, auth_and_reset) and then the secure exit through the ring. The exit expects fence == 4, the first fence of the boot (g5fExit, PROVEN). | **Skip the PAS calls on a second pass, as Linux does.** Repeat only the ring secure exit, at the current fence. That TrustZone keeps the zap through a CX collapse is PROVEN only as upstream's assumption. **Tested by GR-1(a)**: secure exit fence done and TRUST_CNTL 0. |
| GMU secure init (fuse) | Once (`GMU_STATUS_SECURE_INIT` bit, a6xx_gmu.c:1216+, PROVEN) | Part of the G4 path | Skip on a second pass |
| GMU firmware | a8xx does not turn on TCM retention (a6xx_gmu_fw_start, PROVEN), so resume is a **cold boot**: firmware copied again from the in-memory copy into ITCM/DTCM by register writes (a6xx_gmu_fw_load), then rpmh start. No PAS. | G4e cold start. **Our own G4d log: HFI_CTRL_STATUS stays set after a GMU reset, so a second load in the same boot is refused** (AmethystGpuG4e.h:4, PROVEN). | A GMU restart **without** a CX collapse is ruled out (PROVEN). After the collapse the register should clear (GUESS). Tested by GR-1(a). |
| HFI | a6xx_hfi_start on every resume, cold (PROVEN) | Queues in the GMU pool (RAM); the G4e guard checks exact queue content, written once | Re-zero the queues; the guard needs a second-pass mode |
| SMMU contexts (GMU G3c, GPU bank 0 G5b) | Not in the copy I read; restored by the SMMU driver's runtime resume (GUESS) | Programmed once, by exact-count guarded stores (G3c 17, G5b) | GUESS: lost when CX collapses. **Re-program from the same values.** The tables are in RAM and survive. |
| Presenter scanout | Not applicable | The scanout is mapped in backboardd's VM tables (RAM). TTBR0 is written on every switch (useVm). | Survives (PROVEN by design). It needs bank 0 back, nothing else. |

**What our bring-up assumes is fresh** (PROVEN, read):
- Every stage is a **one-shot guarded state machine**: exact write counts, a list index, fence 4, `g.done`/`region_next` counters.
- It shows progress lines on the framebuffer (g5dShow/g5fShow).

A second pass therefore needs:
1. A **replay mode per guard**, with the same allowed values, counters reset, and the PAS calls skipped.
2. Screen lines off.
3. The fence taken from the ring and not assumed to be 4.
4. The GMU pool and payload buffers reused, not allocated again.

**CX collapse itself has never been done by us** (we only power CX up, GpuPowerBoard.h mode 3). Linux continues even when "cx gdsc didn't
collapse" (a8xx_gpu.c, PROVEN). We do not: no collapse means stop, CPU copy.

**Verdict: no hard blocker found, and no CI needed** (all of it is kernel-side). Two facts only GR-1(a) can prove:
- that we can collapse and restore CX;
- that the zap survives the collapse.

The scope is larger than §2 said: about 1,000-1,500 lines plus host tests, instead of 400-600.

**Point 3 (what to have on screen):**
- **By 230 s:** home screen up. Do not touch the phone from 230 to 270 s, so (a) runs idle.
- **At about 300 s:** open Safari on a long text page (a Wikipedia article) over Wi-Fi.
- **From 350 s:** scroll slowly and keep scrolling until the page dies or 420 s passes.

The injection waits up to 120 s for WebKit's next GPU submit. No WebKit submit by then ends the boot with its own stop code (-846, no target).

## 9. GR-1a design (owner split 2026-12-23: GR-1a planned reset only; GR-1b after 1a passes; budget 4 boots: 1a, 1b, Safari, spare)
Facts used (PROVEN from logs/code):
- CX GDSC was **off** at boot and we powered it (A9 L~14: `pre cc cx=0022f801` -> `powered=1`), so no other voter holds it.
- ag5_slumber (Linux a6xx_gmu_shutdown: idle wait, GBIF halt, PREPARE_SLUMBER, CM3 reset, RSC sleep, GX off) passed on hardware after
  zap + CP + draws: logs m5-gpu-g5f, g6b, g6c, g6d (`g5 slumber ok step=9`).
- The whole live session runs inside ag4f_run's held callback (cxThread -> g4fStage -> ag4f_run -> g5aHeld -> g7iHold); ag4f_run releases
  GX when the callback returns.
- Driver: recover(restart cb) -> cb(ring, completed) -> table install -> replay; Ring::restart(completed), submitUnfenced, idle();
  NativeAdrenoCpInit::run(..., fenced=false).
- Stage guards are re-armed by memset (g4fStage does this); contexts (G3c GMU, G5b GPU) are `new` + table allocation -> need reprogram.
Sequence (trigger: hold loop t=240 s, bits 1048576|2097152; driver native_adreno_planned_restart under its lock, GPU idle <=500 ms):
 R1 quiesce (MMIO readers refuse while gGrDown) R2 ag5_slumber R3 CX collapse (GDSCR: RETAIN_FF off + SW_COLLAPSE, poll off <=1.5 ms)
 R4 agc_power CX on R5 G3c reprogram (existing tables) R6 G4b only if clocks differ from boot R7 cold start (fresh HFI) R8 ag4f_run keep-GX
 R9 G5b reprogram R10 g5dHwInit quiet R11 SQE base + Ring::restart + SQE_CNTL + CP init unfenced + idle R12 pwrup list reused, secure exit
 unfenced (no PAS), TRUST_CNTL 0, GMEM_PROTECT R13 recover() table + replay R14 presenter grace, frames again <2 s.
Stop codes (each: service closed = CPU copy): -850 not idle, -851 slumber, -852 CX not off, -853 CX on, -854 GMU ctx, -855 cold/GX,
 -856 GPU ctx, -857 hw_init, -858 CP, -859 secure exit (zap lost), -860 replay, -861 no frames <2 s, -862 total >2 s, -863 exits after.

## 10. GR-1b (owner 2026-12-24; one image, no separate GR-1a3)
**GR-1a2 result: reset proven (215 ms, registers cleared), frame check flawed (still screen, offers 0), verdict FAIL, no milestone.** The automatic
restart is untested, not broken (the owner forced it with Volume Up + Power).

Bits: A9 784375 + 1048576 recovery + 2097152 planned + 4194304 injection = 8124407. All off = A9 (native_adreno_recovery_on stays 0).
Plan (AmethystGpuGR.h agy_*, polled every 100 ms by the hold thread; host test check-gpu-gr1b.c):
 WAIT -240 s-> reset + own GPU job -> FRAME (tap prompt, 60 s; a sent frame gets 2 s) -> GAP 60 s -> ARMED (WebKit, 120 s) -> HUNG (found in 2.5-3 s)
 -> bus halt + the same reset + own job + replay -> FRAME -> AFTER 120 s -> verdict.
Driver (NativeAdreno 0e9fadc, branch amethyst-gr1b): NativeAdrenoHang.h, native_adreno_hang_restart, native_adreno_injection.
Bugs found while building it: the CP init object was one-shot (a boot's second reset would have failed, -858); the replay in table mode 1 waited for
jobs not submitted yet (any hang with a job queued behind it would have failed, -860); the GX bus-halt register is 0x0a/0x0b on A8xx.
Stops (GPU stopped, restart): -842 -849 -851..-861 -864..-867. Verdict only (GPU runs on): -840 -841 -843..-848 -850 -862 -863.
Restart: flushed row before each step, clean halt path, after 20 s log flush, then PSCI SYSTEM_RESET (22 s at the latest).

## 11. GR-2 additions (owner 2026-12-25; details of GR-2: THE-BIG-PLAN.md step 2)
- **A killed job must not stay counted as unfinished.** GR-1b, t=332 s: "stuck job: submitted 3669 completed 3668", 18 s after the recovery, while
  every fence was done (3675 of 3675). The recovery must account for each job it ends without running it (finished, replayed or killed), once.
  Host test: hang, recover, 10 s idle -> submitted = completed + killed and no stuck row; a job that really hangs afterwards still gives the row.
  Pass: the stuck row stays forbidden in GR-2's check; it is not a known issue there.
- New codes -868..-873 replace -851, -858 and -863 in GR-2 (ERROR-CODES.md); the judge's text range must grow to -873.
- The driver's idle check also reads an A7xx register (NativeAdrenoRing.cpp:399): fix with the snapshot addresses.
