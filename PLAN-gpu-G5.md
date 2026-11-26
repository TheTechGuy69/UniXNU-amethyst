# Plan: GPU stage G5, the GPU itself (sheng-gpu-power=12..18), 2026-11-26, PLAN ONLY (nothing built, nothing approved)

Sources: `scripts/log/GpuPowerBoard.h` (modes 12-15, `gpb_gpu_survey`, `gpb_hw_init`, SCM/PAS), `GpuPowerProbe.cpp` (`gpuSurvey`, `gpuHwInit`, `cpStart`,
`zapStart`), NativeAdreno 5e2b23e (GpuContext, Ring, CpInit, Pwrup), linux 734bef5 (`a6xx_gmu.c`, `a8xx_gpu.c`, `a6xx_hfi.c`, `a6xx_gmu.xml`), V42 in
`scripts/log/WORKING-BOOT.md:352-372`. Store lists below marked "recorded" were produced on this host by running the real code against a recorder.

**V42 on this phone (before the 2026-11-18 ROM change, with a different zap):** survey clean (fuse 0, RBBM 1); GPU SMMU context bank 0 ready (oas 36,
mismatch 0); SQE 85,840 bytes, 0 differ; hw_init step 9, 203 writes (1 read-back mismatch, as asteroids); CP init fence 1, CP_MEM_WRITE ok, power-up list
1480 bytes; PAS 13 init_image / mem_setup / auth_and_reset all 0, CP_SET_SECURE_MODE 0 ok, trust_cntl 0; first IB ok, a bar drawn. V42 **never powered
GX down**. Nothing in G5 has run on this phone with our code or on the current ROM.

## 0. Order: your list, plus two stages it needs
| Mode | Stage | Your item |
|---|---|---|
| 12 | **G5-0** clean GX power-down (slumber) | your last question; first, because every later boot ends with it |
| 13 | **G5a** read-only GPU checks with GX on | (a) |
| 14 | **G5b** the GPU's own SMMU context | (b) |
| 15 | **G5c** SQE microcode load + read-back | (c) |
| 16 | **G5d** hw_init (203 register writes) | **added**: the CP cannot start without it |
| 17 | **G5e** CP start + memory-write / idle check (still in secure mode) | (e) |
| 18 | **G5f** zap shader via TrustZone, then leave secure mode | (d), **moved after (e)** |
Why zap last: leaving secure mode is a command the running CP executes (`CP_SET_SECURE_MODE`), and upstream and Linux load the zap after CP init. The
TrustZone calls alone could run before CP start, but that order has never run here or upstream; say if you want it anyway.

## 1. The common frame of every G5 boot
Modes are one boot each (the GMU cannot be started twice): modes <= 8, then
- **Open:** G4f's sequence up to GX confirmed on (cold start, V41 clear + mask, level-1 vote, OOB GPU_SET, ack clear, GX status) and **keep** the request.
- **Stage work:** modes 13..N in order (mode N includes every earlier stage's work; mode 12 has none).
- **Close:** OOB clear, then slumber (section 2). On a failure: section 9.
Mode 11 stays as it is. `AGC_MODE_G5_0 = 12 .. AGC_MODE_G5F = 18`.

## 2. G5-0: releasing and powering down GX (yes, it is possible)
**Correction:** the G4f plan and my reports said a clean power-off needs host writes to the RSCC block. That was wrong. Linux's `a6xx_rpmh_stop` writes
a **GMU** register (`RSCC_CONTROL_REQ`) and only **reads** RSCC. The whole non-legacy A8xx shutdown is within our rules plus three GPU bus-halt writes.

Linux's order (`a6xx_gmu_shutdown`, `a8xx_bus_clear_pending_transactions`, `a6xx_gmu_notify_slumber`, `a6xx_rpmh_stop`), after our OOB GPU_SET set/clear
handshake (which Linux requires before a slumber message):
| # | Store | Offset | Value | Wait before the next |
|---|---|---|---|---|
| 0 | (read) GMU `RPMH_POWER_STATE` | `0x46fa4` | | equals 0 (active), <= 100 ms |
| P1 | GPU `GBIF_HALT` | GPU `0xf114` | `0x1` (client halt) | `GBIF_HALT_ACK` (`0xf118`) bit 0, <= 10 ms |
| P2 | GPU `GBIF_HALT` | `0xf114` | `0x2` (arbiter halt) | ACK bit 1, <= 10 ms |
| P3 | GPU `GBIF_HALT` | `0xf114` | `0x0` | |
| P4 | GMU `CX_GMU_POWER_COUNTER_ENABLE` | `0x48040` | `0x0` | |
| P5 | HFI `PREPARE_SLUMBER` (id 33, bw 0, freq 0), header `0x00600321`, doorbell `0x47650` | | `0x1` | reply, error 0, <= 100 ms |
| | (read) `GPU_CX_BUSY_STATUS` | `0x57c30` | | bit 23 clear, <= 10 ms |
| P6 | GMU `AO_HOST_INTERRUPT_MASK` | `0x57c18` | `0xffffffff` | |
| P7 | GMU `GMU2HOST_INTR_MASK` | `0x4764c` | `0xffffffff` | |
| P8 | GMU `CM3_SYSRESET` | `0x47000` | `0x1` | read back 1 |
| P9 | GMU `RSCC_CONTROL_REQ` | `0x57c1c` | `0x1` | RSCC `RSC_STATUS0_DRV0` (`0x10`, read) bit 16, <= 10 ms |
| P10 | GMU `RSCC_CONTROL_REQ` | `0x57c1c` | `0x0` | |
Then (reads) `PWR_CLK_STATUS` (expect GX off bits back to `3`) and GPUCC `GX_GDSCR`, logged, and judged only in G5-0's own verdict.
Guard: this exact order, each once; P5 only over the expected queue message; P1-P3 only after the OOB clear; no RSCC store.
Upstream saw: nothing (never ran it). Risk: a halt ack or the slumber reply may not come; then section 9. This removes our votes the way Linux does.

## 3. G5a: read-only checks (mode 13)
No store beyond the frame. Reads, with GX on: CX_MISC (`0x3d9e000`) `0x1000` SW fuse, `0x1014` frequency limit (**first reads of CX_MISC**); GPU block
`0x48, 0x1a8, 0x1c4, 0x28, 0xf114, 0x3e00c, 0x2054, 0x2058, 0x205c, 0x2000, 0x2018, 0x201c, 0x2070, 0x22d4` (RBBM status/interrupt/fuse/halt, SECVID TSB,
CP SQE, ring and aperture registers) and `0x3d000` `RBBM_SECVID_TRUST_CNTL` (dword `0x0f400`). Guard: exactly these, only while GX reads on.
PASS: all read, fuse 0, RBBM status 1, CP registers at reset values (0). Upstream: "fuse 0, RBBM 1". Also logged: the SMMU slot 0 / bank 0 state G5b needs.

## 4. G5b: the GPU's SMMU context (mode 14)
Bank 0, ASID 2, stream-match slot 0, SID 0 only (upstream: the hypervisor aborts SID 1). GMU's bank 1 / slot 2 is untouched.
Gate before any store: S2CR[0] = fault, SMR[0] = 0, bank 0 SCTLR = 0, no global fault.
Stores in SMMU space (`0x3da0000`), recorded (+ ACTLR, which upstream writes itself before the kit):
`0x20004 = 0x32b`; `0x20000 = 0`; `0x01800 = 1`; `0x01000 = 0x1f300`; `0x20010 = 0x38011`; `0x20030 = 0x80803510`; `0x20020` (64-bit) `= ASID 2 | table
root`; `0x20028` (64-bit) `= 0x0002000000000000`; `0x20038 = 0xff44`; `0x2003c = 0`; `0x20058 = 0xffffffff`; `0x20610 = 2`; `0x207f0 = 0xffffffff`;
`0x20000 = 0x1167`; `0x00c00 = 0`; `0x00800 = 0x80000000`; `0x20610 = 2`; `0x207f0 = 0xffffffff`. 18 stores.
Mapped buffers (RAM): SQE 128 KiB at `0x100000` (GPU read-only), ring 32 KiB at `0x200000`, memptrs `0x300000`, power-up list `0x301000`, scratch `0x302000`.
**Must set `native_adreno_pool_mib = 0`:** the kit's default reserves 1536 MiB of kernel memory for user buffers on this call.
Guard: a G3c-style closed prefix for bank 0 / slot 0 with the table root checked, plus the kit's own recovery stores. Waits: the kit's TLB sync budget.
Clean stop: the kit disables the bank / quarantines the slot; then close. PASS: ready, 5 spans, no mismatch beyond the two known read-back bits, no fault.
Upstream: "bank 0 ready (oas 36, mismatch 0)". The context persists until reboot; no GPU unit uses it before the CP runs.

## 5. G5c: SQE microcode (mode 15)
No device store (RAM only). Firmware `gen80300_sqe.fw` (sha256 `046f5aea...`, 85,844 bytes), hash checked, bytes 4.. (85,840) copied into the SQE buffer
through a write-combined map, read back byte for byte. PASS: 0 differ. Upstream: the same. Clean stop: mismatch -> close; nothing was given to the GPU.

## 6. G5d: hw_init (mode 16)
**203 stores**, listed one per line with exact values in `PLAN-gpu-G5-hwinit-writes.txt` (columns: W, window 4 = GPU block `0x3d00000` / 5 = GMU,
offset, value): 199 GPU block, 4 GMU (`0x48104 = 4`, `0x57c38 = 0xff000000`, `0x48100` = read-modify-write of the low byte to `0x20`, `0x48040 = 1`).
Content: GBIF unhalt, secure-video TSB off, UCHE/GMEM ranges, UBWC, bicubic table, non-context registers per pipe (24 aperture switches), 47 CP protect
entries, APRIV, interrupt masks.
Guard: the file is compiled in as the sequence; each store must be the next entry (the one RMW recomputed from the read). Reads: its 8 check registers
and status. No waits. Clean stop: an access error stops the sequence; then close. PASS: step 9, 203 writes, 0 access errors, status registers without
fault bits; read-back mismatches reported (upstream had 1; more than that fails).
**Risk:** the first broad GPU register writes. If the hypervisor protects one on this ROM, the result is a bus abort and panic, not an error code; the
last log row then names the step. Two of these registers are security-related (secure-video TSB); upstream and Linux write them.

## 7. G5e: CP start and idle check (mode 17), still in secure mode
GPU-block stores, recorded: SQE base `0x2058 = 0x00100000`, `0x205c = 0`; ring `0x2000 = 0x00200000`, `0x2004 = 0`, `0x2008 = 0x20c`, `0x2010 = 0x00300000`,
`0x2014 = 0`, `0x201c = 0` (write pointer), `0x20b0 = 0`; `0x2020 = 0x00300008`, `0x2024 = 0`; `0x2054 = 1` (**the CP starts**); then write-pointer stores
(`0x201c`) after CP_ME_INIT and after the memory write; 46 aperture stores (`0x2070`) while building the 1480-byte power-up list (reads only otherwise).
Ring contents: `CP_THREAD_CONTROL` (concurrent binning off), `CP_ME_INIT` (mask, 3, `0x20000000`, 2, list address, `1<<31`); then `CP_MEM_WRITE` of
`0x05e9a810` to the scratch page.
Guard: exact registers and values; **before every write-pointer store the ring words in RAM must equal the expected packets** (the G4e doorbell rule).
Waits: each fence <= 200 ms (upstream), polled; no interrupt line is attached. After: idle check, `RBBM_STATUS` and CP fault/interrupt status read, SMMU
bank 0 fault status and global fault read.
PASS: both fences, scratch = `0x05e9a810`, no CP or SMMU fault (`0x400` in FSR is the format field), GPU idle. Upstream: fence 1, ok, 1480 bytes.
Clean stop: no further ring write; if no CP/SMMU fault, close; otherwise section 9. A CP that does not stop is contained by slumber + reset, untested.
The write pointer can be dropped by the GMU's register fence; upstream retries after reading `GMU_AHB_FENCE_STATUS`, which this stage keeps (reads, and
the same value stored again, at most 200 times).

## 8. G5f: zap shader through TrustZone (mode 18), your `eb60fa4b` zap
Your file parses clean (host): ELF32, metadata 4,044 bytes (headers 148 + hash/signature 3,896), one relocatable load of 888 bytes at `0x1000`, span 4 KiB.
V42 used another build (`9a0a7c63`); **whether the current TrustZone accepts yours is exactly what this stage finds out.**
Before building: confirm the zap region from the running phone (you, in Android or recovery: `ls /proc/device-tree/reserved-memory/ | grep -i micro`
and its `reg`). `0x9ea9a000 + 0x2000` comes from the recorded SoC device tree; the two trees on this host do not contain the node.

Secure monitor calls (`smc #0`, SMC64 SiP, args x0..x5), in order, each only after the previous returned status 0:
| # | Call | x0 | x1 | x2.. |
|---|---|---|---|---|
| 1 | is_call_avail | `0x42000601` | `0x01` | `0x02000207` |
| 2 | PAS is_supported | `0x42000207` | `0x01` | 13 |
| 3 | PAS init_image | `0x42000201` | `0x82` | 13, metadata physical address |
| 4 | PAS mem_setup | `0x42000202` | `0x03` | 13, `0x9ea9a000`, `0x1000` |
| 5 | (RAM) write the load segment into the region, write-combined | | | 888 bytes |
| 6 | PAS auth_and_reset | `0x42000205` | `0x01` | 13 |
| 7 | ring: `CP_SET_SECURE_MODE 0`, then `CP_MEM_WRITE 0x05ec0ff1` | write pointer `0x201c` | | fence <= 200 ms |
The metadata is one contiguous page below 4 GiB, cleaned to memory and never freed. The "interrupted" reply is re-issued at most 1000 times.
**Clean failure if TrustZone refuses:** any non-zero status or result stops there. No further call, no retry, no shutdown call, **no
`CP_SET_SECURE_MODE`**, no write to `SECVID_TRUST_CNTL`; the CP stays in secure mode. Log: call, status, result. Verdicts: -80 not available, -81 not
supported, -82 init_image, -83 mem_setup, -84 auth_and_reset, -85 secure exit failed. Then close. Reboot afterwards in every case.
Guard: only these five function numbers with these arguments; the region write only after mem_setup returned 0.
Not boundable: a call that never returns hangs that CPU (Power + Volume Down). Upstream: all three PAS calls 0 on the old ROM.
PASS: all calls 0, scratch `0x05ec0ff1`, `trust_cntl` read after = 0.

## 9. Clean stop, all stages
| Failure | Actions |
|---|---|
| Refused store, timeout or bad read-back, with no fault bit | stop the stage, run Close (OOB clear + slumber) |
| GMU fault bit, CP fault, SMMU fault | OOB clear, assert `CM3_SYSRESET`, verify, no slumber; reboot |
| A step of Close fails | stop at that step, assert reset if not yet done, log `g5 STOP: GX MAY BE ON`, no panic; reboot |
Every wait has a fixed count and a clock bound; no log line inside a protocol or fence wait. No stage writes flash.

## 10. Chain test, proofs, two images (each stage)
As G4: a runtime guard covering every new store; host tests of the real code against a simulator (store list = independent list; each wait failing;
refusals); `check-gpu-chain` with the new mode (earlier stages run and pass first; modes above refused; fault runs through the real probe; mutants for a
skipped stage, a missing release, a reordered stop). The simulator must model: no GPU-block access with GX off; no `CP_SET_SECURE_MODE` after a
refused zap. Object, archive, kernel and image diffs. Images `-1` (no log) and `-2` (logged), logs in `~/unixnu/logs/m5-gpu-g5<x>`. The next stage is
built only after the previous log is read. I run no phone commands.

## 11. Decisions for you
1. Approve the order in section 0 (adds G5-0 and hw_init; zap after CP start).
2. Build **G5-0 (slumber) alone** first? (recommended: it is the safety exit for everything after it).
3. G5a's CX_MISC reads (recommended: yes, read only; without the fuse values G5d runs blind).
4. G5f only after you confirm the zap region address on the phone.
5. Mode 12 and up end with GX powered down; mode 11's "leave it on" behaviour stays only for mode 11.

## 12. Zap region confirmed on the phone (2026-11-26, owner, Android with su)
Node `reserved-memory/gpu_microcode_region@9ea9a000`, `reg` = `00 00 00 00 9e a9 a0 00 00 00 00 00 00 00 20 00`: address `0x9ea9a000`, size `0x2000`.
Section 8's precondition and decision 4 are met.

## 13. Owner decisions, 2026-11-26
All four approved: the stage order (section 0); G5-0 built alone first; G5a reads the two CX_MISC fuse registers; every stage from mode 12 ends with
GX powered down. Added for G5d: before building it, diff the 203 hw_init writes against what upstream V42+ actually ran on amethyst, flag unknowns,
and split into batches if needed.

## 14. As built (2026-11-26): corrections to section 2, found by reading Linux again before building
- Linux's `a6xx_gmu_notify_slumber` makes two more writes after the slumber reply: `GMU_AO_AHB_FENCE_CTRL` (`0x57c40`) = 0 and
  `CX_FALNEXT_INTF` (`0x46fb4`) = 1 (the A8xx GEMNoC workaround). The power-down is therefore **12 stores**, 185 in all.
- Linux only logs a "GMU busy" timeout and carries on; this build stops there, as section 9 says.
- Guard: no table store after a recovery reset (found by check-gpu-g5).

## 15. G5a result (2026-11-26) and a correction to section 4
G5a-2 passed: fuse 0, freq limit 0, RBBM 1, CP at reset, smr0 0, s2cr0 fault, bank 0 FSR 0. **Bank 0 SCTLR reads `0x1ff9e506`, not 0.** Only its
translation-enable bit (0) is clear. The G5b gate is therefore "SCTLR bit 0 clear" (with S2CR[0] = fault and SMR[0] = 0); the kit writes SCTLR = 0
as its first store anyway. The host simulator for G5b must start bank 0's SCTLR at `0x1ff9e506`.

## 16. Bank survey (g5b0-2, 2026-11-26)
All unused banks (0, 2..21): CBAR/CBA2R/FSR 0, ACTLR 3, translation off; SCTLR/TCR/TCR2/TTBR/MAIR differ per bank and per boot (bank 0 SCTLR:
0x1ff9e506, then 0x3fe9e50e). Uninitialised content, not a configuration. G5b stays on bank 0. Its gate must not compare any of those values:
CBAR[0] = 0, CBA2R[0] = 0, SCTLR bit 0 clear, FSR 0, S2CR[0] = fault, SMR[0] = 0. The simulator must seed these registers with arbitrary values.
