# G5e: start the command processor and check it runs (sheng-gpu-power=18). PLAN, not built. 2026-11-26

## 0. Where it runs
G5d's boot unchanged (G2 ... context, SQE copy, hw_init 203/203), then, with GX still held and still in secure mode, the stage below; then OOB clear and
the G5-0 power-down. Replaces PLAN-gpu-G5.md section 7 (there "mode 17"; G5b0 shifted numbers: G5e = 18, zap G5f = 19).
Source: upstream cpStart (GpuPowerProbe.cpp mode 14), NativeAdreno Ring + CpInit (5e2b23e, gen8 table), Linux a8xx_hw_init/a8xx_cp_init/a8xx_idle.
Upstream V42 on amethyst (old ROM): CP init fence 1; CP_MEM_WRITE 0x05e9a810 ok.

## 1. Memory (G5b's context; bank 0; no new mapping)
SQE iova 0x100000 (GPU read-only, filled by G5c), ring 0x200000 (32 KiB), memptrs 0x300000 (RPTR +0, fence +4, BV RPTR +8), power-up list 0x301000
(one page, ALL ZERO), scratch 0x302000. The CP can reach nothing else through the SMMU.
**Difference from upstream:** upstream added write-combined CPU aliases. As in G5c this keeps the kit's cacheable mapping: clean the ring (and the
zeroed memptrs, scratch) to memory before ringing; clean+invalidate before every CPU read of fence or scratch. The CPU never writes memptrs or
scratch after the CP starts, so no dirty line can land over the GPU's writes.

## 2. Register stores (GPU window, byte offsets), in order
| # | Offset | Value | What |
|---|---|---|---|
| 1-2 | 0x2058, 0x205c | 0x00100000, 0 | SQE base |
| 3-4 | 0x2000, 0x2004 | 0x00200000, 0 | ring base |
| 5 | 0x2008 | 0x0000020c | ring size 32 KiB, block 32 |
| 6-7 | 0x2010, 0x2014 | 0x00300000, 0 | RPTR shadow |
| 8 | 0x201c | 0 | write pointer |
| 9 | 0x20b0 | 0 | fence scratch (CP_SCRATCH_GLOBAL 2) |
| 10-11 | 0x2020, 0x2024 | 0x00300008, 0 | BV RPTR shadow |
| 12 | 0x2054 | 1 | **CP_SQE_CNTL: the CP starts** |
| 13 | 0x201c | 17 | CP_ME_INIT |
| 14 | 0x201c | 26 | NOP |
| 15 | 0x201c | 37 | memory write |
| 16-17 | 0x2070 | 0x1000, 0 | aperture BR and back, to read the pipe's fault words (on a failure too) |

CpInit is run with "SQE base already programmed" (it reads 1-2 back). No preemption setup (one ring). No other store; GMU registers are read only.
**Write-pointer fence:** after each 0x201c store read GMU_AHB_FENCE_STATUS (GMU 0x57c4c); bit 0 = the write was dropped: store the same value again,
at most 200 times, 10 us apart. Still set: stop (-95). (Linux a6xx_fenced_write.)

## 3. Ring words (exact; checked in RAM before the write pointer moves)
1. CP_ME_INIT submission, words 0-16:
   70970001 08000000 | 70c80007 0000014b 00000003 20000000 00000002 00301000 00000000 80000000 |
   fence 1: 48082c01 00000001 70460004 88000031 00300004 00000000 00000001
2. NOP, words 17-25: 70100001 00000000 | fence 2 (as above with 2)
3. memory write, words 26-36: 703d8003 00302000 00000000 05e9a810 | fence 3

The NOP is an addition to upstream (you asked for an idle/NOP check): it separates "the ring runs" from "the CP can write memory".

## 4. Guard
A new table of the stores above (offset, value, order). A write-pointer store additionally needs: every ring word below it equal to section 3, the rest
of the ring zero, the power-up page zero, SQE buffer hash still the file's, and the previous submission's fence seen. Repeats of the same write pointer
only while the fence status says dropped (<= 200). Reads: RPTR, fence status, the status list in section 6; nothing else.

## 5. Waits (all bounded by count AND clock; no log line, flush or screen draw inside)
Each fence: poll memory, <= 200 ms (upstream), 20 us apart; also stop at once on a GMU fault bit. Idle: <= 100 ms. Write-pointer retry: 200.

## 6. Checks and PASS
After each fence and at the end, read: RPTR, RBBM_STATUS (0x48), RBBM_INT_0_STATUS (0x1a8), CP_INTERRUPT_STATUS_GLOBAL (0x22d4), BR
CP_HW_FAULT_STATUS (0x22cc) and CP_INTERRUPT_STATUS_PIPE (0x22dc) via the aperture, SMMU bank 0 FSR/FAR/FSYNR0, global GFSR, GMU CX busy (0x57c30).
PASS: fences 1, 2, 3; scratch = 0x05e9a810; RPTR = 37; RBBM_STATUS & ~1 = 0; INT_0 hang bit (23) clear; CX busy bit 23 clear;
CP_INTERRUPT_STATUS_GLOBAL 0; both BR fault words 0; FSR no fault bit (0x400 is the format field); GFSR 0. INT_0 bit 20 (CACHE_FLUSH_TS) is expected
set: no GPU interrupt line is enabled at the GIC, so it stays latched.

## 7. Failures: always try to power GX down
Unlike G5d, a G5e failure (fence timeout, wrong scratch, CP/SMMU fault, dropped write pointer, not idle, guard refusal) writes nothing further to the
ring and **still runs the normal release + slumber**: its GBIF halt stops the CP's memory traffic before GX loses power, which contains a hung CP
better than leaving it powered. Only a GMU fault takes G4f's clean stop (release, CM3 reset). A slumber step that fails ends as today ("g5 STOP: GX MAY
BE ON", CM3 held in reset). Buffers and the SMMU context stay allocated for the whole boot. Reboot after any failure.
Verdicts: -90 not run; -91 guard refused; -92 CP_ME_INIT fence; -93 NOP fence; -94 memory-write fence or scratch; -95 write pointer dropped; -96 CP,
SMMU or hang fault; -97 not idle.

## 8. Logging and screen
Log line + flush (-2) + screen text before each store of section 2 (first write-pointer attempt only), and the result after each fence.
**hw_init in this boot (your decision 2 below):** G5d logged and flushed before all 217 accesses and took 13.75 s with GX held.

## 9. Proofs, chain test, images
Host test: the real kit Ring/CpInit against a software CP (executes the ring: fences, CP_MEM_WRITE), every wait timing out, dropped write pointer,
each fault, altered ring word refused. check-gpu-chain mode 18: the same model behind the real probe, cache maintenance checked (a write not cleaned
is invisible to the model; a read without invalidate sees stale data), mutants (no clean, no invalidate, WPTR before the words, no fault check, no
power-down on failure). Object/archive/kernel/image diffs; images -1 and -2; logs in logs/m5-gpu-g5e. NativeAdrenoRing and CpInit join the archive:
their imports are checked against the kernel.

## 10. Unknowns
- The CP has never been started on this ROM/TrustZone. A bad start can hang the CP (bounded here) or the bus (reboot with Power + Volume Down).
- The power-down after a **started** CP is untested here (Linux does it at every suspend; upstream never powered down).
- Secure mode: upstream's memory write worked while secure on the old ROM; unverified now.
- Upstream held a level-6 vote; this runs at level 1 (264 MHz). No effect expected; unverified.

## 11. Not in G5e
Zap and secure-mode exit, GMEM_PROTECT re-write, **the 1480-byte power-up register list** (upstream built it after cp_init: 46 aperture writes and
~190 register reads that G5e does not need; proposed for G5f), clock gating, preemption, interrupts.

## 12. Decisions for you
1. Include the NOP submission (recommended: yes).
2. hw_init logging in mode 18 (recommended: keep the screen text before each access, drop the per-write log lines and flushes, log and flush at each of
   its 8 steps; the 203 writes passed in order. Alternative: unchanged, ~14 s).
3. Power-up list moves to G5f (recommended: yes).
4. On a CP failure, release + slumber instead of the reset (section 7; recommended: yes).

## 13. Owner decisions, 2026-11-26
Yes to all four: the NOP; hw_init in mode 18 shows every access on screen but logs and flushes only at its 8 steps; the power-up list moves to G5f; a
CP failure still ends in the release + slumber.
