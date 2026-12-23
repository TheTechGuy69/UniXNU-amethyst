# PLAN-gpu-GR: GPU hang recovery (2026-12-23, plan only, nothing built)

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
