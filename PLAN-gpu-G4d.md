# Plan: GPU stage G4d, GMU firmware load + GBIF stores + CM3 release (sheng-gpu-power=9), 2026-11-25, PLAN ONLY (nothing built, nothing approved)

Refines section 3 "G4d" of PLAN-gpu-G4.md (same table, same values; read that table as the store list). This file adds what G4c2 proved on hardware, the exact gate, the guard, the proofs, the failure handling and the decisions the owner must make. Sources as in PLAN-gpu-G4.md (ShengGmu.c, ShengGmuSource.h, GpuPowerProbe.cpp gmuColdStart path, V41 in WORKING-BOOT.md).

## 1. What G4c2 proved (log ~/unixnu/logs/m5-gpu-g4c2, uptime 127 s, 0 errors, 0 panics)
- With ahb 0x90bc reading 0 (CLK_OFF clear), the GMU window (0x3d37000) and RSCC (0x3d50000) answer: no bus hang, no fault. So the GPU AHB interface is reachable; the "reads 0" of 0x9008/0x9010/0x90bc is the registers' idle value, not a dead block.
- Gate row: `g4c gmu gate=ok reset=00000001 hfi=00000000 ao=00000000 cm3=00000000 rscc=00000000`: CM3 in reset, HFI not ready, no fatal bits, RSCC idle. This is exactly the clean pre-boot state V40 showed.
- `cfg=00004052 init=0 boot=0 gen8/9/10=0 fence=0` (CM3_CFG already 0x4052; nothing stale from a previous boot). AO counter ticks: +530 over the read window (V40 +840 over 10 us; different window, same "running").
- ITCM word 0 = 3e25184e, DTCM version word = 1a628811: the TCMs hold leftover non-zero bits, not firmware. G4d never relies on their content: it writes every firmware word and reads every word back before release (item 5).
- G4a-G4c rows all match V39/V40 on the new ROM, so the caveat in PLAN-gpu-G4.md section 0 is resolved for clocks, command DB and GMU windows. Still unverified on this ROM: the firmware actually running and AOP/RPMh answering (that is what G4d/G4e show).

## 2. What G4d does (modes are cumulative: 9 = G2 + pool + G3c + G4b clocks + G4c reads, then:)
1. Gate: the G4c2 gate must be ok (reset 1, hfi 0, rscc 0, no fatal bits) or the stage stops with -30 and writes nothing.
2. Firmware (88,708 B, sha256 6adcbf43... verified before any write; 15 blocks, 4 non-empty) loaded exactly as PLAN-gpu-G4.md section 3 items 1-16: FAL_INTF x2; RAM payloads in the pool (16 MiB at 0xe6440000, already round-trip tested in G3b); ITCM 123 words, DTCM 10+6 words; full read-back compare; boot config, HFI table address (0x60008000), fence range, CM3_CFG, GENERAL_8/9/10; 6 GBIF stores in the GPU block (0xf00c..0xf018 = 0x71e20, 0xf000 = 0x20023000 twice); MRC_GBIF_QOS 0x33; SYS_BUS/ICACHE/DCACHE = 1; read back the 11 config registers; then CM3_SYSRESET = 0 (the one release store); poll FW_INIT_RESULT (want 0xbabeface or the accepted 0x100 = V41) then HFI_CTRL_INIT = 1 and poll HFI status bit 0.
3. Total device stores (excluding the G2 four and G3c 17): about 4 + 123 + 16 + 16 other config + 6 GBIF + 1 release + 1 HFI_CTRL_INIT; the exact count comes from the host test against the pinned tables and is a hard cap in the guard.

## 3. New exposure versus everything done so far
- First stores to the GMU window, ITCM/DTCM, and the GPU block (0x3d00000, only the six GBIF offsets, CX domain).
- First time Qualcomm code runs on this phone: the CM3 can touch GPU-side registers over its AHB and talk to AOP through RSCC. It cannot reach RAM except through the GMU SMMU context (G3c: five payload mappings only; anything else faults and is contained, GFSR/bank FSR logged).
- Worst plausible outcome: GMU firmware requests a rail or bus level through AOP. AOP aggregates by maximum, so it can only raise a level, never lower someone else's. IFPC stays off (no power-collapse sequencing). No HFI power vote is sent in G4d (that is G4e/G4f), so GX stays off.
- Worst plausible hardware-side failure: a hang or panic from a bus access (stays visible as the last log row before reboot); recovery is Power + Volume Down; no stage writes flash in X-1 and X-2's log window is the bounded one used since G3.

## 4. Guard (ag4_allow, extends the G3c/G4b guard; mandatory)
- GMU window: only the offsets of the table with exact values; ITCM/DTCM stores must equal the sha-verified firmware word at that address (any other TCM value refused); SYSRESET only 1 before item 14 and 0 exactly once; HFI_CTRL_INIT only 1; doorbell 0x47650 not reachable in G4d (refused entirely).
- GPU block: only the six GBIF stores, exact offsets/values, each at most the planned number of times (0xf000 twice, others once).
- RSCC, CX_MISC, GCC outside the vote word, GX_GDSCR (0x905c), PDC, RPMh mailboxes, GPU SMMU beyond G3c's closed prefix: no store at all.
- Recovery list (the only stores allowed after a failure): CM3_SYSRESET = 1 (read-back must be 1, logged `reset_verified`).
- Caps: total stores per stage (exact from host test + 0 slack), refused stores set verdict -38.
- Also present from earlier stages unchanged: 4 G2 stores, 17 G3c stores, 29 G4b stores (mode 9 repeats them; sequence/counters must still read writes=4, smmu_stores=17, g4b stores=29).

## 5. Verdicts and expected rows (X-2 log)
- Unchanged rows first: G2/pool/G3c/G4a/G4b/G4c2 exactly as in the g4c2 log (gate ok).
- PASS (verdict 1): `gmuboot ok` rows per V41: phase 7, hash 1, reset_ok 1, fw_ready 1, hfi_ready 1, init 0x100 (or 0xbabeface), `guard stores=N refused=0` with the logged store list = the table, TCM read-back mismatches 0, no fatal bits, GFSR 0, bank-1 FSR unchanged (0x400 bits are format, not a fault), no panic.
- Clean stop codes: -30 gate not ok (nothing written); -36 FW_INIT or HFI timeout (reset reasserted and verified); -37 I/O; -38 guard refusal; -39 post-check (TCM compare or read-back mismatch before release, i.e. nothing released).
- STOP (owner reports, I do not build G4e): any panic, a hang with the last row inside the GMU/GPU window, reset_verified=0, refused>0, GFSR non-zero with a real fault bit, firmware hash mismatch, FW_INIT value other than 0xbabeface/0x100.

## 6. Proofs required before building (same set as G3c/G4b/G4c)
1. Host test running the real ShengGmu.c (SHENG_GMU_HOST_TEST) against simulated windows seeded with the G4c2 read values and V41's progress values: complete store sequence equals the pinned tables, count fixed.
2. Injected failures: firmware hash, TCM read-back mismatch, FW_INIT timeout, HFI timeout, I/O error: each leaves zero stores after the failure except the allowed SYSRESET=1, and none releases the CM3 before the read-back passed.
3. Table of refused out-of-plan stores (each other GMU offset, RSCC, GPU block offsets, wrong TCM word, second release).
4. Object-level decode of the probe's tables; the G2 four, G3c 17 and G4b 29 store sites unchanged; the new dsb/store sites listed and each tied to a guard entry.
5. Archive audit (no static initializers, import allow-list, imports present in the kernel) and kernel function diff vs the g4c2 kernel (5fde0d95): only the probe and the new archive code.
6. Config/args/ADT/seed/FD diff vs g4c2: only `sheng-gpu-power` 8 -> 9 and the archive path. FD stays a4675c74 (g3a), seed3/out2 7796d4fc, boot args otherwise byte-identical.
7. Two images as before: g4d-1 (sheng-log=0, amethyst-touch-nolog=1, gate 3: home screen = PASS, lock screen = STOP, no pull), g4d-2 (SKIP_KERNEL=1, logged, pull to ~/unixnu/logs/m5-gpu-g4d). I run no phone commands.

## 7. Decisions for the owner (nothing is built until these are answered)
1. Approve building G4d at all (first GMU firmware run; pre-requisite G4c2 PASS is met).
2. After a PASS, leave the CM3 running until reboot (upstream) or reassert CM3_SYSRESET = 1 and verify before the stage ends? Recommended: reassert and log it, so the first G4d boot ends with the GMU stopped (G4e re-releases it anyway in its own boot). One extra allowed store, same as the recovery store.
3. On FW_INIT timeout: reassert reset (as planned, no retry). Recommended: yes, no retry.
4. Accept 0x100 as a valid FW_INIT value (what V41 returned on this phone) alongside 0xbabeface? Recommended: yes, with the exact value logged either way.
5. Limit: stage stops at HFI ready; no HFI messages and no doorbell (G4e) in this build. Recommended: yes.
