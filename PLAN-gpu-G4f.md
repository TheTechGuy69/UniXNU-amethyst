# Plan: GPU stage G4f, the first power vote and GX on (sheng-gpu-power=11), 2026-11-26 (approved by the owner 2026-11-26; section 12 overrides sections 2, 3 and 7 where they differ)

Sources: `scripts/log/GpuPowerBoard.h:624-697` (`gpb_gx_on`), `GpuPowerProbe.cpp:415-486` (`gxVote`, `gpuGx`), V41 (`WORKING-BOOT.md:347`),
linux 734bef5 `a6xx_gmu.c` (OOB bits, `a6xx_hfi_irq`, shutdown) and `a6xx_hfi.c` (`a6xx_hfi_set_freq`, `a6xx_hfi_wait_for_msg_interrupt`),
and the G4e log `~/unixnu/logs/m5-gpu-g4e` (bandwidth table: `~/unixnu/verify-g4e/bandwidth-table-hw.txt`). Replaces PLAN-gpu-G4.md "G4f".

Decided by the owner (2026-11-25): first run at level 1 (264 MHz); the OOB clear on the failure paths; release GX after the first PASS.

## 1. What G4e proved
Cold start and all four HFI commands on hardware: acked `c6`, 575 us, health 0, queues 212/212 and 16/16, reassert verified, 168 stores, 0 refused.
The performance table the firmware now holds is the G4a one; the bandwidth table was logged for the first time.

## 2. The stage
Modes <= 8 unchanged, then ONE `ShengGmuColdStart` (G4e's load and four commands, NOT followed by a reset), then the vote and GX.
G4d's and G4e's own stages do not run (a set `HFI_CTRL_STATUS` forbids a second load). The level is fixed at 1 in this build: `sheng-gpu-level`
is not read, so no boot argument can raise it.

| Step | Action | Condition to continue |
|---|---|---|
| 0 | Before any store: encode and check the 4 startup messages and the vote | exact (section 4) |
| 1 | Cold start (as G4e) | startup 0, acked `c6`, health 0 |
| 2 | Clear the reply-waiting bit (S1) | |
| 3 | Read `PWR_CLK_STATUS` and GPUCC `GX_GDSCR` (`0x905c`, read only) | logged; expected GX off bits `3` |
| 4 | Queue the vote, ring (S2), wait for the reply | reply for sequence 5, error 0 |
| 5 | Clear the reply-waiting bit (S3) | |
| 6 | OOB GPU_SET request (S4), wait for the ack, clear the ack (S5) | `INTR_INFO` bit 31 |
| 7 | Read `PWR_CLK_STATUS` | GX off bits `0` |
| 8 | Read four RBBM registers (GPU block), wait 100 ms, read `PWR_CLK_STATUS` and `GX_GDSCR` | GX still on, no fault bits |
| 9 | Release: OOB clear (S6), wait 100 ms, read the status again | logged, not judged |

## 3. Every store (173 in all; GMU window `0x3d37000`)
| # | Register | Offset | Value | Meaning |
|---|---|---|---|---|
| 1-163 | G4d's load plan, unchanged | | | firmware load, one CM3 release |
| 164-167 | HOST2GMU_INTR_SET | `0x47650` | `0x00000001` | the 4 startup doorbells (G4e) |
| S1 | GMU2HOST_INTR_CLR | `0x47644` | `0x00000001` | clear MSGQ |
| S2 | HOST2GMU_INTR_SET | `0x47650` | `0x00000001` | doorbell 5: the vote |
| S3 | GMU2HOST_INTR_CLR | `0x47644` | `0x00000001` | clear MSGQ |
| S4 | HOST2GMU_INTR_SET | `0x47650` | `0x40000000` | OOB GPU_SET request (bit 30) |
| S5 | GMU2HOST_INTR_CLR | `0x47644` | `0x80000000` | clear the OOB ack (bit 31) |
| S6 | HOST2GMU_INTR_SET | `0x47650` | `0x80000000` | OOB GPU_SET clear (non-legacy `clear_new` 31): release |

Failure only: `CM3_SYSRESET` (`0x47000`) = `1`. No store to GX_GDSCR, GPUCC beyond G4b's, GCC, RSCC, PDC, CX_MISC, the SMMU beyond G3c's, or the GPU
block beyond G4d's six GBIF words. RAM writes: the reserved pool only.

### The `cm3=00000001` bit: clear it, as Linux does
It is `GMU2HOST_INTR_INFO` bit 0, MSGQ ("a reply is queued"), set by the firmware and not a fault (fatal mask `0x800000`). We read the queue
directly, so it did no harm in G4e. Linux writes it to `GMU2HOST_INTR_CLR` after each reply (`a6xx_hfi_wait_for_msg_interrupt`); this stage does
the same (S1, S3), so that a later reply is distinguishable and the log shows whether the bit comes back.
**Difference from upstream/V41:** `gpb_gx_on` instead writes `INTR_CLR = 0xffffffff` and `INTR_MASK = 0xff7fffff`. This plan writes neither: clearing
everything could erase a CM3 fault bit before we read it, and the mask only matters to a host interrupt handler, which we do not have. This sequence
without the mask write has not run on this phone (decision 2).

## 4. The vote, and the exact guard check
HFI message 30 (`GX_BW_PERF_VOTE`), payload `{ack_type 1, freq index 1, bw index 1}`, header `0x0050041e` (sequence 5), queue 0 write index
`212 -> 216`, reply expected on queue 1 (index `16 -> 20`).

| What index 1 means | Value |
|---|---|
| GPU frequency | 264 MHz: the lowest non-zero of 10 levels |
| ARC vote word | `0x00380201` (level 56, the lowest non-zero), MX dependency `0x0fffc2ff` |
| DDR bandwidth | 2,136,718 kB/s: the lowest non-zero of 8 |
| BCM words (bandwidth row 1) | `60fe43f9` (BCM `0x50004`, 1017), `629b8a6e` (BCM `0x50000`, 2670), `60000004` (BCM `0x50068`, ACV perfmode 4) |
| CNOC (`0x50030`) | the table's "GPU on" word `0x60000001` |

Guard (`AmethystGpuG4f.h`, extends G4e's):
- **Bandwidth table exact**: all 159 words must equal the G4e log (a constant table in the header), replacing G4e's structural rules. A different
  command DB (a ROM change) is refused before anything is written.
- Doorbell 5 only after 4 acknowledged rings and S1, over a queue holding exactly header `0050041e`, payload `1 1 1`, write index 216.
- S4 only after the guard itself finds, in queue 1, the reply to sequence 5 with error 0. S5 only after the ack bit was read. S6 once, only after
  S4. Each store at most once, in this order; anything else is refused.
- Reads: as G4e, plus the four RBBM offsets (`0x48, 0x54, 0x68, 0x28`) only after a read showed GX on. A read with GX off could hang the bus.
- Host tests need a command DB that produces this table: SH0 {unit 2100000, width 16, address `0x50004`}, MC0 {800000, 4, `0x50000`}, ACV
  `0x50068`, distinct VCDs (checked: every row matches).

## 5. "The vote can only raise a shared level": what is shown, what is assumed
Shown by this stage (checkable):
1. The host writes no rail, clock, bus or RPMh register: only RAM and the GMU registers in section 3. The guard enforces it.
2. The request is the lowest non-zero entry of both tables, and the table is pinned word for word.
3. The words in the vote carry magnitudes only (a level index; BCM valid/commit flags and amounts). None names another requester's vote.
Assumed (architecture, NOT provable from our sources, not testable here):
4. The GMU votes through its own RPMh requester (DRV), and the always-on processor combines requests per resource across requesters, taking the
   highest corner for voltage rails and a sum/maximum for bus bandwidth. Under that rule an added request cannot lower the result.
I searched for a quotable statement of rule 4 and found only the Linux BCM voter source, which aggregates the requests of one processor and does not
state how the always-on processor combines requesters. Supporting evidence, not proof: Linux and Android run GPU votes this way beside every other
processor's, and V41 voted level 6 on this phone. The firmware's own votes beyond the tables (for example during GX power-up) are its behaviour.
Effect if all holds: some rails and DDR may sit higher than without the GPU, until released or rebooted.

## 6. Bounded waits
| Wait | Bound |
|---|---|
| Load, startup commands | as G4e (10 ms per poll; 100 ms per command; 1 s in all) |
| Vote reply | at most 1000 polls 100 us apart AND 100 ms by the clock; fault bits and HFI ready checked each poll |
| OOB ack | at most 100 polls 100 us apart (Linux: 100 us / 10 ms), faults checked |
| GX settle, after release | fixed 100 ms each, one read |
No log line inside the protocol or the OOB wait (a line costs 6-10 ms).

## 7. Clean stop
| Where it fails | Actions | Verdict |
|---|---|---|
| Pre-check, setup | nothing written | -30 |
| Cold start | ShengGmu asserts and verifies reset (as G4e) | G4e's codes |
| Vote: no reply / firmware error | no OOB was requested; assert reset, verify | -36 / -46 |
| OOB: no ack | **S6 (OOB clear)**, then assert reset, verify | -49 |
| GX not on after the ack, or off again at 100 ms | **S6**, then assert reset, verify | -50 |
| Fault bit at any point | S6 if S4 was stored, then assert reset, verify | -47 |
| Guard refusal | S6 if S4 was stored, then assert reset | -38 |
| Reset not verified | log `g4f STOP: RESET NOT VERIFIED`, no panic | -42 |
A failure can leave the GMU's votes in place until reboot: removing them needs Linux's RPMh stop sequence, which writes RSCC from the host and is
outside what we allow. Reboot after any failed run.

**After PASS (differs from G4d/G4e): release GX, do NOT reset the GMU** (decision 1). S6 withdraws our request; whether the firmware then powers GX
down with IFPC off is not known and is logged. A clean power-off in Linux is `PREPARE_SLUMBER` (HFI), then reset, then the host's RSCC sequence.
Holding the CM3 in reset while it may still own a powered GX is something Linux does only together with that RPMh clean-up. V41 left the GMU running.

PASS (verdict 1) = vote acked with error 0, OOB acked, GX off bits 0 at both checks, S6 stored, no fault bits, 173 stores, 0 refused. The state
after the release is reported, not judged.

## 8. Expected log (V41 shape, level 1)
`g4f hfi startup=0 stage=8 acked=000000c6` ... `g4f msgq before=00000001 after=00000000` ... `gx before=00000003` ... `vote perf=1 bw=1 status=0
fw=00000000` ... `oob polls=<n> info=...` ... `gx after=00000000`, RBBM status words, `gx later=00000000`, `released: gx=<logged>`,
`g4f guard stores=173 rings=5 refused=0`, `g4f verdict=1`.

## 9. Proofs before an image is given out
1. Host test over the real `ShengGmu.c`, `AdrenoHfi.c`, startup and vote builders, simulated GMU: the 173 stores equal an independent list.
2. Injected failures: no vote reply, error reply, wrong sequence, no OOB ack, GX stays off, GX drops at 100 ms, fault bit at each step, failing
   stores for S1-S6, failing reset: the exact clean-stop actions and verdicts of section 7; S6 never without S4.
3. Guard refusals: every bandwidth word altered, every vote word altered, other level or bandwidth index, a second vote, S4 before the reply, S6
   before S4, other values/offsets, a sixth ring, RBBM reads with GX off.
4. `check-gpu-chain`: `AGC_MODE_G4F = 11`, `AGC_MODE_MAX` moved, 12 and above refused. Mode 11 runs G2..G4c, then G4f; G4d's and G4e's stages do not.
   Fault runs through the real probe for each row of section 7. Mutants: G4f skipped; G4e run first; reset after PASS; S6 missing on no-ack; a
   bandwidth word altered; logging inside the vote wait; boot-arg limit 10. Modes 9 and 10 unchanged (their tests must still pass).
5. Object decode: G2, G3c, G4b store sites unchanged; the new stage's single device store site; RBBM reads gated.
6. Archive audit, kernel function diff against 7fc773eb, image diff (kernel, ADT seed, `sheng-gpu-power` 10 -> 11 only).

## 10. Two images
g4f-1 (`sheng-log=0`, `amethyst-touch-nolog=1`, gate 3: home = verdict 1, lock screen = STOP) and g4f-2 (logged), pull to
`~/unixnu/logs/m5-gpu-g4f`. Nothing in this stage throttles for temperature; the GPU is idle at the lowest level, and I suggest rebooting after the
log is pulled rather than keeping that boot in use. I run no phone commands.

## 11. Decisions for the owner
1. After PASS: leave the GMU running after the release (recommended, section 7) or assert reset as in G4d/G4e.
2. Interrupt registers: clear only MSGQ and the OOB ack, no mask write (recommended), or copy V41's `CLR = ~0` + `MASK` writes exactly.
3. Read the four RBBM registers once GX is on (recommended; V41 did; first reads of the GPU block by our probe) or stay out of the GPU block.
4. Approve building G4f.

## 12. Owner decisions, 2026-11-26 (approved; these override the text above)
1. After PASS the GMU is left running (no reset).
2. **V41's interrupt clear + mask**, not the MSGQ-only clears. S1..S3 become:
   S1 `GMU2HOST_INTR_CLR` (`0x47644`) = `0xffffffff`; S2 `GMU2HOST_INTR_MASK` (`0x4764c`) = `0xff7fffff`; S3 doorbell 5 (`0x47650` = `1`).
   S4-S6 are unchanged, so the total stays 173. No MSGQ clear after the vote reply (V41 had none); the bit is logged at the end.
   Because S1 clears every bit, the stage reads `GMU2HOST_INTR_INFO` and the AO fault status immediately before S1 and stops on a fault bit.
3. The four RBBM reads happen only after `PWR_CLK_STATUS` reads GX on; otherwise they are skipped and the stage ends with verdict -50.
4. Build approved.

## 13. Correction, 2026-11-26
Sections 7 and 11 say a clean GX power-off needs the host's RSCC sequence (writes outside our rules). That is wrong: Linux's `a6xx_rpmh_stop` writes a
GMU register and only reads RSCC. The power-down is planned in PLAN-gpu-G5.md section 2 (G5-0).
