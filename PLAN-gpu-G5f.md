# G5f: the power-up register list, then the zap through TrustZone and the secure-mode exit (sheng-gpu-power=19). PLAN, not built. 2026-11-26

## 0. Where it runs
G5e's boot unchanged (… hw_init, CP start, three fences), then, with GX still held: A. the power-up list; B. the zap; C. the secure-mode exit; then
release and power-down. Replaces PLAN-gpu-G5.md section 8.
Sources: upstream cpStart end + zapStart (GpuPowerProbe.cpp modes 14-15, bbf26b0), AmethystSmc.c (sheng_smc_call), gpb_mdt_* (GpuPowerBoard.h),
NativeAdrenoPwrupList::buildA810 (5e2b23e), Linux 734bef5 zap_shader_load_mdt / a8xx_hw_init.

## 1. What upstream V42 did on this phone (old ROM, before the 2026-11-18 flash)
Mode 14: CP init fence 1, memory write ok, **power-up list 1480 bytes**. Mode 15: PAS 13 supported; its own zap (`9a0a7c63`, another build) parsed
(meta 0xfcc, 1 load); init_image, mem_setup, auth_and_reset status 0; CP_SET_SECURE_MODE 0 then a write of 0x05ec0ff1: done; trust_cntl 0.
Not recorded: the raw reply words, the metadata's physical address, whether any call was "interrupted".
Whether the current TrustZone accepts your zap is **unknown**; this stage finds out.

## 2. The zap file
`gen80300_zap.mbn`, 12,088 bytes, sha256 `eb60fa4b8c4ccf75cd62e33b3815a0d3712b23dffa8ded180f8cbd126656c51f`; the copy compiled in
(ShengZapFirmware.h) is byte-identical. Host parse: ELF32, headers 148 bytes, hash/signature segment 0xf38 at 0x2000, metadata 0xfcc, one relocatable
load of 0x378 bytes at 0x1000, span 0x1000 (fits the 0x2000 region).
**Before booting, please confirm it is still the phone's own** (read-only, in Android with su; if you have flashed anything since 2026-11-18, required):
`adb shell su -c 'find /vendor /odm -name "gen80300_zap*" -exec sha256sum {} +'`

## 3. A: the power-up register list (moved from G5e)
Built into the zeroed page at iova 0x301000, as upstream: header counts (72 IFPC, 45 preemption, 44 dynamic), then (offset, value) pairs and
(aperture, offset, value) triplets = **1480 bytes**. 161 register reads (only the three generated tables) and **46 writes of the aperture 0x2070**
(0 first and last, pipe << 12 before each dynamic read). Cleaned to memory. The CP only reads it on preemption / IFPC, neither of which is used yet.
Check: 1480 bytes, counts 72/45/44, every offset equal to the table's, rest of the page zero.

## 4. B: the SMC calls (SMC64 SiP, `smc #0`, x0 = function, x1 = argument description, x2.. = arguments)
Function = 0x42000000 | service << 8 | command. Each call only after the previous one succeeded.
| # | Call | x0 | x1 | x2 | x3 | x4 | Success |
|---|---|---|---|---|---|---|---|
| 1 | is_call_avail | 0x42000601 | 0x01 | 0x02000207 | 0 | 0 | x0 = 0 and x1 != 0 |
| 2 | PAS is_supported | 0x42000207 | 0x01 | 13 | 0 | 0 | x0 = 0 and x1 != 0 |
| 3 | PAS init_image | 0x42000201 | 0x82 | 13 | metadata physical address | 0 | x0 = 0, x1 = 0 |
| 4 | PAS mem_setup | 0x42000202 | 0x03 | 13 | 0x9ea9a000 | 0x1000 | x0 = 0, x1 = 0 |
| 5 | (no call) the load segment, 0x378 bytes, into the region, write-combined; read back and compared | | | | | | equal |
| 6 | PAS auth_and_reset | 0x42000205 | 0x01 | 13 | 0 | 0 | x0 = 0, x1 = 0 |
x5-x7 = 0. No other function number is ever issued; there is no shutdown, no memory re-assignment, no retry.
**"Interrupted" (x0 = 1)** is the calling convention's continuation, not a rejection: re-issue with x0 = 1 and the returned x6, as upstream and Linux
do; bounded to 1000 times **and** 1 s. Past the bound: stop (-108).

**Metadata page:** one contiguous 4 KiB page (headers + hash segment), cleaned to memory, never freed. Upstream asked for it below 4 GiB, but this
kernel **ignores that limit** (vm_lopage_needed is false and all managed RAM is at 0x8bf87c000-0x9ef87c000), so TrustZone gets a high address, as it
very likely did in V42. The address is logged.
**Region:** 0x9ea9a000 + 0x2000 (your DT read). Checked before any call: outside [gPhysBase, gPhysBase+gPhysSize) and not pmap_valid_address, so
XNU does not use those pages.
**Preconditions** (nothing is sent if one fails): G5e verdict 1; the file's sha256; parse rule 0 with meta 0xfcc, one load, span 0x1000; the region
check; the metadata page's content equal to the file's bytes after cleaning.

## 5. If TrustZone says no
Any x0 != 0, or x1 not the success value: log `call, x0, x1, x2, x3, again, microseconds` in hex (raw, uninterpreted), show it on screen, flush the
log, and **stop**: no further SMC, no write into the region (if refused before step 5), **no CP_SET_SECURE_MODE, no write to SECVID_TRUST_CNTL**, no
retry, no shutdown call. The CP stays in secure mode. Then the normal release + power-down. Reboot afterwards in every case.
Nothing is written to flash; whatever TrustZone remembers is gone at reboot.

## 6. C: secure-mode exit (only after all calls succeeded)
Ring submission 4, words 37-49: `70e60001 00000000` (CP_SET_SECURE_MODE 0), `703d8003 00302004 00000000 05ec0ff1`, fence 4
`48082c01 00000004 70460004 88000031 00300004 00000000 00000004`. Write pointer 50. Fence <= 200 ms. Check scratch+4 = 0x05ec0ff1, idle, no CP /
SMMU / hang fault.
Then (decision 2) Linux's GMEM_PROTECT re-write: aperture BR, 0x23824 = 0x00900000, aperture 0.
**What a PASS does not prove:** SECVID_TRUST_CNTL (0x3d000) already read 0 on this phone in secure mode (G5a), so reading 0 afterwards shows nothing.
The proof that the GPU really left secure mode is only the first drawing work (a later stage). Logged, not judged beyond "still 0".

## 7. Guard
- SMC: a table of the five calls with their exact x0-x4 (the metadata address is the one value taken from run time: page aligned, the allocated page,
  content already verified); each call allowed once, only after the previous one's success.
- Region: writes only after mem_setup succeeded, only offsets 0..0x377, only the file's bytes.
- Aperture: the 46 values in table order; reads only the listed registers.
- Ring: write pointer 50 only with auth_and_reset succeeded, fence 3 seen, ring words exactly as above, the power-up page equal to the built list.
- No store to SECVID_TRUST_CNTL exists in the code.

## 8. Waits and what cannot be bounded
Fence and idle waits as G5e (count and clock). SMC: **a call that never returns cannot be interrupted** from the kernel: the screen and the -2 log
show which call; hold Power + Volume Down. A TrustZone watchdog or bus fault would reset the phone.

## 9. Logging, screen, failures
Log + flush + screen before and after every SMC call and before the secure-exit write pointer; the power-up list's reads are shown on screen, logged
and flushed per list (3). A CP or fence failure still ends in release + power-down; only a GMU fault / lost GX / failed access takes the clean stop.
Verdicts: -100 not run; -101 guard refused; -102 power-up list; -103 zap preconditions (nothing sent); -104 call unavailable or PAS 13 unsupported;
-105 init_image; -106 mem_setup; -107 auth_and_reset (or region read-back); -108 a call did not finish; -109 secure-exit fence or scratch; -110 fault,
not idle or trust_cntl not 0; -99 access / GMU fault / GX off.
PASS: list 1480; calls 1-4 and 6 succeed; fence 4; scratch 0x05ec0ff1; no fault; idle; power-down; verdict 1.

## 10. Proofs, chain test, two images
check-gpu-g5f.c: guard (every altered argument, order, repeat after failure), region write rule, ring words, verdicts. check-gpu-chain mode 19 with a
TrustZone model behind the same smc hook (it reads the metadata from "memory", so an uncleaned page is wrong; it accepts only the five calls) and the
software CP extended with CP_SET_SECURE_MODE (refused unless auth succeeded). Fault runs: each call failing (status and result), unsupported, call
unavailable, interrupted once / for ever, region inside XNU memory, wrong zap bytes, region read-back wrong, fence 4 missing, fault after exit.
Every failing run asserts: **no SMC after the failing one, no region write if refused before it, no CP_SET_SECURE_MODE**. Mutants: retry on failure,
exit despite failure, result not checked, region written before mem_setup, metadata not cleaned, skipped region check. Object/archive/kernel/image
diffs; the only `smc` instruction in the archive is in the SMC helper (AmethystSmc.c). Images -1 and -2; logs in logs/m5-gpu-g5f.

## 11. Decisions for you
1. Order: power-up list **before** the zap, as upstream ran it here (recommended; a TrustZone refusal then still tests the list). Linux builds it
   after the secure-mode exit.
2. Include Linux's GMEM_PROTECT re-write after the exit (3 writes; upstream did not). Recommended: yes.
3. Following "interrupted" replies (section 4) is not a retry. Agree? Recommended: yes.
4. One boot for everything (recommended: it stops at the first refusal anyway), or first a boot that only makes calls 1 and 2 (no state change).

## 12. Zap file confirmed on the phone (2026-11-26, owner, Android with su)
`/odm/firmware/gen80300_zap.mbn` = `eb60fa4b8c4ccf75cd62e33b3815a0d3712b23dffa8ded180f8cbd126656c51f`: the file in section 2.

## 13. Result on hardware (g5f-2, logs/m5-gpu-g5f, 2026-11-27): PASS
- Power-up list: status 0, 1480 bytes, counts 72/45/44, 161 reads, 46 aperture writes, check 0.
- SMC 5/5 ok. init_image was "interrupted" twice (again=2, 18.4 ms) and then returned 0; the others needed no continuation. Metadata at physical 0x987771000.
- Region read-back: 0 bytes differ. Secure exit: fence 4, scratch 05ec0ff1, rptr 50, no CP fault, FSR 0x400 (format field), GFSR 0, trust_cntl 0 > 0.
- g5f ok calls=5/5 region=888 refused=0 exit=1 retries=0 gmem=3; slumber done (GX off, GMU in reset); verdict 1; no panic; boot went on (touch gate press at 135 s).
- Still open: that the GPU really left secure mode is only proved by drawing work (G6b).
