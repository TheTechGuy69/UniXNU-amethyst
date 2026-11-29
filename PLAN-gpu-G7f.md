# Plan: G7f, the Metal add-on and its hashes in the trust cache. 2026-11-29. PROPOSED (owner decisions in section 5); nothing built

Starting point: G7e-1b PASS (milestone/g7e1b-accelerator, db9221b). AGXAccelerator is registered with the three properties; 9 processes ask for
MetalPluginName; backboardd opens type 1 and is refused; 600 s hold with 1199 hangcheck ticks, nothing hung. G7f is the **trust-cache change**
(PLAN-gpu-G7.md section 0) and the first time user processes put work on the GPU.

## 1. What we have (host, checked)
| Item | State |
|---|---|
| Add-on | ~/unixnu/gpu-addon/asteroids-metal.addon 2d9c3790.. (unixnu bd4766ae, NativeAdreno 26c1da7 = our archive since G7e-0). 6 files, 2 Mach-O. Outside both repos; never committed or uploaded |
| Owner trust bundle | owner-trust.bundle 9f3e6ef7.. = 1 new module (2 entries) + the original static bundle's two modules byte-for-byte (7416ca4f..), REPORT-g7d-study S3 |
| The 2 hashes | ac372c31.. = NativeAdrenoMetal.bundle/libvulkan_freedreno.dylib; c09bf0ba.. = NativeAdrenoMetal.bundle/NativeAdrenoMetal (recomputed independently) |
| Delivery | pack-log.py `--gpu-addon` (NGPUADD2 -> Payloads/kernel.macho.gpuaddon, ADT GpuAddon via adt-add-gpuaddon.py), `--owner-trust`; kernel installs to /private/var/ngpu and mounts over /System/Library/Extensions only with `sheng-gpu-addon=1` |
| Command line | 842 bytes now; + `sheng-gpu-addon=1 sheng-gpu-irq=0` = 877 (warn 980, limit 1000) |
| Sandbox grant | NativeSandboxGrantProcess = backboardd (exact name; the V47 "*" lesson), already registered since G7e-1 |
| Open from S4 | a stale /private/var/ngpu on the persistent Data; the grant's exact matching |
| Not yet | user opens (refused by design), table switching (publish finds no board GPU context object, so no process can get an address space: `switching e00002d8`), stall handling (zero clock) |

Upstream on this phone (scripts/log/WORKING-BOOT.md V45-V52): the add-on installs only with sheng-gpu-addon=1 (V45/V47); backboardd composites on
the GPU once the grant names it (V48); the screen stays black until the seed's three CAEnable*Compression keys are false (V49/V50); with the CPU copy
the picture is right but slow, ~5-6 fps (V50); stalls happen and the driver's kick recovered all 24 of them in 326 s (V52).

## 2. Stages (one change per boot; each one logged image, --offset, its own approval)
| Stage | Content | PASS |
|---|---|---|
| **G7f-0** delivery + trust | G7e-1b + add-on payload + owner-trust.bundle (pack-time check, section 3) + `sheng-gpu-addon=1 sheng-gpu-irq=0`. Opens stay refused | add-on installed (6 files, mounted), both hashes logged as present in the loaded trust cache, the plugin bundle loads in at least one asker with no `cdhash not in trust cache` for it, open refused, CPU path, hold PASS as G7e-1b |
| G7f-0b host study | how to hand our GPU context to publish as the board context object (table switching mode 1: TTBR0 writes into CB0); the exact new device writes; SQE refusal of CP_SMMU_TABLE_UPDATE from a user IB | a table of writes and a design; a stop if the handover cannot be done without a second bring-up |
| **G7f-1** first client | accelerator forwards opens to native_adreno_new_user_client **for backboardd only** (others still refused); table switching on; write fence widened per decision 4; clock per decision 5; GPU on for the whole boot (no power-down), temperature watch kept | backboardd opens, composites on the GPU, 0 SMMU faults, 0 hangs (or every stall recovered), picture correct (owner), max temperature logged |
| G7f-2 all clients | the backboardd-only filter dropped (SpringBoard, Preferences, Spotlight as V52) | as G7f-1, crash list compared with G7e-1b's |

The display stays the CPU copy (slow). The GPU presenter and 120 Hz are G8.

## 3. Trust cache: pack-time check and boot log (owner decision 2 of PLAN-gpu-G7.md)
- Before packing: parse owner-trust.bundle and the original static bundle; build stops unless owner = one new module of **exactly** {ac372c31..,
  c09bf0ba..} + the original's modules byte-for-byte, **and** the two hashes are recomputed from the add-on file being packed. Both hashes and
  the three bundle sha256s go into the build log, the report and stages.toml expect lines.
- At boot: one line naming the trust-cache module count and whether each of the two hashes is present (read only, no change to AMFI).
- The image then contains a changed trust bundle: local only, as every image (never shared or uploaded). The milestone note says which bundle.

## 4. Risks
- a8xx has no hang recovery: a real hang (not a stall) means a reboot. The hold's temperature stop (70.0 C) stays.
- With live clients the GPU cannot be powered down at the end of the boot: GX stays on until reboot.
- User IBs run on the CP: bounded by the per-process page table (SMMU) and CP_PROTECT (47 writes); the SQE's handling of a user
  CP_SMMU_TABLE_UPDATE is unverified (G7f-0b).
- Stale /private/var/ngpu from a later or earlier add-on on the persistent Data partition.
- Black screen if the seed's CAEnable*Compression keys are not false (check seed-skipsetup.packed on the host before G7f-1).

## 5. Decisions for the owner (recommendation first)
1. **Split:** G7f-0 (delivery and trust only, opens refused) as its own boot, then the G7f-0b host study, then G7f-1. Alternative: G7f-0 + G7f-1 in one boot.
2. **Trust cache (asked again, as S3 required):** use owner-trust.bundle 9f3e6ef7 = original + exactly ac372c31 / c09bf0ba, with the section 3 check
   and logging. Alternative: build our own bundle from the original + the two recomputed hashes (same content, our own tool).
3. **First client:** backboardd only in G7f-1, all clients in G7f-2. Alternative: everyone the sandbox allows from G7f-1.
4. **Writes after publish (G7f-1):** widen the fence to what the driver needs and nothing more: TTBR0 of CB0 (table switch), and stall stage 1
   (TLBIALL + write pointer again). The GBIF halt (0xf114, stall stage 3) stays refused and logged. Alternative: no fence after publish (upstream: SMMU only).
5. **Clock (G7f-1):** give the service a real clock so stalls are kicked (V52 needed 24 kicks in 326 s; with the zero clock a stalled frame is never
   recovered). Alternative: keep the zero clock (waits capped at 50 ms, no kicks) and accept stuck frames.
6. **End of boot:** GPU on until reboot; at 70.0 C the service is closed (every driver store refused, clients get errors) and logged, no power-down
   while connections exist. Alternative: at 70.0 C request a reboot.
7. **Stale /private/var/ngpu:** G7f-0 logs what the install found and replaced; a host read of the kernel's install code first, and if it does
   not overwrite, the image clears the folder before install. Alternative: the owner wipes it from Android before each add-on change.
