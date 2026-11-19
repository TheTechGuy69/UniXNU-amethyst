# Plan: M5 display (CPU presentation on union-root), 2026-11-19, plan only, nothing built

Sources: two read-only Sonnet surveys (the archives side and the boot side), plus my own checks of `AmethystDisplayProbe.cpp`, the late-probe definitions and `NativeLegacyDisplay.cpp`. Paths: `UX` = ~/unixnu/UniXNU, `DEV` = this repo, `TREE` = UX/out/amethyst/ipados-17.7.11-21H461/amethyst/tree.

## Why SpringBoard fails today
- union2 has no display driver. `CONFIG_XNU_NATIVE_LEGACY_DISPLAY=n` and `CONFIG_XNU_NATIVE_MOBILE_DISPLAY=n` (amethyst_defconfig:15,21), so the probe calls in `bsd_init.c:550-556,1322-1327` are compiled out.
- No `offline-*` display args are set, and the msgbuf has no IOMobileFramebuffer/AppleCLCD lines.
- "Failed to find the main CADisplay" is therefore expected. It is not a regression.

## How the 11-02 run got a CADisplay (CPU presentation)
1. `offline-mobile-graphics-load=1` loads Apple's original `IOMobileGraphicsFamily` kext from the kernelcache (`bsd_init.c:542-565`).
2. `offline-legacy-register=1` and `offline-legacy-phase=4`: `NativeLegacyDisplay`, a subclass of the original `IOMobileFramebufferLegacy`, gets a fake provider `IOPlatformDevice` ("gop-display", under `/arm-io`). The provider is backed by the UEFI GOP framebuffer. The driver runs probe/attach/start and is registered. `isMainDisplay()` comes from boot_args `v_display=1`.
3. IOSurface is loaded and `IOCoreSurfaceRoot` is awaited (5 s). Then backboardd opens the original `IOMobileFramebufferUserClient`. Swaps are validated (plain BGRA only), CPU-copied into the GOP mapping and retired.
4. `offline-legacy-unit-scale=2` publishes `display-scale=2` in `/chosen`. Without a scale, SpringBoard died next in `FBSDisplayMode` with preferredScale=0 (ABORT-AUDIT.md:482-570).
5. Seed keys that turn off framebuffer/IOSurface compression are needed. **seed-skipsetup.packed already has them.**

Framebuffer handoff (verified in the union2 log): `initialize_screen: b=E3940000, w=000004C4, h=00000A98, r=00001310`, i.e. 1220x2712, 32 bpp, 13.2 MB.
- 0xE3940000 is `Display_Reserved` (MemoryMapLib.c:43, 43 MiB, MEM_RES).
- DarwinBoot only claims conventional memory, so XNU never treats this range as RAM.

## Step 1: produce `build/native-legacy-display/libNativeLegacyDisplay.late.a` and `build-report.json`
`build-xnu-4k-baseline.sh:677-692` checks two things:
- `archive_sha256` equals the archive's sha.
- Every entry of `source_sha256` (`{path relative to TREE: sha256}`) exists and matches.

The archive is linked with `-force_load`. No producer exists today.

1. **Source in the tree.** Symlink `TREE/drivers/NativeMobileDisplay` to `DEV/drivers/NativeMobileDisplay`, the tested 11-02 fork based on cf3b429. Do not let the resolver pick upstream `UX/drivers/GopFramebuffer` e47c1b8, which differs.
2. **New `DEV/scripts/build-native-legacy-display.py`.** Restore it from `git show 2aebbd7:scripts/build-native-legacy-display.py` (246 lines) and adapt:
   - **Paths:** `kits/NativePrelink` to `kits/XnuPrelink`, `build/native-prelink` to `build/xnu-prelink`, `kits/amethyst` to `package/`. Use `/usr/bin/llvm-objcopy`, not `brew --prefix llvm`. `xcrun ar` via the shim.
   - **Audit:** drop the call to the deleted `audit-mobile-graphics-default-surface.py`. Keep `audit-mobile-graphics-legacy.py`, which runs against `TREE/build/xnu-prelink/native-owner-mobile-graphics-candidate.macho`. That candidate's family text `2e044ee6…` and original kernelcache `f18b4df8…` match the 21H461 addresses hard-coded in the old script.
   - **Generated `OriginalLegacyFramebufferABI.h`:**
     - The 358-slot table: `IOMobileFramebufferLegacy`, instance 0x18a0, pure slots 211/213/245/246/306/307/337/338/345.
     - **Add slot 301 `getRefreshAttributes(uint64_t*, bool)`.** The fork overrides it (`NativeLegacyDisplay.cpp:204`); the old generator predates that. The prototype comes from the audit's slot 301 symbol.
     - Re-check the owned-entries list. The old one was `[0,1,7,14,84,86,87,141,155,184,188,242,288,290,296]` plus pure; the fork now also owns 301.
   - **Bindings (`original-bindings.S`):**
     - As in 2aebbd7: `C2/D2/gMetaClass`, the `_native_legacy_surface_*` getters, the `_uke_*` names.
     - New: `native_legacy_set_refresh_properties` (original `setDisplayRefreshProperties`) and `native_legacy_vsync_notify` (original vsync sender).
     - These two run only with `sheng-vsync>60` (`NativeLegacyDisplay.cpp:101,196-197`), which we don't set. So either derive their addresses from the audit and check them against the candidate, or, for the first image, bind them to a **panicking stub** that is unreachable without `sheng-vsync`. **Recommended: the stub.** A wrong original address is the worse failure.
   - **Probe:** compile a **display-only copy** of `scripts/log/AmethystDisplayProbe.cpp` (see Risks, point 1). Remove every foreign call from `native_legacy_display_late_probe`, keeping only the IOSurface wait and the display start. ROOT-BRINGUP records that 11-02 compiled exactly this ("peripheral calls omitted"); that file was never committed.
   - **Other objects:** add `BootScanoutOwnership.c`, compiled via the same recipe replay, which supplies the `boot_progress_prepare_scanout`/cancel/pulse/stage hooks. Add `NativeGOPPresenter` (`native_gop_gpu_offer` and friends, inert without `sheng-fb-gpu`).
   - **Late objects:** `llvm-objcopy --remove-section=__DATA,__mod_init_func --globalize-symbol=__GLOBAL__sub_I_NativeLegacyDisplay.cpp`, and the same for the presenter. The probe then calls the static initializers between `preModLoad` and `postModLoad`.
   - **Report:** write `build-report.json` with `archive_sha256`, `source_sha256` for every compiled file (fork .cpp/.h, probe copy, BootScanoutOwnership.c), `generated_abi_sha256`, the candidate and audit hashes, `virtual_entries=358`, the owned entries and the bindings.
   - **Checks:** the script asserts a 358-entry vtable and the exact owned slots, as the old one did.
3. **Register it** as `"build-native-legacy-display.py"` in `board.toml [kernel] archives`, after `build-amethyst-platform-power.py`. That keeps it hash-checked; do not use `CONFIG_XNU_EXTRA_LD_ARCHIVES`.
4. **`libGopFramebuffer.late.a`: do not build it.** Leave `CONFIG_XNU_NATIVE_MOBILE_DISPLAY=n`. It isn't on the 11-02 path, and `native_mobile_display_provider_probe` has no source anywhere.

## Step 2: kernel and image
- **Overlays:** a new `configs/display.overlay` with `CONFIG_XNU_NATIVE_LEGACY_DISPLAY=y`. It goes on top of `union.overlay` and `bootlog.overlay`. `CONFIG_XNU_BUILD_ARCHIVES=y` stays.
- **No new kernel patches.** `offline-component-load-probes`, `offline-legacy-start` and the video-console patches are already in the series. `board-class-registration.patch` is not needed for the display.
- **Boot args** = union2 + the 11-02 display set, one value each:
  `offline-mobile-graphics-load=1 offline-legacy-register=1 offline-legacy-phase=4 offline-legacy-gop=1 offline-legacy-pm=1 offline-legacy-unit-scale=2 offline-legacy-validate=1 offline-legacy-transfer=1 offline-legacy-cpu-present=1`.
  - Keep `-textconsole`. It doesn't block the probe (ROOT-BRINGUP.md:468-480), and the console gives way at the first scanout.
  - Keep all union2 debug args: `sheng-log=1 msgbuf=1048576 sheng-crash-export=10 amethyst-exit-reason=1 amethyst-corpses=30 amethyst-exc-log=1`.
  - Add `sheng-gpu-power=0` as a belt-and-braces guard, even though the display-only probe won't call it (see Risks, point 1).
  - Never set `amethyst-panel`, `sheng-fb-gpu`, `sheng-vsync`, `sheng-dpu` or `amethyst-touch-*`.
- **Seed:** unchanged (`seed-skipsetup.packed`: Setup done, compression keys off, watchdog override).
- **Image name:** `boot-m4-display1.img`.
- **Verification:**
  - As before: config diff, args diff, seed/trust cache/ADT/shim identical, write-path functions equal, `drivers/` unchanged.
  - New: the late archive's report hashes, `nm -u` on the linked kernel is empty for the display objects, the vtable count is 358, and `native_legacy_display_late_probe` contains no `sheng_*`/`native_touch`/`native_hid` calls (disassembly check).

## Expected first result
- **Best case:**
  - The text console stops at the first scanout.
  - Within a minute or two of SpringBoard starting, the lock or home screen appears in white. Swaps are slow: 1.7-2.5 s at first, about 100 ms later.
  - The msgbuf shows the probe stages, the `mfb clients` counters for backboardd, and no `FBSDisplayMonitor` BRK.
  - The skip-setup seed should take it past "Press home to upgrade", which is the Setup page. That needs touch.
  - No input yet: no touch, no Home. This is milestone M6.
- **Likely alternative failures** (all logged; nothing persistent):
  - A `FBSDisplayMode` scale BRK means the unit-scale publication didn't happen.
  - `native_legacy_backend_guard` panics on an unqualified original-family call. Slot 345 is guarded, and "last-client cleanup may still panic".
  - `validateSwap` refusals (compressed surfaces) show as failed swaps and a black or partial screen.
  - The start aborts if the nub mapping doesn't equal PE_state.video.
  - The new SpringBoard exception lines will name any next trap.

## Risks
1. **Ungated hardware in the committed probe (fix before building).** `native_legacy_display_late_probe` (AmethystDisplayProbe.cpp:507-519) calls 12 probes unconditionally.
   - `sheng_gpu_power_probe` (GpuPowerProbe.cpp:1873) **defaults to mode 19, which powers up the GPU**, unless `sheng-gpu-power=0`. The board docs also note that higher modes write 32 MiB at 0xE6440000, the start of DXE_Heap1.
   - `sheng_cpufreq_probe` reads `sheng-cpufreq` (default 0).
   - wifi, adsp, battery, audio, buttons, backlight, dpu, touch and HID have **no source in this repo**. They would be unresolved, or need stand-ins of unknown behaviour.
   - Mitigation: the display-only probe copy removes all of them, `sheng-gpu-power=0` is set anyway, and a disassembly check confirms they're gone.
2. **Display hardware writes:** only the CPU-mapped GOP framebuffer, mapped with `kIOMapInhibitCache`.
   - Other effects: `/chosen` display-scale/rotation, an IOKit PM tree that is logical only ("no physical panel power switch"), and registry entries.
   - No MDSS, DSI, DPU, GPU or backlight writes on this path. The panel/DCS code (`AmethystPanel.cpp`, modes 2-4 write display-off, sleep-in and brightness commands) and the backlight are reachable only via `amethyst-panel`, which stays unset.
3. **ABI risk:** the vtable layout and bindings are hard-coded addresses for kernelcache `f18b4df8…`. The audit asserts them against the candidate, and the old script's checks (358 entries, owned slots) must pass. Stub the vsync and refresh bindings instead of guessing.
4. **Kernel panics, not damage:** backend guards panic deliberately on unknown calls. That's a reboot to recovery, as with every boot so far.
5. **Ordering with the boot logger:** ROOT-BRINGUP ~743-935 records hangs and faults when display and log start were reordered by hand. We keep the stock `bsd_init` order (late probe after IOBSD) and don't reorder.
6. **Write bounds unchanged:** the log window and crash export are the only UFS writes, and the display adds none. Verified per build by the write-path comparison.
7. **Effort and uncertainty:**
   - Restoring and adapting the generator, plus the slot 301 header change, is the bulk of the work.
   - The exact Sheng generator (UniXNU-sheng `build-gop-legacy-display.py`) isn't available locally, so slot 301 handling is mine to derive and check.
   - Whether the committed fork matches what 11-02 linked isn't proven. WORKING-BOOT.md says 11-02 isn't reproducible from a clean checkout.

## Order of work (when approved)
1. Write the generator and the display-only probe; host-run it to produce the archive and report.
2. Write the overlay, add the archives entry and the args, and build `boot-m4-display1.img`.
3. Verify and report. No phone commands.

Subagents used for this plan: 2 (Sonnet, read-only): the archive build survey and the boot/runtime survey.
