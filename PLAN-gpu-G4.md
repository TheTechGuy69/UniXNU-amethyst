# Plan: GPU stage G4, the GMU clocks and GX (sheng-gpu-power=6..11), 2026-11-25, PLAN ONLY (nothing built, nothing approved)

Source of every value below: `scripts/log/GpuPowerBoard.h` (asteroids e12eb61, modes 6-11), `GpuPowerProbe.cpp` (asteroids bbf26b0, `gmuPrerequisites/gmuClocksOn/gmuState/gmuColdStart/gpuGx`), Sm7635Platform `ShengGmu.c`, the generated `ShengGmuSource.h` / `ShengGmuVotesSource.h` (`~/unixnu/.scratch/gmu-gen/build/sheng-gmu`, hashes in PINS.txt), `AdrenoHfiStartup.c`, linux 734bef5 `a6xx_gmu.c`, and the recorded hardware results V39-V41 in `scripts/log/WORKING-BOOT.md`. PLAN-gpu.md's G3 is NOT this stage; G3 (G3a/b/c) is done on hardware.

## 0. Where G3 left us and what is new in G4
- Done on hardware: G2 (CX GDSC + GPUCC clocks), G3a (GMU_Pool reserved), G3b (pool round trip), G3c (GMU SMMU context: bank 1 / ASID 1 / slot 2 / SID 5, 17 guarded stores, GFSR 0, bank FSR 0x400 = AArch64 format bits, not a fault; REPORT-boot-m5-g3c-2026-11-25.md).
- CX power-up and the SMMU programming do not survive a reboot, so every G4 boot repeats G2 (4 GPUCC stores), the survey, the pool test and G3c (17 SMMU stores) before its own stage. Modes are cumulative: `sheng-gpu-power=N` runs everything below N.
- **New in G4: the first writes to the GPU clock tree beyond G2 (mode 7), the first stores to the GMU window, ITCM/DTCM and the GPU block's GBIF (mode 9), the release of the GMU's CM3 core to run Qualcomm firmware (mode 9), and the first power votes (modes 10-11: HFI tables, then the GX perf vote and OOB GPU_SET).**
- The GMU is the only agent that ever talks to RPMh/AOP here. A8xx has no RSC/PDC setup writes (`SHENG_GMU_RSC_SETUP_COUNT 0`: "RPMh/PDC setup is done by AOP"); the host never stores to RSCC, PDC or any RPMh mailbox, and never writes GX_GDSCR (GPUCC 0x905c; the GMU owns it). Host-side RPMh traffic in G4 = reading the command DB (mode 6, read-only memory at `0x81c60000`). Rail and bus votes (GFX/MX/CX ARC, BCM) are made by the GMU firmware after mode 10/11 messages.
- Upstream saw all of it on this phone (V39-V41, 2026-11-19). **Caveat:** the ROM changed on 2026-11-18 (the owner flashed xiaomi.eu OS3.0.306 with its own TZ); V39-V41 predate that. The GMU firmware is byte-equal to the V41 one (sha256 6adcbf43..., checked), but the live command DB, AOP and TZ are not guaranteed equal. Mode 6 is therefore a real gate, not a formality: its rows must match V39 (below) before mode 7 is built.

## 1. Stages (each its own approval and image pair; X-1 `sheng-log=0` + `amethyst-touch-nolog=1` + gate 3, X-2 logged; the next pair is built only after the previous X-2 log is read)
| Stage | Arg | New hardware effect | Home gate verdict 1 (proposed) |
|---|---|---|---|
| G4a | `sheng-gpu-power=6` | **reads only**: GPUCC PLL0/RCG/branch registers, GCC vote words, the AOP command DB (RAM, read-only map) | clock snapshot done, DB magic `0c0330db`, parse 0, build 0 |
| G4b | `=7` | **GPUCC + GCC vote stores** (section 3), no GMU access | step 8, no failure, PLL locked, RCG read-backs equal |
| G4c | `=8` | reads only: GMU window + RSCC (maps them) | gate "ok" (CM3 in reset, RSCC idle, no stale HFI ready, no fatal bits) |
| G4d | `=9` | **GMU firmware load, GBIF stores, CM3 released**, HFI ready | `ShengGmuLoadAndStartHfi` success, FW_INIT_RESULT ready, HFI status bit 0 |
| G4e | `=10` | HFI startup messages (RAM + doorbell) | protocol status 0, acked stages `0xc6`, health 0 |
| G4f | `=11` | HFI perf/bw vote, OOB GPU_SET: **GX on** | not failed, GX off bits `0x3 -> 0` |
G4a and G4c are read-only; G4a can ride first at low risk. G4d is the point of no return for the GMU (it runs after that); G4f is the first power vote on shared rails.

## 2. Verdict and logging
New codes in the same style as G3c (`amethyst_gpu_read_verdict`, gate 3): -20 refused arg, -21 no thread (existing); per stage -30..-35 "precondition refused (nothing written)", -36 timeout, -37 I/O, -38 guard refusal, -39 post-check. Log rows are the upstream ones (`gmuclk ...`, `cmddb ...`, `hfi ...`, `gmu gate ...`, `gmuboot ...`, `gx ...`) plus, for modes 7-11, the guard summary (`stores=N refused=0`) and every store reaching the bus as `g4 store n: <window> <width> <offset> = <value>`, as G3c's log did.

## 3. Every write, with exact values
Offsets are byte offsets in the window; GCC vote window = `0x152000` (GCC `0x100000` + `0x52000`), GPUCC = `0x3d90000` (size `0x9800`), GMU = `0x3d37000` (size `0x68000`; byte = dword * 4 - `0x37000`), RSCC `0x3d50000` (read only), GPU block `0x3d00000` (size `0x40000`), CX_MISC `0x3d9e000` (never accessed).

### G4a mode 6: no store
Reads: GPUCC PLL0 (`+0x0,4,0xc,0x10,0x14,0x18`), GMU RCG `0x9318/0x931c`, HUB RCG `0x93ec/0x93f0`, HUB div `0x942c`, FF RCG `0x9474/0x9478`, six GMU branches `0x90d4,0x90e4,0x90bc,0x90e8,0x93e8,0x90f4`, seven critical branches `0x93a4,0x9008,0x9010,0x9064,0x93a8,0x9004,0x90cc`, the GCC GPU page (`0x171000`) `+0x15c` (DDRSS GPU AXI) and `+0x10` (memnoc), and the GPLL0 vote word (`0x152000`). Then a read-only, uncached map of `0x81c60000 + 0x20000` (the live DT's `aop_cmd_db_region`, no-map reserved memory) copied word by word and parsed. No GMU register is read (its clock is off).

### G4b mode 7: `gpb_gmu_clocks_on`, <= 34 stores, all in GPUCC except the first (V40 did 29: five of the seven critical branches were already on)
| Step | Window | Offset | Value | Source |
|---|---|---|---|---|
| 1 | GCC vote | `0x0` (`0x152000`) | `read \| 0x18000` (V40: `0060257f -> 0061a57f`) | gcc_gpu_gpll0_clk_src bit 15, gpll0_div bit 16 |
| 2 | GPUCC | `0x93a4,0x9008,0x9010,0x9064,0x93a8,0x9004,0x90cc` | `read \| 1`, only if bit 0 is clear | gpu_cc critical CBCRs |
| 3 | GPUCC PLL0 | `0x10` L_VAL | `0x44440024` | L 0x24, CAL_L/RINGOSC_CAL_L 0x44 |
| | | `0x14`, `0x20`, `0x24`, `0x28` | `0x7555`, `0x20485699`, `0x00182261`, `0x82aa299c` | alpha, CONFIG_CTL, U, U1 |
| | | `0x18`, `0x1c` | `0x400`, `0x5` | USER_CTL, USER_CTL_U |
| | | `0x30`, `0x34`, `0x38` | `0x3`, `0x9000`, `0x34` | TEST_CTL U, U1, U2 |
| | | `0x0` MODE | `read & ~1` (OUTCTRL off); then `read \| 4` (RESET_N) | |
| | | `0x4` OPMODE | `0` (STANDBY) | |
| 4 | PLL0 | `0x0` MODE | `read \| 4`; OPMODE `0x4 = 1` (RUN); poll LOCK_DET (bit 31) <= 1500 x 1 us; `0x18 \|= 0x7`; `0x0 \|= 1` (OUTCTRL) | V40: locked after 2 polls, mode `e0000005` |
| 5 | GPUCC HUB RCG | `0x93ec` | `\|= 2` (ROOT_EN), wait ROOT_OFF clear <= 500 us; `0x93f0 = (read & ~0x103f1f) \| 0x505` (GPLL0/3 = 200 MHz); `0x93ec \|= 1` (UPDATE), wait clear <= 500 us; `0x93ec &= ~2` | V40: cfg `0x505` |
| 6 | GPUCC GMU RCG | `0x9318` | same sequence on `0x9318/0x931c`, cfg `0x201` (PLL0_OUT_EVEN / 1 = 350 MHz) | V40: cfg `0x201` |
| 7 | GPUCC | `0x90bc` gpu_cc_ahb_clk | `read \| 1` | the one GMU clock T8 read disabled |
Mask for the CFG writes: `0x1f \| (3<<12) \| (1<<20) \| (7<<8)`. Then reads of all of it again. **Why it cannot affect other blocks:** every register is inside GPUCC (the GPU's own clock controller, CX power domain, already on from G2) except step 1, a GCC *vote* register in which bits 15/16 are the GPU's own gpll0 votes and the other bits belong to other masters (read-modify-write preserves them; a vote can only keep GPLL0 on, it cannot turn it off). PLL0 and both RCGs feed only the GMU and hub clocks. The run refuses (writes nothing) if GPUCC was not readable, CX is off, either RCG reads ROOT_OFF, or PLL0 USER_CTL bit 25 shows another voter (checked before any PLL write).

### G4c mode 8: no store
Maps GMU and RSCC uncached and reads 16 GMU words (SYSRESET, HFI_CTRL_STATUS, AO_HOST_INTERRUPT_STATUS, GMU2HOST_INTR_INFO, FW_INIT_RESULT, BOOT_CONFIG, CM3_CFG, GENERAL_8/9/10, AHB_FENCE_RANGE_0, ITCM word 0, DTCM version word, AO counter x3) and RSCC `SEQ_BUSY_DRV0` (`0x404`). Gate "ok" needs SYSRESET == 1, RSCC idle, HFI status bit 0 clear, no fatal bits (`AO & 0x29`, `INFO & 0x800000`).

### G4d mode 9: `ShengGmuLoadAndStartHfi` (firmware 88,708 B, sha256 verified before anything is written; 15 blocks, 4 non-empty)
In order (GMU window byte offsets; `CM3` = Cortex-M3 core inside the GMU):
| # | Target | Offset | Value |
|---|---|---|---|
| 1 | FAL_INTF `0x1f7ec`, FALNEXT_INTF `0x1f7ed` | `0x46fb0`, `0x46fb4` | `1`, `1` |
| 2 | RAM only: zero icache, dummy, debug, log payloads (pool `0xe6440000`, 16 MiB, WC map); HFI queue memory initialised; firmware block 12 (21,978 words) copied into the icache payload | | |
| 3 | ITCM, 123 words | `0x36000..0x361e8` | firmware block 11 (addr 0, 0x1ec B) |
| 4 | DTCM, 10 + 6 words | `0x3df98..0x3dfbc`, `0x3dfdc..0x3dff0` | firmware blocks 13, 14 (addr `0x10007f98` 0x28 B, `0x10007fdc` 0x18 B) |
| 5 | every TCM word read back and compared before CM3 is released | | |
| 6 | CM3_FW_INIT_RESULT `0x1f81c` / CM3_BOOT_CONFIG `0x1f801` | `0x47070`, `0x47004` | `0`, `2` |
| 7 | HFI_QTBL_ADDR `0x1f985` / HFI_QTBL_INFO `0x1f984` | `0x47614`, `0x47610` | `0x60008000` (HFI iova), `1` |
| 8 | AHB_FENCE_RANGE_0 `0x23b11` | `0x57c44` | `0x80c808c0` |
| 9 | CM3_CFG `0x1f82d` / GENERAL_10 `0x1f9ca` / GENERAL_8 `0x1f9c8` | `0x470b4`, `0x47728`, `0x47720` | `0x4052`, `0x08030000`, `0x60004003` (log iova \| 3) |
| 10 | **GPU block** GBIF (CX domain): `0xf00c, 0xf010, 0xf014, 0xf018` then `0xf000`, `0xf000` | GPU window | `0x71e20` x4, `0x20023000` x2 |
| 11 | MRC_GBIF_QOS_CTRL `0x1f50b` | `0x4642c` | `0x33` |
| 12 | SYS_BUS_CONFIG `0x1f40f`, ICACHE_CONFIG `0x1f400`, DCACHE_CONFIG `0x1f401` | `0x4603c`, `0x46000`, `0x46004` | `1`, `1`, `1` |
| 13 | CM3_SYSRESET `0x1f800` (still held), GENERAL_9 `0x1f9c9` | `0x47000`, `0x47724` | `1`, `0`; read-back of the 11 configuration registers must equal the table |
| 14 | **CM3_SYSRESET `0x1f800` = 0: the GMU core starts** | `0x47000` | `0` |
| 15 | wait FW_INIT_RESULT & mask == `0xbabeface` (mask `~0`, firmware version <= `0x20010004`) else `0x100` / `0x1ff`: <= 100 reads, 100 us apart, <= 10 ms | | V41: `0x100` |
| 16 | HFI_CTRL_INIT `0x1f986` = 1, wait HFI_CTRL_STATUS bit 0 (same budget) | `0x47618` | `1`; V41: HFI ready, phase 7 |
Fault bits (AO `0x29`, CM3 `0x800000`) are read on every poll. **Why it cannot affect other blocks:** items 1-9, 11-14 are GMU-private registers (GMU window `0x3d37000`); item 10 is the GPU's own bus interface in the CX domain (QoS/config for the GPU's DDR traffic, a master that does not run yet); RAM writes are inside the reserved pool (G3a/G3b). The GMU's only memory access path is its SMMU context bank 1 (G3c): it maps exactly the five payloads, everything else faults and is contained (GFSR/bank FSR stay logged). The released CM3 can reach GPU-side registers over its own AHB and talk to AOP through RSCC; AOP aggregates votes by maximum, so the worst a GMU request does is raise a shared rail or bus level, never lower anyone's. IFPC is not enabled (stage skipped, `enable_ifpc 0`), so no power-collapse sequencing runs.

### G4e mode 10: `ShengGmuColdStart`: mode 9, then four HFI commands (RAM queue + doorbell)
Each command is written to the HFI queue in the `hfi` payload (RAM) and announced by one store: HOST2GMU_INTR_SET `0x1f994` (byte `0x47650`) = `1`. Stages and ids (`AdrenoHfiStartup.c`): performance table (A8xx GPU_PERF, `table_format 1`: 10 GPU levels 264-1050 MHz with the cmd-db vote words `00380201 .. 01a00d09`, MX dependency votes; 3 GMU levels 350/650 MHz; DB parsed in mode 6), bandwidth table (8 entries), core start (message 14, payload `0`), start (message 10). ACD and IFPC stages are skipped. V41: 4 commands, stage 8, acked `0xc6`, 582 us, health 0. Per-command budget 1000 polls x 100 us, 100 ms each, 1 s in all. These messages *define* the votes the GMU may later make; they request none by themselves. Stores: 4 doorbells.

### G4f mode 11: `gpb_gx_on` (default level 6 upstream; **proposed first run: `sheng-gpu-level=1`**, see section 7)
| # | Target | Offset | Value |
|---|---|---|---|
| 1 | GMU2HOST_INTR_CLR `0x1f991` | `0x47644` | `0xffffffff` |
| 2 | GMU2HOST_INTR_MASK `0x1f993` | `0x4764c` | `0xff7fffff` (~CM3 fatal) |
| 3 | read PWR_CLK_STATUS `0x1f7e8` (`0x46fa0`): GX_HM_GDSC_POWER_OFF bit 0, GX_HM_CLK_OFF bit 1 | | V41: bits `3` (off) |
| 4 | HFI GX_BW_PERF_VOTE (id 30): `{ack 1, perf index, bw index}` in the HFI queue + doorbell `0x47650 = 1`; blocks for the ack (budget 1000 x 100 us, 100 ms) | | level 1: perf 1 = 264 MHz, ARC level 56 (vote `0x00380201`), bw index 1 (2,136,718 kB/s); level 6 (V41): perf 6 = 763 MHz, level 256, bw index 5 (6,671,875 kB/s) |
| 5 | HOST2GMU_INTR_SET `0x1f994` (OOB GPU_SET request, held) | `0x47650` | `0x40000000` (bit 30) |
| 6 | poll GMU2HOST_INTR_INFO `0x1f992` bit 31 <= 100 x 100 us, then GMU2HOST_INTR_CLR | `0x47648`, `0x47644` | ack bit `0x80000000`, clear value `0x80000000` |
| 7 | reads: PWR_CLK_STATUS, then GPU block RBBM_STATUS (`0x48`), RBBM_GFX_STATUS (`0x54`), RBBM_GFX_BR_STATUS (`0x68`), RBBM_GBIF_HALT (`0x28`), 100 ms later PWR_CLK_STATUS | | V41: GX bits `3 -> 0`, RBBM status 1, OOB acked after 2 polls |
The host writes no GPU-block register and no GPUCC register in this stage. **GX power:** GX_GDSC is switched by the GMU (GPUCC `0x905c` is logged at the end, never written by the host); the GMU turns it on in response to OOB GPU_SET and the perf vote, with ARC (GFX, MX dependency) and BCM (DDR/CNOC bandwidth) votes to AOP at the levels above. **Why it cannot affect other blocks:** the votes are floor requests aggregated by max; level 1 asks for the lowest GPU ARC level and bandwidth step; the GPU is idle (no CP, no ring), GMU interrupts masked to the CM3-fatal bit; GX stays on with the OOB request held, as upstream, until reboot.

## 4. Bounded waits (all fixed counts; nothing waits on hardware without a budget)
PLL lock 1500 x 1 us; each RCG root-off and update wait 500 x 1 us; branch-halt delays 10 us; GMU polls <= 100 reads 100 us apart and <= 10 ms per poll; HFI: 1000 polls x 100 us per command, 100 ms per command, 1 s in all (`limits {1000,100,100000,1000000}`); OOB 100 x 100 us; GX recheck 100 ms; the SYSRESET/read-back steps are single accesses. Worst case per stage well under 2 s (the pool test and G3c add about 1.4 s per boot as today).

## 5. Clean failure
- **G4a/G4c:** reads only; nothing to undo. A read that hangs the bus names its block as the last log line (stage rows are logged before each window).
- **G4b:** every precondition refusal writes nothing. A timeout (PLL lock, RCG) stops the sequence and logs; upstream leaves ROOT_EN set (as Linux does on that error) and PLL0 in RUN. All of it is the GPU's private clock tree. *Decision needed (as for G2): revert on timeout (PLL0 OPMODE `0`, MODE `&= ~5`) or leave. Recommended: leave, like G2.*
- **G4d/G4e:** on any failure ShengGmu reasserts CM3 reset itself (`CM3_SYSRESET = 1`, barrier, read-back must be 1: `reset_verified` in the log), poisons the device (no retry) and keeps all maps; the GMU stops running. The HFI startup failure path does the same.
- **G4f:** a refused vote or missing OOB ack stops the sequence and logs. *Decision needed:* upstream never clears the request. With linux's own non-legacy clear bit for GPU_SET (a6xx_gmu.c `.clear_new = 31`; `a6xx_gmu_clear_oob` writes `1 << bit` to HOST2GMU_INTR_SET when not legacy, checked in the pinned tree) the recovery store would be HOST2GMU_INTR_SET `= 0x80000000`. Recommended: add it on `no-ack` and `gx-off` only, inside the guard's recovery list.
- Always: the Home press happens only on verdict 1, so a lock screen is the failure signal; a hang is escaped with Power + Volume Down; no stage writes flash (X-1) and X-2's log window is the same bounded one as G3.

## 6. The runtime store guard, as in G3c (`AmethystGpuG4.h`, host-tested, mandatory)
Every device store of modes 7-11 passes `ag4_allow(window, width, offset, value)` before the bus; a refusal returns the I/O error the callers already handle and sets verdict -38. It replaces `gpb_mode7_writable` (offset only) and ShengGmu's unrestricted adapter by wrapping both `gpb_io.write32` and `ShengGmuIo.write32`:
- **GCC/GPUCC (mode 7):** step-structured allow-list: the exact `(offset, value)` of section 3 for constants; for read-modify-write entries the value must equal `(last value read from that offset) \| set` (or `& ~clear`) with the set/clear mask pinned; the seven critical-branch stores may be skipped but never reordered; at most 34 stores.
- **GMU window (modes 9-11):** only the offsets of section 3 with exact values; ITCM/DTCM stores must equal the firmware word at that address (the guard is given the sha-verified firmware and block plan, so a TCM store of any other value is refused); doorbell `0x47650` only `1`, `0x40000000` and (recovery) `0x80000000`; SYSRESET only `1` before step 14 and `0` exactly once.
- **GPU block:** only the six GBIF stores of item 10; every other GPU-window store refused (modes 13+ are not in this build). **RSCC, CX_MISC, GCC outside the vote word, GX_GDSCR, GPU SMMU (beyond G3c's closed prefix): no store at all.**
- Caps: total stores per stage, TLB/doorbell counters; the G3c guard stays in force for the SMMU window.
- The guard sits in a thin probe (extension of `AmethystGpuCxProbe.cpp`), not asteroids' 1,891-line `GpuPowerProbe.cpp` (modes to 19, unrestricted adapters). The needed objects are those `compile-gpu.py` already builds (ShengGmu, ShengGmuVotes, ShengGmuCommandDb, AdrenoHfi*, AdrenoFirmware, NativeAdrenoSha256) plus the G3c set; archive audit as for G3c (no static initializers, import allow-list, imports present in the kernel).
- **Proofs per stage (as G3c):** host test running the real `ShengGmu.c` (`SHENG_GMU_HOST_TEST`) and `gpb_gmu_clocks_on` against simulated windows with V40/V41's recorded read values, comparing the complete store sequence to the pinned tables; injected-failure runs (lock timeout, firmware hash, TCM read-back, FW_INIT timeout, HFI timeout, vote refused, no OOB ack) whose recovery stores are all allowed; a table of refused out-of-plan stores; object-level decode of the probe's tables; the four G2 store sites and the 17 G3c stores unchanged; kernel function diff vs the previous image (only the probe and the new archive code); config/args/ADT/seed/FD diff (only `sheng-gpu-power`, plus `sheng-gpu-level` for G4f).

## 7. Two-boot pattern and build
Same as G3: images from `build-routea.sh` with `configs/g3c.overlay`-style overlay naming the G4 archive, G3a's FD (`a4675c74`), seed3/out2, boot args byte-identical to G3c's except `sheng-gpu-power=<N>` (and `sheng-gpu-level=1` for G4f). X-1 = `sheng-log=0` + `amethyst-touch-nolog=1` + gate 3 (home screen = PASS, lock screen = STOP, no log pull); X-2 = same kernel `SKIP_KERNEL=1`, `sheng-log=1`, pull to `~/unixnu/logs/m5-gpu-g4<x>-2`. One stage's images are built only after the previous X-2 log is read. I run no phone commands; the owner runs `fastboot boot`.

## 8. Expected upstream rows per stage (V39-V41 on this phone; compare, then decide)
- **6 (V39):** cmd-db v1, magic `0c0330db`, parse 0 `ok`, build 0, aux gfx/cx/mx 32 B, sh0/mc0/acv 8, CN0 `0x50030`; HFI table: 10 GPU levels 264-1050 MHz (votes `00380201 .. 01a00d09`), 3 GMU levels, 8 bandwidths. Clock snapshot: PLL0 mode `0x100` (off), GMU/HUB RCGs "off", GMU branch on, CXO on.
- **7 (V40):** `gmuclk on step=8 ok writes=29 running=0 lock=2`, vote `0061a57f`, pll0 mode `e0000005`, hub cfg `0x505`, gmu cfg `0x201`.
- **8 (V40):** gate ok, reset `1`, hfi `0`, rscc `0`, cfg `0x4052`, AO counter running (+840 ticks over 10 us).
- **9 (V41):** `gmuboot ok`, phase 7, hash 1, reset_ok 1, fw_ready 1, hfi_ready 1, init `0x100`.
- **10 (V41):** `startup=0 stage=8 acked=000000c6 sent=4 polls .. t=582us health=0`; after: reset `0`, AO counter running, GMU log has words.
- **11 (V41, level 6):** `gx ok step=6 vote=0 fw=0 oob=2 info .. gx 00000003>00000000`, rbbm status 1. Level 1 expected the same shape (perf 1, bw 1).

## 9. Decisions (owner, 2026-11-25: G4a approved; yes to all four recommendations: first G4f vote at level 1, OOB clear on G4f failure paths, release GX after the first PASS, leave on PLL/RCG timeout; stages G4b..G4f still need their own approval)
Original list:
1. Approve stage by stage (G4a, then G4b, ..., G4f), each only after the previous X-2 log is read. G4a and G4c are read-only. G4d is the first GMU run and G4f the first power vote.
2. Revert-on-timeout for the PLL/RCG (recommended: leave, like G2).
3. First G4f at `sheng-gpu-level=1` (264 MHz, lowest ARC level and bandwidth) instead of upstream's 6, with a second pair at 6 afterwards? (recommended: yes).
4. Add the OOB clear (HOST2GMU_INTR_SET `0x80000000`) on the failure paths of G4f? (recommended: yes.)
5. Whether GX should stay on after PASS (upstream: yes, until reboot) or the stage should clear the OOB request after the 100 ms recheck and log GX status again (recommended for the first run: clear, so the first G4f boot ends with the GPU idle and the GMU free to power it down).
6. Accept that G4 votes ride on a ROM/TZ that changed after V41: mode 6's rows are the first check, and G4d is not built if they differ.

## 10. Not in G4
Modes 12-19 (GPU SMMU context for the GPU itself, SQE copy, hw_init, CP start, zap via SCM PAS 13, first IBs, user client) are G5/G6; they need the GPU-block writes this stage keeps disallowed. The zap pin question (owner's `eb60fa4b`, not V42's `9a0a7c63`) belongs to G5.
