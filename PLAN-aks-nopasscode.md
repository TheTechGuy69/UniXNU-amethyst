# Plan: no passcode + unlocked since boot (display2), 2026-11-19, plan only, nothing built

## What display1 shows and why
- **On screen:** SpringBoard's lock screen, "iPad requires your passcode after restarting" (before first unlock).
- **Cause:** display1 has **no AppleKeyStore service at all**.
  - The stand-in `UniXNU/drivers/AppleKeyStoreState/NativeKeyStoreEvents.cpp` is compiled every build (`component:AppleKeyStoreState`, `build/apple-key-store-state/libAppleKeyStoreState.a`), but `build-xnu-4k-baseline.sh` never links that archive.
  - Neither union2 nor display1 has an `AppleKeyStore` class or any `native_aks_*` symbol (`llvm-nm`).
  - On 11-02 and in V47, the stand-in reached the kernel only through the old display generator. That generator also bundled `NativeKeyStoreEvents.late.o` and `scripts/log/KeyStoreProbe.cpp`, which display1 deliberately left out.
  - So `sheng-aks=1` has been a no-op in every Route A image. HANDOFF §15.2's "already linked" is wrong for this pipeline.
  - libaks/MobileKeyBag then cannot open AppleKeyStore (e00002bc, as recorded in KeyStoreProbe.cpp's T28 note), and SpringBoard treats the device as locked before first unlock.

## How lock state is reported (stand-in, when present)
`NativeKeyStoreEvents.cpp` (an `AppleKeyStore` IOService plus user client) answers libaks:
- selector 7 `aks_get_lock_state`: scalar `4` = bit 2, **unlocked since boot**, always.
- selectors 17/35 `aks_get_(extended_)device_state`: DER `{ss=4, sls=<lock state>, sb, sfa, sgs, sas, sgpe, srcd, sms, bh = 0}`. `sls` comes from `native_aks_lock_state()`: 0 unlocked, 3 = MobileKeyBag "no passcode".
- selector 14 `aks_get_system`: handle 0, so keybagd needs no systembag.kb.
- selectors 0/4/5/9/12/13/26/27/55/101/102: succeed with no outputs. Anything else fails, as a missing AppleKeyStore does.
- It supplies no keys and protects nothing.
- `KeyStoreProbe.cpp` provides `native_aks_state_enabled` (`sheng-aks`, default 1), `native_aks_lock_state` (`sheng-aks-sls`, default 0) and the counters. It publishes the service on IOResources.

**Hardware precedent:** V47 (2026-11-07, WORKING-BOOT.md:383-388) used `sheng-aks=1` with `sls=0`. Result: AKS opens=111, calls=4042, and the lock screen passed (Preferences launched). V47 had touch, and the lock screen "dismisses on swipe".

**Seed:** `seed-skipsetup.packed.json` lists no passcode, keybag or lock-screen preference; only SpringBoard dim/idle/watchdog and Setup keys are set. Nothing in the seed claims a passcode. The BFU message comes from the missing keystore, not the seed.

## Smallest change (behind `sheng-aks-nopasscode=1`)
1. **Link the existing stand-in into the display archive.** `build-native-legacy-display.py` adds a late copy of the already-built `build/apple-key-store-state/NativeKeyStoreEvents.o` (`llvm-objcopy` removes `__mod_init_func` and globalizes `__GLOBAL__sub_I_NativeKeyStoreEvents.cpp`), plus a new small `package/AmethystKeyStoreState.cpp`. Its sources go into `source_sha256`.
2. **`package/AmethystKeyStoreState.cpp`** is `KeyStoreProbe.cpp`'s `native_keyevents_probe` half, reduced:
   - It publishes the service only with `sheng-aks-nopasscode=1`.
   - It registers the class with `OSMetaClass::preModLoad`/`postModLoad`, as the display probe does, because `OSKextRegisterBoardClasses` comes from a patch that is not in our series.
   - `native_aks_lock_state()` returns 3 (no passcode). `sheng-aks-sls=<n>` can still override it; 0 is the V47-proven value.
   - It keeps the opens/calls/per-selector counters as plain globals, and the msgbuf gets one line per first use of each selector.
   - **No** `offline-keystore` path (that path would load the original AppleSEPKeyStore kext). **No** `boot_progress_ext` rows.
3. **Call site:** one gated call at the top of `native_legacy_display_late_probe`, which runs after IOBSD publishes and before launchd, the same point V47 used.
   - This is software only: an IOService on IOResources, with no MMIO, no device memory and no hardware access.
   - The (a) check is updated to allow exactly this one call, and only to the new symbol.
4. **Boot args:** display1's plus `sheng-aks-nopasscode=1`. `sheng-aks=1` stays; it already selects the stand-in's answers.
5. **Image:** `boot-m4-display2.img`.
6. **Verification:** the display1 checks (a)-(d), plus:
   - `AppleKeyStore`/`AppleKeyStoreUserClient` present;
   - the late probe's only new call is the AKS publish;
   - the stand-in calls no IO, physical-memory or kext-load function.

## Expected result and the honest limit
- **Expected:** the BFU message goes away, and the lock screen shows as unlocked with no passcode ("swipe up / press Home to open").
- **Limit:** reaching the **home screen** may still need one swipe or Home press. V47 dismissed it with a swipe. display2 has no touch and no Home button: the `amethyst-buttons`/`amethyst-home-once` path needs the board-class registration patch and the SPMI button code. That is the next step if the lock screen stays.
- **Risk:** low. The stand-in is the same code V47 ran. The only new piece is the registration method, which is the display probe's pattern.

## display1 log (`~/unixnu/logs/m4-display1/untagged-255dc3cf`, 409 s slots, 0 write errors)
- **Display:** backboardd (pid 53) is the only framebuffer client: 2454 calls, 620 failing, nearly all selector 6 with `0x8000000x` args returning e00002d5 (unsupported queries). The display state reads 0x4c4 x 0xa98. There were 1210 scanout prepares and 0 failures.
- **Frames:** 605 swaps, the first at 117.7 s.
  - W1-19: about 2.2 s per copy and 2.3 s apart.
  - A 120 s stall between W5 (128 s) and W6 (248 s), the same stall as the 11-04 note.
  - From about W20 on: copies of **136 ms** (max 162) every **~150 ms**, with a ~400 ms gap once a second, which is likely the clock tick. That is about 5-6 frames/s.
- **Crashers:** SpringBoard **0** (no FBSDisplayMonitor BRK). Corpses: fitcored 6 (the Swift `_assertionFailure`, brk #1, unslid 0x1812e12f0, as before). The poster extensions CollectionsPoster, UnityPosterExtension and HelloPosterExtension get 1 corpse each, plus launchd's 6 x `extension check-in timeout` (namespace 7, code 3). lsd and logd each had 1 EXC_RESOURCE corpse. No dyld or OBJC exits.
- **Lock state:** the kernel msgbuf has **no** userspace lock-state lines (SpringBoard and keybagd log to os_log, not the msgbuf). The only keybag lines are keybagd starting and launchd's `keybag` boot task. There are no AppleKeyStore, MKB or aks lines and no e00002bc.

## Not done
Nothing built. No phone commands.
