# Plan: GPU stage G2 (CX power-up: `sheng-gpu-power=3`), 2026-11-20, PLAN ONLY (nothing built, needs approval)

Follows `PLAN-gpu.md` and `PLAN-gpu-G1.md`. G1 is done and verified on hardware (G1-1 home screen; G1-2 log: all 11 rows equal V31, `reads=11 verdict=1`, 0 crash reports exported, OwnerData mounted with the seed3 UUID).

## 0. Decision for the owner: G2 is mode 3 only (mode 2 is skipped)
PLAN-gpu.md lists G2 as "=2 / =3, two boot pairs". Mode 2's only write is `gcc_gpu_cfg_ahb_clk |= 1`, and only when that register reads disabled. G1-2 read it **enabled (0x00000001)**, so a mode-2 boot would perform zero writes and show nothing G1 did not. This plan therefore makes G2 = mode 3 only, and the G2 probe has **no GCC write at all**: if `gcc_gpu_cfg_ahb_clk` ever reads disabled or CLK_OFF, it stops with verdict -3 and writes nothing. Approve or tell me to keep a separate mode-2 pair.

## 1. Every write (all four, GPUCC window `0x3d90000`, nothing else)
Pre-reads are G1's values (G1-2 log = V31). Value = what the code computes from them (`GpuPowerBoard.h` `gpb_run`, mode 3 branch; arithmetic re-checked in Python and equal to V33's hardware readback).

| # | Register (GPUCC +off) | Before (G1-2) | Written | Wait / bound | After (V33 on amethyst) |
|---|---|---|---|---|---|
| 1 | CX GDSCR `+0x9080` | `0x0022f801` (collapsed; HW_CONTROL clear; RETAIN_FF set) | `0x00228801` = clear HW_CONTROL, SW_OVERRIDE and CLK_DIS_WAIT, set CLK_DIS_WAIT=8 (`qcom,clk-dis-wait-val`) | read back, no wait | `0x00228801` (inferred from #2's result) |
| 2 | CX GDSCR `+0x9080` | `0x00228801` | `0x00228800` = SW_COLLAPSE cleared (power-up request) | 1 µs, then poll hw-ctrl `+0x9094` bit 31 (PWR_ON) **at most 1500 times, 1 µs apart** | GDSCR `f8228800`, hw-ctrl `80000202` |
| (skipped) | CX GDSCR | RETAIN_FF is already set | none | | V33: 4 writes total, so this write was skipped there too |
| 3 | gpu_cc_ahb_clk `+0x90bc` | `0x00000000` | `0x00000001` (enable bit) | 10 µs (`BRANCH_HALT_DELAY`) | read back, expected CLK_OFF clear |
| 4 | gpu_cc_hlos1_vote_gpu_smmu_clk `+0x7000` | `0x80000000` (CLK_OFF) | `0x80000001` | poll CLK_OFF clear **at most 500 µs** | `0x00000001` (vote clock on) |

**Not written:** gcc_* (no GPU branch, no GPLL0 vote at `0x152000`), GPU SMMU, GPU core, GMU, TLMM, RPMh/cmd-db, SPMI, storage, UEFI. **RPMh votes: none** (the CX GDSC is a head switch driven by a GPUCC register; its supply rail is already on). Total stores to any device register: **4** (the write callback returns an error for any other address or value mask, and fails the stage above 5).

## 2. Why these cannot affect other blocks
Facts: all four addresses are inside `qcom,volcano-gpucc` (`0x3d90000`, size `0x9800`), the GPU's own clock controller; the CX GDSC is `gpu_cc_cx_gdsc` and `gpu_cc_ahb_clk` / `gpu_cc_hlos1_vote_gpu_smmu_clk` are GPUCC branches (DT, volcano gpucc). Android is not running, so nothing else is using the GPU domain. V33 ran this same sequence on amethyst (old route) and booted to the lock screen with display, touch and UFS working through the whole run.
Inference (not proven on Route A): the GPU CX domain has no consumer outside the GPU, GMU and GPU SMMU. A powered CX domain that nobody programs is idle. The only Route A difference from V33 is the kernel; the register state at handoff is the same, since G1-2 read exactly V31's values.

## 3. What G2 also reads (read-only, gated, as upstream mode 3)
After write #4, **only if** CX status shows PWR_ON and the SMMU vote clock reads on, the probe maps the GPU SMMU global space 0 (`0x3da0000`, 0x1000) and reads sCR0, ID0-2, sGFSR and, for up to 32 SMR/S2CR pairs, `0x800+4n` / `0xc00+4n`. Expected (GpuPowerBoard.h comment from T4/T5, V33 "smmu=ok"): sCR0 `0x00290406`, ID0 `0x4c017e18` (24 SMRs), ID1 `0x40000016`, ID2 `0x00005511`, gfsr 0, 0 valid SMRs, S2CR `0x00020000` (FAULT). **No SMMU write.** The GPU core (`0x3d00000`) and GX stay unmapped (that is G4).

## 4. Design (small, like G1; kernel code written by the main model)
- `scripts/log/AmethystGpuCx.h`: the sequence as a pure function over a read callback, a write callback and a delay callback. A write allow-list lives in the function itself (the four addresses plus the value rules above). A hard cap of 5 stores.
- `scripts/log/check-gpu-cx.c`: simulated GPUCC register file (GDSC raises PWR_ON after the enable write; the vote branch clears CLK_OFF), covering: the normal path (4 writes, exact values), HW_CONTROL set (refuse, 0 writes), PWR_ON never coming (stops after 1500 polls, verdict -6), the vote clock never coming (stops at 500 µs, verdict -7), disabled `cfg_ahb` (0 writes), a read error mid-sequence, a write to any address outside the list (rejected).
- `scripts/log/AmethystGpuCxProbe.cpp`: accepts only `sheng-gpu-power=3` (1 and 2 refused here; 0/absent nothing). Maps GCC GPU, GCC vote and GPUCC at start, and the SMMU window only after the gate in section 3. Starts from the same weak call as G1 (`amethyst_gpu_read_start`, so the G1 archive is replaced by this one in the G2 image, never both).
- Publishes the existing `amethyst_gpu_read_verdict` word so **gate 3 is reused** (no new gate value). A new `agc` verdict code set is returned there: 1 PASS; -1 window missing; -2 GCC read failed; -3 interface clock off (no write); -4 GPUCC read failed; -5 CX under HW control (no write); -6 PWR_ON timeout; -7 SMMU vote clock timeout; -8 a read or write failed; -10 SMMU ID check failed.
- **PASS** = writes exactly 4, GDSCR bit 31 set in the hw-ctrl status, SMMU vote clock CLK_OFF clear, `io_error=0`, SMMU rows equal the expected values above.
- Builds on the G1 recipe: `build-gpu-cx.py` (imports allow-list, no static initializer, host test), `configs/gpu-cx.overlay` force-load, store/load proof by disassembly.

## 5. Two-boot pattern, bounded waits, clean failure
- **G2-1:** `sheng-log=0` + `amethyst-touch-nolog=1`, `sheng-gpu-power=3`, `amethyst-home-touch-gate=3`. Home screen = PASS; lock screen = verdict not 1 (safe); frozen = hang. No log pull after G2-1.
- **G2-2:** the same kernel, `sheng-log=1`. Owner pulls to `~/unixnu/logs/m5-gpu-g2-2`; I compare every row with V33 (above) and the G1-2 pre-values.
- **Bounded waits:** GDSC poll 1500 x 1 µs, vote clock 500 µs, nothing else waits. No loop depends on hardware making progress.
- **Failure is clean:** each failure stops the sequence, publishes the negative verdict, prints the rows, and neither panics nor retries. The Home press then holds on the lock screen.
- **Hang signature:** the screen stops before the lock screen, no touch. Likely points: the CX power-up (the status poll is bounded, but a bus stall on a GPUCC read/write while the domain powers up would not be) or the SMMU read after power-up. Recovery: hold Power + Volume Down. Nothing is written to flash at G2-1; G2-2 only writes the bounded log window. A hang at G2 would contradict V33 and stops the GPU path for a re-survey.
- **Failure leaves the CX GDSC requested-on** (no revert). Proposed option, needs your approval because it is one more write: on a PWR_ON timeout, restore GDSCR to the original `0x0022f801` (power the domain back down). Without it the state is the same as V33 left for the whole boot, expected harmless; whether it persists across the next boot is not verified here (inference: the Android boot re-initialises it).

## 6. What upstream saw on amethyst at this stage
- V31 (mode 1) = G1-2 rows. V33 (mode 4, which runs 1-3 first): CX powered (GDSCR `f8228800`, hw-ctrl `80000202`), SMMU vote clock `00000001`, SMMU readable (`smmu=ok`), 4 writes, then the 32 MiB pool round trip (that part is G3a/G3, not here). T4/T5: the SMMU rows above. WORKING-BOOT.md lines ~259-300.

## 7. Not in G2
G3a (GMU_Pool UEFI, no GPU code), then mode 4 (pool round trip, 32 MiB at `0xE6440000`) and mode 5 (GMU SMMU context: its first SMMU **writes**, a separate STOP-and-ask plan). Modes 6+ per PLAN-gpu.md.
