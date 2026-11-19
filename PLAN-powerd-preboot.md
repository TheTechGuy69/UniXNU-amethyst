# Plan: powerd and Preboot / OS cryptex (2026-11-19, plan only, nothing implemented)

Source: read-only research (a Sonnet subagent) plus my spot checks against the m4-log2 boot log
(`~/unixnu/logs/m4-log/untagged-24f07121/`, msgbuf from t=64 s on, because only 128 KiB was kept) and the patched xnu tree.
"Verified" below means I checked it myself. Everything else is the subagent's reading, or general iOS knowledge (marked).

## What the m4-log2 log shows (verified)
- 21 "Too many corpses" lines. Crashed processes (count): accountsd 5, contextstored 4, SpringBoard 3, powerd 2, routined 2,
  sharingd 2, imagent 2, coreduetd 1.
- The log has no crash reason for any of them. powerd reaches IOPMrootDomain ("PMRD: power event 4", setAggressiveness burst), then dies.
- 58 sandbox denials of `file-read-metadata /private/preboot/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64`, across many daemons.
- `DT_get_fstab_entries ... /filesystems/fstab` fails twice. BindFS fails on `/private/preboot/<boot-manifest-hash>/usr/standalone/firmware`
  and on `/private/var/hardware/FactoryData/System/Library/Caches/com.apple.factorydata` (error 2).

## Step 0: get the crash reasons first (log3, built this session)
boot-m4-log3 exports the CrashReporter .ips files every 10 s (`sheng-crash-export=10`) and keeps the full 1 MiB msgbuf.
Its .ips files give the exception type, the termination reason and the faulting frames for each crash-looper.
**Do not pick a fix below until log3 has run.** One shared cause (dyld cache / sandbox, or a missing dylib) is more likely than
eight separate daemon problems. If ReportCrash itself gets no corpse ("Too many corpses"), only the first 5 reports per process are written. That is enough.

## (a) powerd
**In the repo:**
- No battery, power-source or AppleSMC stand-in exists.
- `scripts/build-amethyst-platform-power.py` builds `package/ShengPlatformPower.cpp`. Despite the name, that is only the ApplePMGR ABI bridge for AMFI, and its real PMGR calls panic "unimplemented".
- `scripts/log/AmethystSmc.c` is the Qualcomm SCM call for the GPU zap load. It is not AppleSMC and it is not linked into Route A.
- No `AmethystPlatformPower` exists anywhere.
- IOPMrootDomain exists (PMRD lines).
- Sheng's battery driver (`ShengBattery.cpp`, upstream UniXNU-sheng, publishes IOPMPowerSource with `sheng-adsp=2`) needs a Qualcomm ADSP/GLINK battmgr transport. Amethyst has none, and that driver is not checked out locally.

**Standard iOS (general knowledge, unverified here):** powerd is IOPMrootDomain's userland partner. It reads IOPMPowerSource services and rootDomain properties ("Supported Features", sleep policy), and talks to IOHID/IOReport. A missing battery is normally tolerated (powerd runs on battery-less devices), so "no IOPMPowerSource" is not yet a proven cause.

**Plan:**
1. Read powerd's .ips from log3 (exception, `termination.reason`, crashing thread frames).
2. Branch on the result:
   - **dyld / missing library / sandbox:** fix that through the Preboot work in (b). No power work is needed.
   - **An IOKit service lookup it asserts on (IOPMPowerSource, AppleSmartBattery, AppleSMC keys):** write a minimal kernel stand-in, `AmethystPowerSource`. It is an IOPMPowerSource with ExternalConnected=Yes, BatteryInstalled=No, IsCharging=No, and fixed design/current capacity. It is published from the board archive and gated by a boot arg (e.g. `amethyst-power=1`, default off). It must not touch the PMIC; reading the real gauge over SPMI is a later, separate step.
   - **Neither, and powerd is not on SpringBoard's critical path:** disable `com.apple.powerd` in the Data seed's disabled.plist, as `scripts/log/disable-watchdog-seed.py` does for watchdogd. Use this only as a diagnostic, because SpringBoard and backboardd talk to powerd.
3. Rebuild with the same link script. Host-verify, then boot.

## (b) Preboot / OS cryptex / dyld cache
**In the repo (verified where noted):**
- The root image has two APFS volumes, both read-only:
  - OS: UUID 04769D26-..., the IPSW 044-76040-038.dmg.
  - SystemOS (Cryptex1,SystemOS): UUID 8846FE78-..., the IPSW 044-76034-038.dmg.
- There is no Preboot volume. Data is the RAM seed (OwnerData).
- `UniXNU/patches/xnu/offline-owner-systemos-mount.patch` (arm64 series line 41) mounts SystemOS read-only at `/private/preboot` and puts `DYLD_SHARED_CACHE_DIR=/private/preboot/System/Library/Caches/com.apple.dyld` into launchd's environment.
- `offline-owner-cache-carrier.patch` (series line 38) lets the shared region accept the cache from that mount. This is hardware-proven (routea-launchd-ok).
- `offline-owner-boot-manifest.patch` publishes a kernel-computed `boot-manifest-hash` on /chosen. It is the 648DE8B2... hash in the log. Nothing creates `/private/preboot/<hash>/`.
- `zzyb-native-cryptex-os-view.patch` (series line 55) is compiled in (`kern_exec.c:7515`). It bindfs-unions `/private/var/ngpu/preboot` over `/private/preboot` and binds `/System`/`/usr` at `/private/preboot/Cryptexes/OS/{System,usr}`.
  - It runs only from `native_gpu_addon_prepare` (kern_exec.c:7670), which returns unless `sheng-gpu-addon=1` (kern_exec.c:7647).
  - That arg is not in the M4 boot args, so `[cryptex os] stage=0 status=-1` means "never ran" (verified).
- The ADT generator (`UniXNU/scripts/unixnu/devicetree.py` ~293-398) emits no `/filesystems` node. Nothing anywhere generates `/filesystems/fstab`.

**Standard iOS (general knowledge, unverified here):**
- Preboot is an APFS role-Preboot volume at `/private/preboot`. It holds `<boot-manifest-hash>/` (usr/standalone/firmware, boot objects) and `Cryptexes/OS` (the mounted OS cryptex).
- Root's `/System/Cryptexes/OS` points there.
- iBoot provides `boot-manifest-hash` and `/filesystems/fstab`, which launchd's mount phases read.
- Sandbox profiles allow the dyld cache under the cryptex path, not under `/private/preboot/System/...`.

**Gaps:**
1. The dyld cache path is non-standard. Sandbox profiles deny it (58 denials), and the denial may break sandboxed daemons at launch.
2. `/System/Cryptexes/OS` dangles, because the cryptex view never runs. ROOT-BRINGUP.md:224 records SpringBoard and others failing on `/usr/lib/libobjc-trampolines.dylib`, which lives in the OS cryptex on iOS 17.
3. There is no `/private/preboot/<hash>/usr/standalone/firmware`, so the BindFS firmware mount fails.
4. FactoryData is missing from the Data seed.
5. There is no `/filesystems/fstab` in the ADT.

**Plan (in order, smallest and reversible first):**
1. **Cryptex view without the GPU add-on.** Call `native_cryptex_os_view` behind its own boot arg (e.g. `sheng-cryptex-view=1`) at the same point, independent of `sheng-gpu-addon`.
   - It needs `/private/var/ngpu/preboot/Cryptexes/OS/{System,usr}` in the Data seed (a seed-script addition, like skip-setup-seed.py).
   - Success shows as `[cryptex os] status=0` and `/System/Cryptexes/OS/...` resolving.
   - This should fix libobjc-trampolines-type failures and may fix the sandbox cache denial, provided dyld then finds the cache under `/System/Cryptexes/OS/System/Library/Caches/com.apple.dyld`.
2. **Cache path.** If the denials remain:
   - either point `DYLD_SHARED_CACHE_DIR` at the cryptex-view path `/private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld`, and extend the carrier patch's parent-directory check to accept it (it currently requires exactly `/private/preboot/System/Library/Caches/com.apple.dyld`);
   - or confirm in the sandbox profile which path is allowed.
   - Keep the hardware-proven carrier logic and its UUID checks unchanged.
3. **Preboot hash directory.** In the same Data-seed preboot overlay, create `<boot-manifest-hash>/usr/standalone/firmware` (empty, or with the files the BindFS consumers expect).
   - The hash is deterministic for a given root and cache manifest, so the seed script can compute it, or read it from the log.
   - This removes the BindFS error. Add `hardware/FactoryData/System/Library/Caches/com.apple.factorydata` to the seed the same way.
4. **`/filesystems/fstab`.** Only if log3 or later logs show that a launchd mount phase or a daemon actually fails because of it. This needs new `devicetree.py` support for a `filesystems/fstab` node; check entry names against a real iPad ADT dump first.
5. **Real Preboot volume (not planned).** An APFS Preboot volume in the unixnu root image is a larger change: image layout, VerifiedRoot manifest, the partition write. Consider it only if the Data-seed overlay approach hits a wall.

Each step is one boot arg or seed change, built with `scripts/log/link-log-routea.sh` and verified from the next log. No step writes outside the existing log window.
