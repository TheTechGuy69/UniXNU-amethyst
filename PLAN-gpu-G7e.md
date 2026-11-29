# Plan: G7e, the accelerator Metal discovers (no add-on). 2026-11-28. APPROVED by the owner 2026-11-28 (all five recommendations, section 6); G7e-0 being built

Starting point: G7d-3 PASS (PLAN-gpu-G7d.md section 18, milestone/g7d3-publish): NativeAdrenoGpu published, rounds through the service, hold, power-down,
service closed. G7e is the "accelerator" row of PLAN-gpu-G7.md section 0: userspace can *find* a GPU, but nothing to run on it is installed yet
(the Metal plugin bundle arrives with the add-on in G7f). Upstream did this as V45 (sheng-gpu-power=19, see scripts/log/WORKING-BOOT.md:378):
accelerator registered, backboardd, SpringBoard, mediaserverd, WidgetRenderer and CollectionsPoster read its properties, MetalPluginName read 0 times,
UI stayed on the CPU. That is the result G7e expects on this ROM.

## 1. How Metal discovery finds a GPU (from the sources)
- The original discovery: IOServiceMatching("IOAcceleratorES") -> property MetalPluginName -> /System/Library/Extensions/<name>.bundle,
  class MetalPluginClassName. Without the bundle (no add-on) no device is made: the process keeps its CPU path.
- The service: NativeAdreno's `AGXAccelerator : IOAcceleratorES` (drivers/Adreno740/NativeAdrenoAccelerator.cpp, 50 lines). Its only overrides:
  newUserClient (forwards to native_adreno_new_user_client in NativeAdrenoPublish.cpp) and copyProperty (counts readers, MetalPluginName readers
  by process name, in native_adreno_metal_diag).
- IOAcceleratorES lives in the original IOGPUFamily kext. Its metaclass exists only after `OSKextLoadKextWithIdentifier("com.apple.iokit.IOGPUFamily")`,
  so AGXAccelerator's static initializer must be stripped from __mod_init_func and run after that load (upstream publishMetal, GpuPowerProbe.cpp:1492-1545).
  Size check: sizeof(IOAcceleratorES) == 136 (drivers/AdrenoMetal/OriginalAcceleratorABI.h static_assert; upstream checks it at run time too).
- Properties upstream sets: MetalPluginName "NativeAdrenoMetal", MetalPluginClassName "NativeAdrenoMetalDevice", NativeSandboxGrantProcess
  "backboardd" (exact name: v47/v48 lesson). Then attach(platform) + registerService.
- Opens: anything except open type 0x4147 (the plugin's) is refused kIOReturnUnsupported and counted as "foreign" (IOGPU library type 1).
  Type 0x4147 mounts a connection with **its own address space** (TTBR0 switch), which our fence refuses (G7d-3 decision 5).

## 2. Checked in our tree (host, today)
| Item | State |
|---|---|
| IOGPUFamily in our kernel collection | yes (verify-g7d2p/new.macho has com.apple.iokit.IOGPUFamily, IOAcceleratorES, IOGPUDevice) |
| Loaded today? | no: the G7d-3 log has no IOGPU/IOAccel/Metal/AGX line at all. G7e is the first boot that loads it |
| Sandbox grant patch | in the kernel (string NativeSandboxGrantProcess present); not exercised until a plugin opens (G7f) |
| Board-class helper OSKextRegisterBoardClasses | **not** in our kernel. Our pattern is the display probe's preModLoad/postModLoad window (G7d-3 publish classes). It runs before IOGPUFamily is loaded, so G7e needs a **second window** after the load |
| Add-on mount hooks | present (native_gpu_addon); not used in G7e (no sheng-gpu-addon=1) |
| NativeAdreno source of the archive | **5e2b23e** (.scratch/gpu-src/NativeAdreno, compile-gpu.py:18; checked equal to `git archive 5e2b23e` today) |
| Add-on built against | 26c1da7 (PLAN-gpu.md:21) = 5e2b23e + 2 commits: 38227e7 (ABI: SetPriority 17, Note 18 declared, answered Unsupported) and 26c1da7 (deferred unmap of a freed BO until the client's jobs pass it). NativeAdrenoUserClient.{cpp,h} and NativeAdrenoABI.h only, +92 lines |

Correction to PLAN-gpu-G7.md section 1 / G7d section 1 ("drivers are at 26c1da7"): true for the drivers/Adreno740 checkout, **not** for the archive,
which has always compiled 5e2b23e. The add-on's plugin talks to 26c1da7's user client, so the archive must move before G7f.

## 3. Stages (one change per boot; each one logged image, --offset boot, its own approval)
| Stage | Content | PASS |
|---|---|---|
| **G7e-0** | GPU archive from **26c1da7** instead of 5e2b23e; nothing else in the code. Same G7d-3 path (publish, rounds through the service, hold, close). Command line + `amethyst-gpu-hold=60` (owner: 863 bytes) | check g7d3's lines, with TLBIVAL/TLBSYNC counts as the host model predicts for the deferred unmap (may differ from 12/12: host chain decides before the build) |
| **G7e-1** | load IOGPUFamily, second OSMetaClass window, register AGXAccelerator with the three properties; opens refused (section 4) | stage 5 (registered), property readers named, MetalPluginName reads logged, 0 opens served, UI on the CPU as G7d-3, home, hold, power-down |

G7e-0 first so that a G7e-1 change in system behaviour is not mixed with a driver change, and G7f then changes only the add-on and the trust cache.

## 4. G7e-1 design (proposed)
- Order in the GPU probe (only with amethyst-gpu-guards=0, after G7d-3's publish and rounds passed): OSKextLoadKextWithIdentifier(IOGPUFamily)
  (log before and after: a load hang names itself) -> getMetaClassWithName("IOAcceleratorES"), size 136 -> preModLoad / accelerator static init /
  postModLoad -> allocate, init, setProperty x3, attach(platform), registerService. Stages 1-5 and the status logged as upstream's "metal" row; any
  failure: log, no accelerator, the rest of the boot exactly as G7d-3 (verdict stays G7d-3's; G7e's own verdict code -200..-209).
- **Opens in G7e (decision 2):** the accelerator class is our own small file (AmethystGpuAccelerator.cpp, the driver's 50 lines with one change):
  newUserClient logs opener name and type and returns kIOReturnUnsupported for **every** type, plugin type included. copyProperty counts as the
  driver does. G7f then replaces that one function with the forward to native_adreno_new_user_client.
- The accelerator stays registered for the boot (as NativeAdrenoGpu). After the hold the GPU is powered down and gG7fClosed refuses all driver bus
  access, so a late reader only reads properties.
- Report rows at the hold start, every 60 s of the hold and at the end: property reads, last reader, MetalPluginName reads + up to 12 process names,
  foreign/refused opens with types. Screen: "G7E OK CODE 1 / ACCEL R <n>" after the G7D3 line.
- Host: the chain test gets a stand-in for the load/window/register steps (as for AmethystGpuPublish.cpp); cases: kext load fails, metaclass absent,
  size wrong, postModLoad fails, attach fails; mutants: properties missing/misspelt, open not refused, accelerator published with guards absent.
- **Hangcheck count (owner, 2026-11-28), so "0 hangs" is shown, not assumed.** The driver's hangcheck thread (NativeAdrenoPublish.cpp
  nativeAdrenoHangcheck, every 500 ms) calls NativeAdrenoSubmit::hangCheck -> NativeAdrenoRing::observeFence -> the ring's cache acquire callback,
  which is ours (g5eAcquire, AmethystGpuCxProbe.cpp). G7e-1 counts acquire calls made outside the probe's own waits (the hold has none) as
  hangcheck ticks, and reads the driver's counters: native_adreno_recovery[0] (hangs), [1] restarts, [6]/[7] guilty/kernel-VM hangs,
  native_adreno_recovery_fault[0], and NativeAdrenoSubmit::stats().hangs/timeouts/poisoned_jobs. Log row at every hold row and at the end:
  "g7e hangcheck ticks=<n> hangs=<h> restarts=<r> faults=<f> submit_hangs=<s> poisoned=<p>". PASS needs ticks > 0 (about 2 per second
  of the hold; at least hold_s while the service is open) and hangs = restarts = faults = submit_hangs = 0. Host: the stand-in drives the
  hangcheck loop body; mutants: the tick counter never incremented, a hang not reported.
- Boot args: none new beyond G7e-0's. `sheng-gpu-metal-opens` is not read by our class.

## 5. Risks
- **First load of IOGPUFamily on this port.** It is an Apple family kext with no Apple GPU below it; V45 loaded it on this phone (old ROM, same
  iPadOS) without trouble. A panic or hang at the load is visible in the log line before it.
- **Userspace behaviour changes** because an accelerator now exists: processes read it, find no bundle, keep their CPU path (V45). CoreAnimation /
  CoreImage may log more. Crash list compared with G7d-3's (0 reports).
- A process asking the IOGPU library for a device opens type 1: refused (Unsupported), as upstream. Not a hardware path.
- No GPU register access is added by G7e-1. G7e-0 changes the driver code that runs the rounds (deferred unmap): new timing of TLB invalidations.

## 6. Decisions (owner 2026-11-28: all five as recommended)
1. **Split:** recommend G7e-0 (driver pin 26c1da7, own boot) before G7e-1. Alternative: stay on 5e2b23e until G7f (then G7f changes the driver too).
2. **Opens during G7e:** recommend our own accelerator class that refuses every open and logs it (section 4). Alternative: link the driver's
   NativeAdrenoAccelerator.o unchanged (a plugin-type open would mount a connection that our fence then stops at its first TTBR0 write).
3. **Where the accelerator is registered:** recommend after the rounds through the service and before the hold, so the readers appear during the
   hold rows. Alternative: at the end of the hold (fewer readers, the GPU already off).
4. **Properties:** recommend upstream's three (MetalPluginName NativeAdrenoMetal, MetalPluginClassName NativeAdrenoMetalDevice,
   NativeSandboxGrantProcess backboardd) already in G7e-1, so G7f adds no registry change. Alternative: only the first two now.
5. **GX:** recommend unchanged from G7d-3 (hold amethyst-gpu-hold seconds, temperature stop 70 C, then power-down). Keeping GX on for the whole boot
   belongs to G7f, where a client will use it.
Open for G7f (not decided here): per-process address spaces (TTBR0 writes through the fence), the driver clock (zero today, caps waits at 50 ms),
the trust-cache check (owner-trust.bundle = original + exactly ac372c31, c09bf0ba), sheng-gpu-addon=1 sheng-gpu-irq=0 (~35 bytes of command line).

## 7. G7e-0 built (2026-11-28): one logged image, NOT booted (REPORT-boot-m5-g7e0-2026-11-28.md)
boot-m5-g7e0-2.img ce327b54..., archive libAmethystGpuG7e0.a 9456e867fd790535 from NativeAdreno 26c1da7 (.scratch/gpu-src/NativeAdreno-26c1da7,
checked = git archive). compile-gpu.py takes AMETHYST_ADRENO_SRC, build-gpu-g7d3.py AMETHYST_GPU_STAGE (absent = G7d-3 unchanged); build-gpu-g7e0.py sets
both. Object proof: UserClient changed; probe and publish only the client size 0x18e8 -> 0x18f8; 16 others path-only. Chain --no-cache PASS.
Command line 863 bytes (+ amethyst-gpu-hold=60).

## 8. G7e-0 booted PASS (2026-11-28, logs/m5-gpu-g7e0, --offset)
unixnu_build.py check g7e0: PASS (stamp ~/unixnu/.checks/boot-m5-g7e0-2.img.check). Screen (owner): UTC 13-28-25 correct, G7D2 OK CODE 1,
G7D3 SVC R 4 4 B 32, G7D DONE CODE 1 after the 60 s hold, home. Log: clock set wall 1795872505 (counter 32535); publish status 0 service 1,
opened 3 closed 3; rounds 4 4 burst 32 fences 41 42 74, wptr 68, TLBIVAL 12, TLBSYNC 12, refused 0 (same counts as 5e2b23e: the deferred unmap
adds no invalidation on this path); hold 60 s, first 50.1/50.1 C, max 58.8/59.2 C (phone warm from gaming, owner ~53 C before boot);
slumber done at 107 s; Home at 118.6 s; 0 crash reports. Driver pin 26c1da7 confirmed on hardware; G7e-1 next.

## 9. G7e-1 built (2026-11-28): one logged image, NOT booted (REPORT-boot-m5-g7e1-2026-11-28.md)
boot-m5-g7e1-2.img c2d8855c..., archive libAmethystGpuG7e1.a 964765859fdafa4d (40 objects, 283 imports). New: AmethystGpuAccelerator.cpp (opens
refused), AmethystGpuMetal.cpp (load, window, register, rows, hang counters), the IOAcceleratorES bindings object (re-checked against the candidate
on every build), gpu-g7e1-imports.txt (8 reviewed kernel imports). Ticks = g5eAcquire calls while gG7dHolding. Chain --no-cache PASS, 169 mutants.
Command line 842 bytes (amethyst-gpu-hold dropped: 600 s default). Boot --offset, pull to logs/m5-gpu-g7e1, check g7e1.

## 10. G7e-1 booted FAIL -208 (2026-11-28, logs/m5-gpu-g7e1, --offset); section 4b: G7e-1b (owner approved 2026-11-29)
Everything G7e-1 set out to show passed: IOGPUFamily loaded, AGXAccelerator registered (stage 5, 3 properties), 1199 hangcheck ticks in 600 s,
0 hangs/restarts/faults/poisoned, every open refused (backboardd type 1, once), 77 property reads, MetalPluginName asked by 12 processes;
G7d-3 verdict 1. The only failed rule: `timeouts 3`, already at t=0 and unchanged through the hold. NativeAdrenoSubmit's timeout count runs from
attach; NativeAdrenoPublish.cpp's externalMethod splits each fence wait into zero-timeout polls, and the core counts each poll that finds its fence
unwritten. G7d-3's rounds made three waits (fences 41, 42, 74). The chain test missed it: its stand-in service called the core once with 50 ms and
its CP ran a job at the write-pointer store, so no poll ever missed.

4b. G7e-1b (all four fixes, one logged image):
1. The submit counters are taken as the hold starts (g7gBase, after the rounds, before the accelerator); the hold must add no timeout (-208).
2. `g7e1 before the hold:` logs the driver's fence-wait counters (calls, timed out, last fence and what was written, newest, completed) and the
   service's (waits, pauses, us waited, longest). Every timeout before the hold must be an early poll: as many as the service's pauses (-209).
   Row format: `(failed 0 guilty 0 kernel_vm 0) timeouts N in the hold (before it B, service pauses P)`.
3. Chain test: the stand-in service polls as externalMethod does and the CP runs the service's jobs only after a poll missed; the chain now shows
   3 timeouts before the hold, 3 pauses, 0 in it, verdict 1 (the phone's numbers); the rule's -208 / -209 / 1 cases checked directly; 6 mutants.
4. stages.toml `[g7e1b]` (G7e-1's table stays as the record of its FAIL).

## 11. G7e-1b booted PASS (2026-11-29, logs/m5-gpu-g7e1b, --offset; UTC 09:00:14 correct)
Before the hold: submit timeouts 3 = service pauses 3 (3 waits; fence waits 11, timed out 3, last fence 74 written 73), so G7e-1's -208 was the
service's early polls. Accelerator stage 5 status 0; hold 600 s, hangcheck 1199 ticks, 0 hangs/restarts/faults/poisoned, timeouts 0 in the hold;
max 54.8 C. 58 property reads, MetalPluginName asked by 9 processes; one open (backboardd type 1) refused, none served. g7e1 verdict 1, G7d-3 1.
Screen: G7E OK CODE 1, ACCEL R 58 HC 1199. Home press 1 at 135 s.
