# Plan: GPU stage G4e, HFI startup (the first host to GMU messages), sheng-gpu-power=10, 2026-11-26 (approved by the owner 2026-11-26, section 9)

Sources: `kits/AdrenoFirmware/AdrenoHfi.c` and `AdrenoHfiStartup.c`, Sm7635Platform `ShengGmu.c` (`ShengGmuColdStart`, `notify`), upstream
`scripts/log/GpuPowerProbe.cpp:322-410`, V41 in `scripts/log/WORKING-BOOT.md:347`, and the G4d log `~/unixnu/logs/m5-gpu-g4d-fix`.
Refines PLAN-gpu-G4.md section "G4e".

## 1. What G4d proved on hardware (g4d-fix-2, uptime 111 s, 0 write errors, 0 panics)
- 163 guarded stores, one release; `phase=7 fw_ready=1 hfi_ready=1 init=00000100 hfi=00000001`, 28 polls, no fault bits.
- Reassert verified (`readback=00000001`); guard `stores=164 refused=0`; `smmu_stores=17 verdict=1`; touch gate pressed Home.
- The firmware wrote its log buffer (`00000021 3126ac87 00000001 00000000`), so it ran and could write RAM through GMU SMMU bank 1.
- **After the reassert `HFI_CTRL_STATUS` still reads 1 (and FW_INIT_RESULT 0x100).** The reset does not clear them.

## 2. Consequence for the stage design
`ShengGmuLoadAndStartHfi` refuses a set HFI ready bit before it stores anything ("a stale ready bit cannot pass"), and a device allows one boot
attempt. So mode 10 must NOT run G4d's stage and then start again. It runs one cold start that contains G4d's load:

    modes <= 8 unchanged (G2, pool, G3c, G4a, G4b, G4c2)
    mode 9   : G4d as today (load, reassert)
    mode 10  : ShengGmuColdStart (the same 163-store load, then 4 HFI commands), then reassert. G4d's stage is not called.

This is the first exception to "modes are cumulative as separate calls": mode 10 contains mode 9's hardware work, it does not call its function.
The chain test must say so explicitly (section 7).

## 3. What the stage does
After the load reaches HFI ready (as proven), for each command: write it into the host to GMU queue (RAM, the `hfi` payload, queue 0), `dsb oshst`,
advance the queue's write index, ring the doorbell, then poll the response queue (queue 1, RAM) for the reply with the same sequence number.
Between polls the health check reads the fault bits, `CM3_SYSRESET` (must be 0) and `HFI_CTRL_STATUS` (bit 0 must be set).

| # | Stage | Message id | Payload words | Wire header (computed; the host test must confirm) | Content |
|---|---|---|---|---|---|
| 1 | performance table | 15 (TABLE, GPU_PERF) | 42 | `00102b0f` | 10 GPU levels (vote, MX dependency, kHz), 3 GMU levels (vote, kHz) |
| 2 | bandwidth table | 3 | 159 | `0020a003` | 8 bandwidths, 1 CNOC and 3 DDR BCM addresses and vote data |
| 3 | core start | 14 | 1 | `0030020e` | `0` |
| 4 | start | 10 | 0 | `0040010a` | none |

ACD and IFPC stages are skipped (`acd_enable_mask 0`, `enable_ifpc 0`). The table is the one G4a already builds from the live command DB (`gStartup`).
GPU levels as logged: 264 to 1050 MHz, votes `00380201 00400302 00800403 00c00504 00e00605 01000706 01400907 01800b08 01a00d09`, level 0 off.
GMU: 350 and 650 MHz, votes `00400302 00800403`.

**No vote is requested.** These messages give the firmware the tables it will vote from later. No `GX_BW_PERF_VOTE`, no OOB request, GX stays off
(that is G4f). Whether the firmware itself talks to AOP during core start is firmware behaviour that neither we nor the sources can show.

## 4. Device stores: 168 in total for this stage
| Count | Store | Value |
|---|---|---|
| 163 | G4d's plan, unchanged | the same offsets and values |
| 4 | HOST2GMU_INTR_SET, GMU window `0x47650` (the doorbell) | `1` |
| 1 | CM3_SYSRESET `0x47000` after success (the reassert) | `1` |

Nothing else: no RSCC, PDC, CX_MISC, GCC, GPUCC, SMMU or further GPU-block store; no OOB bits (`0x40000000`), no interrupt clear or mask.
Everything else the stage writes is RAM inside the reserved pool.

## 5. Guard (`AmethystGpuG4e.h`, `ag4e_allow`)
- Entries 1..163 are delegated to `ag4d_allow` unchanged.
- The doorbell is allowed only after the 163-store plan is complete, value `1`, at most 4 times.
- **The doorbell's value is always 1, so the guard checks what it announces.** Before allowing ring N it reads queue 0 from RAM and requires:
  the header of row N above; the write index advanced by exactly that packet's padded size; for 3 and 4 the exact payload; for 1 every word equal to
  the G4a levels and votes listed above (dependency words as in the G4a log: `ffffffff 0fffc2ff 0fffc3ff 0fffc4ff 0fffc5ff 0fffc6ff 0fffc7ff
  0fffc9ff 0fffcbff 0fffcdff`); for 2 the counts (8, 1, 3), wait masks and padding zero, CNOC address `0x50030`.
- **Limit:** the bandwidth table's DDR addresses and vote words were never logged on this phone, so the guard can only check its structure. The stage
  logs all 159 words before ring 2 (see decision 3).
- Recovery: `CM3_SYSRESET = 1` only, as G4d. Any other store is refused and gives verdict -38.

## 6. Bounds, failure, verdict, log
- Per command: at most 1000 polls 100 us apart and 100 ms by the clock; all four within 1 s. The load keeps G4d's 10 ms per poll.
- Any failure (timeout, firmware error reply, corrupt queue, health check, refused store): ShengGmu reasserts CM3 reset itself and verifies it,
  poisons the session, no retry, no replay. Maps are kept.
- Verdicts: G4d's codes for the load, plus -45 queue/transport error, -46 firmware error reply, -47 health check failed during the protocol.
  1 only if: status 0, stage 8, acked `000000c6`, sent 4, health 0, reassert verified, 168 stores, 0 refused.
- New rows: each queued command's header and payload before its ring; `g4e ring N`; `g4e hfi startup= stage= acked= sent= polls= fw_err= hdr= t= health=`;
  the response queue's indices and any skipped firmware message (count, header, code); the GMU log's first words.
- Expected (V41, same phone, before the ROM change): `startup=0 stage=8 acked=000000c6 sent=4 t=582us health=0`.

## 7. Proofs before an image is given out
1. Host test with the real `ShengGmu.c`, `AdrenoHfi.c`, `AdrenoHfiStartup.c` against a simulated GMU that answers on queue 1: exact 168 stores,
   headers and payloads equal an independently written expectation, acked `0xc6`.
2. Injected failures at each of the 4 commands: no reply, error reply, wrong sequence, corrupt queue header, fault bit, HFI ready lost, doorbell
   store failing: each ends in a verified reset with no further ring.
3. Guard refusals: ring before the plan completes, fifth ring, other value or offset, altered header or payload word, wrong order.
4. `check-gpu-chain`: add `AGC_MODE_G4E = 10`, move `AGC_MODE_MAX`, refused boot-arg list becomes 11 and above; the simulated GMU answers HFI. For
   mode 10: every stage up to G4c2 passes, the load rows appear inside G4e, G4d's own stage does not run. New mutants: G4e skipped; mode 10 calling
   G4d's stage first (must fail on the stale HFI ready bit, which the sim keeps as hardware does); one payload word altered.
5. Object decode: store sites unchanged for G2, G3c, G4b; the new `dsb oshst` queue barriers listed; doorbell reachable only through the guard.
6. Archive audit, kernel function diff against 706225c4, image diff (only `sheng-gpu-power` 9 to 10, kernel, ADT seed).

Two images as usual (-1 no log, -2 logged), pull to `~/unixnu/logs/m5-gpu-g4e`. I run no phone commands.

## 8. Risk compared with G4d
New: the firmware receives rail and bus tables and is told to start. The worst expected effect is that it raises a shared rail or bus level through
AOP, which takes the maximum of all requests, so it cannot lower another block's level; it lasts at most until reboot. A wrong table would matter at
G4f, when a vote is first made from it, which is why the guard pins it here. A hang stays recoverable with Power + Volume Down; no flash writes.

## 9. Decisions for the owner
1. Approve building G4e.
2. After success, reassert CM3 reset (recommended, as G4d: the boot ends with the GMU stopped) or leave it running as upstream did in V41. Resetting
   after START is not something V41 exercised; G4d only reset it before any message.
3. Bandwidth table: check structure and log all words (recommended), or first spend one extra boot that only logs the table, so G4e can pin it.
4. G4f stays unplanned in detail until G4e's log is read.

**Owner, 2026-11-26:** (1) G4e approved. (2) Reset after success; if the reset or its read-back fails, log a clear verdict, no panic.
(3) Bandwidth table: structure check and log all values (no extra boot). (4) stands: G4f is not planned in detail yet.
