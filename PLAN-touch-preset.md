# Touch preset (amethyst-touch=1): plan, 2026-12-05

**Why:** G7f-2d's command line is 995 of 1000 bytes. DVFS (G7f-2g) and Wi-Fi (W0) need arguments of their own.

**What:** one argument, `amethyst-touch=1` (16 bytes), replaces the seven touch-stage arguments (176 bytes with spaces), freeing 160 bytes (995 → 835).

| Argument | Preset value | Parse sites |
|---|---|---|
| amethyst-touch-snapshot | 2 | scripts/log/AmethystTouchSnapshot.cpp:297 |
| amethyst-touch-dma-preflight | 1 | scripts/log/AmethystTouchSnapshot.cpp:139 |
| amethyst-touch-loopback | 1 | scripts/log/AmethystTouchLoopbackStage.cpp:152 |
| amethyst-home-touch-gate | 3 | package/AmethystHomeOnce.cpp:135 |
| amethyst-touch-goodix | 1 | scripts/log/AmethystTouchGoodixStage.cpp:155, 252 |
| amethyst-touch-events | 2 | scripts/log/AmethystTouchEvents.cpp:394 |
| sheng-touch-hid | 1 | UniXNU drivers/ShengHidInput/NativeHidInput.cpp:415 (main repository) |

**Design:**
- **Helper:** `AmethystTouchPreset.h`, a header-only function `amethyst_touch_arg(name, &value)`.
  - An explicit argument always wins, so any single value can still be overridden.
  - Otherwise, when `amethyst-touch=1`, the preset table's value is used.
  - Otherwise the argument is absent, as today.
- **Table:** one static table of the seven (name, value) pairs, with the values above (today's touch5+ stack).
- **Call sites:** the 7 parse sites in this repository switch to the helper.
- **sheng-touch-hid:** lives in UniXNU's HID driver, in the other repository. Recommendation: the same header copied into drivers/ShengHidInput, with a one-line change. The alternative is to keep `sheng-touch-hid=1` explicit, which saves 143 instead of 160 bytes.
- **Log:** one line at the first lookup: `AMETHYST TOUCH: preset 1: snapshot 2 preflight 1 loopback 1 gate 3 goodix 1 events 2 hid 1 (explicit: …)`. It names any argument given explicitly.

**Checks:**
- **Host test:** the helper covers preset only, explicit only, explicit overriding the preset, preset 0 or other values (no effect), unknown names, and every table entry. Mutants: a dropped entry, a changed value, explicit not winning, any non-1 preset accepted.
- **Chain/stage checks:** check-touch-*.py and the stage expects stay unchanged, because the effective values are the same. The stage additionally expects the preset line.
- **Command line:** `unixnu_build.py cmdline` must show the seven arguments gone and the size near 835 bytes.

**Boot (its own small stage, `touchpreset`):**
- G7f-2d's exact image settings, with the seven touch arguments swapped for `amethyst-touch=1`. Nothing else changes.
- **PASS:** the same check as G7f-2d, the preset line, touch working (the owner taps and swipes), 0 resprings.
- **Order:** after G7f-2d boots, so that a G7f-2d regression and a preset regression are never mixed. G7f-2g (DVFS) and W0 build on top.

**Decisions for the owner:**
1. Change sheng-touch-hid in the UniXNU driver too (recommended), or keep it explicit.
2. Explicit arguments override the preset (recommended).
3. The boot order: G7f-2d → touchpreset → G7f-2g (recommended).
