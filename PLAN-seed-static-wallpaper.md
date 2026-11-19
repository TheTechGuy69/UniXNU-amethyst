# Plan: seed variant for a quieter lock screen (static wallpaper / poster off), 2026-11-19, plan only, nothing built

## Why
- **Slow frames:** in display2 every frame copy took ~1.75-1.9 s. The display copies only the 64-byte blocks that changed since the last frame, so almost the whole screen was redrawn each frame. display1 (same kernel display path) fell to 136 ms per frame after about frame 20.
- **Poster crashes:** display2 had **CollectionsPoster** crash-looping (7 corpses from 348 s) with 7 launchd `extension check-in timeout` exits. display1 had 2 and 6.
- **Wallpaper:** iPadOS 17's default lock-screen wallpaper is a *poster* from the Collections poster extension (PosterBoard hosts it). Its renderer crashing and restarting is a likely source of full-screen redraws.
- **Stall:** in both runs the stall ends when WidgetRenderer_Default starts. Fewer poster/widget pieces may also shorten it, but that is not proven.

## What the seed edit can touch (same mechanism as `scripts/log/skip-setup-seed.py`)
The seed is the RAM-only Data volume (`seed-skipsetup.packed`, UUID 518CF83A-…, `ram_only: true`). The macOS runner edits it via `hdiutil` with ownership honored and symlinks refused. The input is never changed, and the volume UUID is checked. Two kinds of edit exist:
- preference plists under `/private/var/mobile/Library/Preferences` (and root's);
- `/private/var/db/com.apple.xpc.launchd/disabled.plist` (launchd job overrides).

## Options, lowest risk first
1. **Reduce Motion (+ Reduce Transparency)**, preference only.
   - Domain `com.apple.Accessibility`: `ReduceMotionEnabled = true`, `EnhancedBackgroundContrastEnabled = true`.
   - This turns off parallax, wallpaper motion and blur, which are full-screen effects on a CPU-copied display.
   - The key names come from general iOS knowledge. **Verify before building:** both strings must appear in the 21H461 dyld cache (Accessibility/AccessibilityUtilities, `strings`) under that domain. If not, STOP.
2. **Fix the fitcored disable.** It is noise rather than wallpaper, but it is cheap.
   - `com.apple.fitcored` is already in `DISABLED_JOBS`, but it is the wrong label (WORKING-BOOT.md: fitcored still crashes every 10 s; display2: 11 .ips files).
   - Read the real label from the root image's `/System/Library/LaunchDaemons/*fitcore*.plist` (7z listing of the OS DMG) and add it to `disabled.plist`.
3. **Static wallpaper instead of the Collections poster.**
   - The poster is not a launchd job. CollectionsPoster is an ExtensionKit extension started on demand, which is why launchd reports `extension check-in timeout`. `disabled.plist` cannot turn it off, and disabling `com.apple.PosterBoard` itself risks a lock screen with nothing to draw.
   - Choosing a different (static, solid-colour or photo) poster means writing PosterBoard's configuration store under `/private/var/mobile/Library/Application Support/PosterBoard/` (or the matching container). Its format is undocumented, so this needs a separate read-only survey of the seed's current PosterBoard data first. **Not proposed for the first variant.**
4. **Not chosen:** disabling WidgetRenderer. The stall evidence says the lock screen *waits* for it, so turning it off could make the stall permanent.

**Recommended first variant:** options 1 + 2, as `seed-quietlock.packed`, built from `seed-skipsetup.packed`.

## Verification (before boot)
- Built only on the macOS runner by a new `scripts/log/quiet-lock-seed.py` (same structure and `--check` self-test as `skip-setup-seed.py`). The input seed and all older seeds are kept.
- **Manifest** (`seed-quietlock.packed.json`): input = `seed-skipsetup.packed` sha256 `33c07b3f…`. The only new preference keys are `com.apple.Accessibility: ReduceMotionEnabled, EnhancedBackgroundContrastEnabled`; the only new disabled label is the verified fitcored one. The volume UUID is unchanged, `ram_only: true`.
- **Host:** unpack old and new seeds and diff file lists and plists. Only those two plists change.
- **Image:** display3's kernel, ADT and trust cache are byte-identical; only `scratch-data.img` differs. Payload size and write bounds are unchanged, verified as usual.
- **On hardware:**
  - frame copy times back to ~136 ms after the first frames;
  - fewer CollectionsPoster corpses and check-in timeouts;
  - stall length compared with display1/display2;
  - fitcored .ips count drops to 0.

## Known, for later (not part of this plan)
- **Epoch date:** the lock screen most likely shows **Wednesday 31 December 1969** (crash files are named 1969-12-31-16xxxx; the clock starts at the epoch, minus the time-zone offset). This is the RTC task, deferred: it needs a time source (PMIC RTC read or a boot-time value passed by the loader), and it will be planned separately.

Subagents: 0 for this plan.
