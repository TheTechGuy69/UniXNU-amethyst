# Plan: GPU stage G3 (GMU_Pool, pool round trip, GMU SMMU context), 2026-11-20, PLAN ONLY (nothing built)

Follows `PLAN-gpu.md` (stage rows G3/G3a), `PLAN-gpu-G2.md` (done on hardware; see `REPORT-g2-2-log-2026-11-20.md`).

**Scope note:** PLAN-gpu.md's G3 = the GMU_Pool UEFI reservation, the pool round trip (mode 4) and the GMU SMMU context (mode 5). The GMU/GX clocks and power votes the request mentions are **G4** (modes 6-11: command DB read, GMU PLL/RCG/branch writes, GMU firmware load, HFI, GX). I have followed PLAN-gpu.md here; G4 needs its own plan with its own register list (section 7). Tell me if you want G4 written first.

## 0. Order: G3a (UEFI) comes BEFORE G3b/G3c
Mode 4 writes 32 MiB at `0xE6440000`. In the stock UEFI map that is the start of `DXE_Heap1` (conventional RAM that UEFI/DarwinBoot buffers may use; XNU itself does not). Writing it without the reservation can corrupt the bootloader's own buffers. So the FD change (G3a) must boot cleanly first, with no GPU code in the image. G3a is a UEFI change: **STOP-and-ask item**, per `PLAN-gmu-pool-uefi.md`.

## 1. Stages (each its own approval; each a two-boot pair: X-1 `sheng-log=0` + on-screen verdict, X-2 logged)
| Stage | Arg | New hardware effect | Verdict (gate 3) / expected |
|---|---|---|---|
| **G3a** | none (the FD is the switch) | boot image with the FD whose map has `GMU_Pool` split out of `DXE_Heap1` (two lines, sums checked in PLAN-gmu-pool-uefi.md). No GPU code | home screen as touch6; log: DarwinBoot window found, same memory map apart from the split |
| **G3b** | `sheng-gpu-power=4` | G2's 4 GPUCC stores, then **32 MiB of RAM stores** at `0xE6440000` (no register store) | `words=4194304 pattern_bad=0 zero_bad=0` (V33) |
| **G3c** | `sheng-gpu-power=5` | adds the **first GPU-SMMU stores** (section 3) | context ready, status 0, GFSR 0 (V38) |

## 2. G3b: the pool round trip (mode 4)
- Maps `0xE6440000 + 0x02000000` write-combined (`kIOMapWriteCombineCache`, uke's fix for a DC ZVA abort on the default map), fills it with `pattern(i) = (i * 0x9e3779b97f4a7c15) ^ 0xa5a5a5a55a5a5a5a` using plain 8-byte stores (never memset/bzero), reads it back, zeroes it, reads that back (`gpb_pool_test`). 4,194,304 words, four passes. Fixed loop counts, no waits on hardware.
- Register effect: none. Before it, G2's four GPUCC stores repeat unchanged (the pool test needs no GPU power, but upstream mode 4 ran modes 1-3 first, and G3c needs CX on and the vote clock). **The CX power-up does not persist across a reboot** (G2-2 pre rows), so each G3 boot repeats it.
- Why it cannot affect other blocks: RAM only, inside the reserved GMU_Pool (G3a), uncached/WC mapped, outside XNU's DRAM window and outside the 4.75 GiB XNU range. The only risk is the one G3a removes.
- Upstream on amethyst: V33 (mode 4, firmware with GMU_Pool): lock screen, `4194304 words, 0 pattern errors, 0 zero errors`.
- Failure: a mismatch only logs counts and sets the verdict (-12); nothing else runs. A hang or reset here means the range is not plain RAM, which would stop the GPU path and contradict V33.

## 3. G3c: the GMU SMMU context (mode 5): every new register write
Gate (`gpb_gmu_context_gate`, code 0 = go): the SMMU survey ran clean, CX on and vote clock on, **no valid stream-match entry**, slot 2 reads SMR 0 and S2CR `0x00020000`, ID1's bank layout fits the 0x40000 window, and the pool test was clean. G2-2 already reads: 24 SMRs invalid, S2CR FAULT, ID1 `0x40000016` (22 context banks). Any failed condition returns its code and writes nothing.
Fixed parameters (uke's choice, kept by asteroids): bank **1**, ASID **1**, slot **2**, SID **5** (the live DT's `qcom,gmu@3d37000 iommus = <&kgsl_smmu 0x5 0x0>`). Writes (ArmSmmu4KProgram.c `program()` and the stream route; `bank` = context bank 1, `cb` its page in the SMMU window, `gr1` = global space 1):
| # | Register | Value |
|---|---|---|
| 1 | `cb + 0x000` SCTLR | `0` (the owned bank is disabled first) |
| 2 | `gr1 + 0x800 + 4*1` CBA2R[1] | from the kit's encoder (deterministic from the config) |
| 3 | `gr1 + 4*1` CBAR[1] | from the encoder |
| 4 | `cb + 0x10` TCR2, `cb + 0x30` TCR | from the encoder (stage-1, 4 KiB granule, input 32 bits, output = ID2.OAS) |
| 5 | `cb + 0x20` TTBR0 | `(1 << 48) | table PA` (V38: `0x100090f8cc000`, table PA `0x90f8cc000`: a kernel-allocated page below 2^36; it varies with allocation) |
| 6 | `cb + 0x28` TTBR1 | from the encoder (unused, 0 in V38's image) |
| 7 | `cb + 0x38` / `0x3c` MAIR0 / MAIR1 | from the encoder |
| 8 | `cb + 0x58` FSR | `0xffffffff` (write-1-to-clear) |
| 9 | `cb + 0x000` SCTLR | the encoder's value (V38 read back `0x167`), only after the read-back of 2-7 validated with M still 0 |
| 10 | `cb + 0x618`/`0x610` TLBIASID, `cb + 0x7f0` sync | ASID 1 / `0xffffffff` (invalidate by ASID, done in program and again by the map step) |
| 11 | `cb + 0x620` TLBIVA, `cb + 0x7f0` | per mapped range (the 5 GMU payload spans), then the sync |
| 12 | `S2CR[2]` (`+0xc08`), then `SMR[2]` (`+0x808`) | `S2CR = 0x00000001` (TYPE 0 translate, CBNDX = bank 1), barrier, read back must equal it; then `SMR = 0x80000005` (VALID bit 31, mask 0, ID = SID 5), barrier, read back must equal it. ID0 bit 8 (EXIDS) is 0 here (`ID0 = 0x4c017e18`), so no third write (the EXIDS-mode `S2CR \| 1<<10` step does not apply). S2CR goes first so the stream cannot match a half-built route. Source: ArmSmmu4KStreams.c attach loop, phase 2. |
Never written: sCR0, any other bank, any other slot, the GMU/RSCC/GPU windows, GCC. Exact CBAR/TCR/MAIR values are the encoder's output for this config; the G3c host test (a recomputed-from-GpuPowerBoard.h-style cross-check, as in G2) pins them to constants before any build, and the build refuses a mismatch.
- **Why it cannot affect other blocks:** this is the GPU's own SMMU (`kgsl-smmu@3da0000`), a separate instance from the apps SMMU that touch and UFS use. It touches only bank 1 and slot 2; every other stream stays FAULT (as read: 24 invalid). The GMU is held in reset, so no transaction uses the new route yet; the first user is G4 (inference: the owner's V38 run booted to the lock screen with touch and display working).
- **Upstream on amethyst (V38):** step 7 (ready), status 0, kit program/route `0/0`, 5 payload spans, TTBR0 `0x100090f8cc000` (ASID 1), SCTLR `0x167`, GFSR 0, HFI at GMU VA `0x60008000`; the raw read-back mismatch mask `0x108` = TCR2 and SCTLR, two known MMU-500 read quirks the kit tolerates (TBI bits read 1; ASIDPNE reads 0). **Open from V38:** the GMU bank's FSR read `0x400` after bring-up; the code clears it first by write-1-to-clear, so G3c must show the FSR before and after.
- **Bounded waits:** every TLB sync and status poll takes an explicit budget in microseconds (program 1000, VM attach 64/4000); nothing else waits.
- **Clean failure:** if the route step fails, the kit quarantines the slot: `S2CR = 0x00020000` (FAULT), `SMR = 0x80000005`, `S2CR = 0x00020000` again, each read back (ArmSmmu4KStreams.c `quarantine`); if the context program fails, its own failure path (`disable_sync`) writes SCTLR = 0 and invalidates the ASID, leaving the bank disabled with its tables retained. The step and status are logged, there is no retry and no panic, and the verdict is negative, so the Home press holds. That path is itself a register write; it is the kit's, kept as is.

## 4. Verdict policy fix carried into G3
Make SMMU sCR0 informational (log it) and not part of the verdict; keep ID0-2, gfsr, valid-SMR and S2CR-FAULT (REPORT-g2-2-log). The G2-2 log read sCR0 `002a0406` against the recorded `00290406`.

## 5. Two-boot pattern and recovery
- X-1: `sheng-log=0` + `amethyst-touch-nolog=1` + `sheng-gpu-power=<n>` + gate 3; home screen = PASS; lock screen = verdict not 1; frozen = hang (hold Power + Volume Down). No log pull. X-2: the same kernel with `sheng-log=1`, pull to `~/unixnu/logs/m5-gpu-g3<b|c>-2`.
- G3a-1/-2 use an image with the new FD and no GPU args (`sheng-gpu-power=0`).
- A hang in G3c would be a bus stall on an SMMU register after power-up. Nothing is written to flash at X-1.

## 6. Decisions needed
Approve: G3a (a UEFI change); G3b; G3c's new SMMU writes (section 3, as listed); the verdict fix (section 4).

## 7. G4 (not planned here): GMU clocks and GX
Modes 6-11: 6 (read-only: GMU clock tree + AOP command DB at `0x81c60000`), 7 (GMU PLL/RCG/branch writes, GMU still in reset), 8 (GMU/RSCC reads), 9-10 (GMU firmware load, HFI, cold start), 11 (GX request). Mode 7's first writes and the GX request are the first power/clock votes on the GMU side; they need their own register list. Open item from G2: gpu_cc_ahb_clk read-back (REPORT-g2-2-log).

## 8. G3c as built (2026-11-25; REPORT-boot-m5-g3c-2026-11-25.md)
Approved by the owner as planned (bank 1 / ASID 1 / slot 2 / SID 5, SCTLR disabled first, CBA2R/CBAR/TCR2/TCR/TTBR/MAIR, FSR clear, SCTLR enable after read-back, TLB invalidates, S2CR[2]=1 then SMR[2]=0x80000005 with read-backs, quarantine/disable on failure, sCR0 and all other banks/slots untouched). Built as `AmethystGpuG3c.h` (guard) + mode 5 in `AmethystGpuCxProbe.cpp`; the kit's Io is wrapped so only the 15-store prefix and recovery stores can reach the bus. Differences from section 3, all narrowings: (1) the kit's TLB maintenance here is TLBIASID `0x610` (twice) + sync, never TLBIALL `0x618` or TLBIVAL `0x620` (a map of invalid leaves needs none); the guard refuses both; (2) TTBR1 is the encoder's `ASID << 48` = `0x0001000000000000`, not 0; (3) the bank FSR (V38 `0x400`) is logged before and after, not part of the verdict. Verdict codes: -14 gate, -15 SMMU window map, -16 kit error, -17 post-check, -18 guard refusal. G3a-1/-2 and G3b-1 reached home, G3a-2 and G3b-2 logs clean (G3b-2: pool words=4194304, 0 bad).
