# Plan: G8, GPU presenter (hand-off), 120 Hz vsync, DSI brightness. 2026-12-03. PROPOSED, nothing built

Planning only: no build, no image, no chain run, no phone command. Entry condition: **G7f-2 PASS** (all clients served for 600 s, 0 stuck
jobs, a survived respawn; PLAN-gpu-G7f.md 12-13). G7f-1c (stuck-job recovery, restart hook) is assumed in, because G8 makes every frame
depend on the GPU.

Subagents: 2 Sonnet, read-only research in their own worktrees (`~/unixnu/.scratch/g8-wt/a-presenter` = this repo at 10a66a7,
`b-wpss` = asteroids bbf26b0): A the upstream presenter code, B the asteroids WPSS code (for PLAN-wifi.md). Facts marked (checked) I
confirmed myself.

## 1. How upstream did it on this phone (V45-V60, iPadOS 17.7.11, scripts/log/WORKING-BOOT.md 330-458)
The V-series ran on the same OS (21H461) as we do; its display was the older NativeLegacyDisplay fork that is now our
drivers/NativeMobileDisplay, with the presenter linked through scripts/log/AmethystDisplayProbe.cpp.

| Boot | What changed | Result |
|---|---|---|
| V50 | GPU compositing, CPU copy to the GOP framebuffer | picture right, GPU frames 10 ms, every swap ~170 ms offer-to-done: 5-6 fps |
| V51 | `sheng-fb-gpu=1 sheng-vsync=120`: hand-off presenter | smooth (offer 0-7 ms, done 6-50 ms) but text garbled, GPU hung (fence 611, 3 kicks failed). Cause: add-on built at the wrong pin |
| V52 | add-on rebuilt (UniXNU bd4766ae, Adreno 38227e7) | correct text and icons, swaps every ~15 ms, offer 0-3 ms, **done 10-11 ms**, 24 stalls all kicked, 326 s |
| V56-V58 | deferred BO free (26c1da7's line) | V56 SMMU translation fault and a permanent hang (no restart hook); V58 0 faults in 429 s |
| V59/V60 | `amethyst-panel=3`: DSI0 DCS brightness service | brightness slider works (V60, owner) |

**Mechanism (agent A, file:line in drivers/NativeMobileDisplay and UniXNU/drivers/GopFramebuffer):**
- **Swap.** On a validated swap, NativeLegacyDisplay offers the frame (`native_legacy_gpu_offer` → `NativeGOPPresenter::offer`) instead of copying it.
  - The offer is accepted only if a privileged client is alive and waiting and no other offer is pending.
  - If it is refused, the frame takes the CPU copy (`gpuBypass`).
- **Client.** The client is the Metal plugin's `gpuscanout::Client::serveOne`, inside backboardd (inference: it lives in the plugin's `bridgephase::serveScanout`).
  1. WAIT_SWAP (hand-off method 2): the kernel maps the surface pages into the client (`createMappingInTask`).
  2. A Metal blit, or the `scanout_convert` compute kernel, runs from the surface buffer into the scanout buffer, then `waitUntilCompleted`.
  3. COMPLETE_SWAP (method 3) returns status 0 or an error.
  4. In the kernel, `native_legacy_gpu_complete` then `finishGpuSwap` retires the swap.
  - If the client dies, `abandonSwap` completes the swap with Aborted.
- **Scanout buffer.** It is the GOP framebuffer's own memory descriptor (`native_gop_handoff_memory`), handed to the client as client memory type 0x5343, inhibit-cache.
  - The GPU therefore writes the framebuffer's physical pages through the GPU SMMU context of the client's VM.
  - The CPU writes no pixels, and no MDP/DPU/DSI register is touched on this path.
- **Tunnel.** The client reaches the presenter through the Adreno user client:
  - open type 0x4148 is a hand-off-only connection that takes no GPU slot;
  - methods 0x7000-0x7003 are forwarded to `native_gop_handoff_call`.
  - This is because the original sandbox profiles admit the Adreno class but not the presenter's service.
- **Vsync.** It is a software `IOTimerEventSource` at `sheng-vsync` Hz on the family's work loop.
  - Each tick calls `native_legacy_vsync_notify`, the **original** IOMobileFramebufferLegacy vsync sender (a type-5 message to the selector-72 clients). The tick re-arms while the client queue at +5592 is non-empty.
  - `native_legacy_set_refresh_properties` (the original `setDisplayRefreshProperties`) plus the slot-301 `getRefreshAttributes` override tell the render server the panel's range.
  - There is no panel TE line and no DSI interrupt, so the timer is not locked to the panel's scan: tearing is possible.
- **Brightness** (`AmethystPanel.cpp` + `AmethystBacklight.cpp`, `amethyst-panel=3`).
  - An AppleARMBacklight stand-in (vtable copy, `backlight-control`, `IODisplayParameters` brightness 0-4095) receives CoreBrightness's `brightness` and `FadePeriod`.
  - It fades in 16 ms steps.
  - It sends DCS long write `51 hi lo` (8..4095) through DSI0 at 0x0ae94000: the TPG command FIFO, triggered in the vertical front porch, with DMA-done polled for at most 50 ms. There is no DMA buffer and no SMMU.
  - Level 0 sends display-off and sleep-in (DCS 28, 10); the next non-zero level sends 11 and 29.

## 2. Our port today (Route A display-only archive)
- `package/AmethystDisplayOnlyProbe.cpp:338-341`: `native_legacy_gpu_offer` returns false, so every frame is the CPU copy.
  - That copy is write-combined since display6: 17-20 ms per frame, against V50's ~170 ms.
- The presenter (`NativeGOPPresenter.cpp`) is **not linked** (build-native-legacy-display.py header: "no GOP presenter").
- `scripts/log/AmethystGpuPublish.cpp:33-34`: weak `native_gop_handoff_call` returns Unsupported and `native_gop_handoff_memory` returns null. So the driver's tunnel is present but refuses.
- Vsync and refresh: both hooks are **panicking stubs** (`AmethystDisplayOnlyProbe.cpp:654-662`). build-native-legacy-display.py:294 requires that they stay unbound.
  - Without `sheng-vsync` the render server paces at 1/60 s (slot 301, NativeLegacyDisplay.cpp:213-215).
- AmethystPanel/AmethystBacklight are not in our touch archive (build-touch.py:10), and `amethyst-panel` is never set (PLAN-m5-display.md:56,85).

What already fits (checked):
- **Add-on.** Ours (`asteroids-metal.addon` 2d9c3790, UniXNU bd4766ae = V52's pin, Adreno 26c1da7) contains `gpuscanout::Client::serveOne`, `gpupresent::Presenter::present` and the `scanout_convert` shader.
  - So G8 needs **no new add-on and no trust-cache change**: the owner bundle 9f3e6ef7 stays.
- **Driver.** NativeAdreno 26c1da7 (`.scratch/gpu-src/NativeAdreno-26c1da7/NativeAdrenoPublish.cpp:43-65, 428, 566, 717`) has the 0x4148 / 0x5343 / 0x7000 tunnel.
- **Wire.** Our NativeGOPWire.h (NGPSwap 48 bytes, NGPComplete 16, NGPWait 8) is the header V51/V52 ran against this plugin pin.
  - bd4766ae is not on this host, so it cannot be diffed directly; G8a checks the structure sizes in the plugin's disassembly.
- **GPU writes to the GOP framebuffer.** The GPU has already written the GOP framebuffer pages here (G6c/G6d drew into the console framebuffer through the GPU SMMU), so that write path is proven on this hardware. New in G8: the pages are mapped into a user VM.

## 3. What G8 has to add
1. **Link the presenter** into the display archive.
   - Add NativeGOPPresenter.o, with `__mod_init_func` removed and the initializer globalized as for NativeLegacyDisplay (PLAN-m5-display.md:42). The probe calls it in the class window.
   - Port the glue from AmethystDisplayProbe.cpp:20,26,255-259,559-584 into AmethystDisplayOnlyProbe.cpp: `native_gop_presenter_create`, `set_source`, the real `native_legacy_gpu_offer`, and the resource-service attach.
   - Remove the weak hand-off stubs only in the G8 archive, so the real `native_gop_handoff_call` / `_memory` bind.
   - Everything is gated on `sheng-fb-gpu=1`. Absent means the archive behaves byte-for-byte as today, proven by a kernel function diff.
2. **Accelerator forwarding.** The G7f-2 accelerator must pass open type 0x4148 and methods 0x7000-0x7003 for the hand-off client.
   - Only for the process that holds the display grant (backboardd, exact name), refused for every other opener.
   - Counted in the 60 s rows.
3. **Fallback.** On a refused offer, a failed or aborted completion, or a wait timeout, the frame takes the CPU copy.
   - After N failures the presenter is switched off for the boot (decision 3) and every frame is CPU-copied, so the screen never freezes on a GPU fault.
   - The G7f-1c restart hook retires the guilty fence, and `abandonSwap` returns the held swap.
4. **Vsync and refresh bindings (G8c only).**
   - Bind `_native_legacy_vsync_notify` and `_native_legacy_set_refresh_properties` to their original addresses in our kernelcache (f18b4df8). Replace the stubs and drop the build script's line-294 rule for the G8c stage only.
   - Candidate addresses: the uke port (same OS profile 21H461) bound 0xfffffff005796720 / 0xfffffff00579ebb8 "after checking the original bytes" (UniXNU/docs/.vitepress/device-records/uke.toml:27).
   - We bind only if our own kernelcache has the same bytes and the same call graph at those addresses. A wrong address is a panic or worse; that is why PLAN-m5-display.md chose stubs.
5. **Brightness (G8d).**
   - Add AmethystPanel.cpp and AmethystBacklight.cpp to the touch archive, started from the late probe as in V59/V60.
   - New hardware writes for Route A: DSI0 registers 0x004 / 0x03c / 0x04c / 0x084 / 0x090 / 0x100 / 0x104 / 0x110 / 0x15c / 0x17c / 0x1ec (agent A's list; to re-check line by line before the build), plus the DCS payload.
6. **Logging.** Every 60 s, a `[g8]` row:
   - offers, completions, failures, abandoned, CPU fallbacks;
   - `native_gop_wait_stats`;
   - swap offer→done p50/p95/max (ms);
   - swap interval p50;
   - vsync sent, arms, idle, late;
   - presenter state (on, off-after-N);
   - brightness requests and DCS writes with their DMA-done timeouts;
   - the G7f rows (jobs, stalls, faults, temperatures).
7. **stages.toml** expect/forbid lines for each stage, from its report, never weakened.

## 4. Stages (one change per boot; logged image; --offset; 600 s pass boots; own approval each)
| Stage | Content | PASS |
|---|---|---|
| **G8a** host only | 3.1-3.3 linked behind `sheng-fb-gpu`; host tests: presenter state machine with a fake client (offer, complete, abort, timeout, death, N-failure switch-off, double offer refused), wire sizes vs the plugin disassembly, binding verification of 3.4 (report only, nothing bound); chain rows for every new gate; build --no-cache | host tests PASS; with `sheng-fb-gpu` absent the kernel function diff vs G7f-2 shows only the new (unreached) objects; with it present, every new path reached in the chain |
| **G8b** presenter, 60 Hz | G7f-2 + `sheng-fb-gpu=1`. Vsync stays 60 (no bindings), brightness untouched | offers >= 1000, completions = offers - abandoned, gpu failures 0, swap done p50 <= 15 ms (V52 10-11), CPU fallbacks logged (0 expected), 0 stuck jobs or every one recovered, 0 SMMU faults, owner: picture correct (no garbled text, V51 lesson), UI moves smoothly, backboardd respawn (if any) re-attaches the client or falls back to CPU, max temperature logged |
| **G8c** 120 Hz | G8b + the two original bindings + `sheng-vsync=120` | vsync sent ~120/s while clients are queued, idle stops when not, refresh properties reported once, swap interval p50 logged, G8b's numbers held, 0 panics |
| **G8d** brightness | G8c + AmethystPanel/AmethystBacklight, `amethyst-panel=3` per decision 5 | slider changes brightness (owner), every DCS write DMA-done (0 timeouts), level min 8 held, the [g8] rows unchanged |

## 5. Honest expectations
- The big jump upstream (5-6 fps → smooth) came from replacing a ~170 ms CPU copy. **Ours is already 17-20 ms**, so G8b's visible gain is smaller:
  - the copy thread no longer burns a CPU core;
  - swaps finish in ~10 ms instead of ~20 ms;
  - steadier frame pacing.
- **120 Hz is a pacing claim, not a measured panel rate.**
  - V52 swapped every ~15 ms (~66 fps), and a hand-off of ~10 ms cannot sustain 8.3 ms frames. Expect ~60-70 fps at best in G8c.
  - The vsync timer is not locked to the panel (no TE), so expect occasional tearing, as upstream had.
  - The panel's real refresh is whatever UEFI programmed. `amethyst-panel=1` (read-only DSI0 snapshot, no write) can log the timing registers if you want the real figure (decision 7).
- A GPU fault now freezes the picture until the fallback switches to CPU, instead of only stalling compositing. The fallback (3.3) is what keeps this from being a reboot.

## 6. Boot arguments (all absent = today's behaviour)
| Argument | Stage | Bytes |
|---|---|---|
| `sheng-fb-gpu=1` | G8b | +15 |
| `sheng-vsync=120` | G8c | +16 |
| `amethyst-panel=3` (optional `amethyst-panel-level=<n>`) | G8d | +17 |

The G7f-1b command line was 918 bytes. The sum is ~966 plus whatever G7f-1c/G7f-2 add: under the 1000 limit, above the 980 warning once G7f-2 adds a few. If space runs out, use the G7b fallback (quiet console default) or drop `amethyst-gpu-hold` (decision 8).

## 7. Risks
1. **GPU hang with the presenter on: a frozen screen.** Mitigation: the G7f-1c restart hook, the wait timeout, the N-failure switch to CPU copy, and the 70 C service close (existing).
2. **Wrong original vsync/refresh address: panic.** Mitigation: bind only on an exact byte and call-graph match in our own kernelcache (G8a report). Otherwise G8c is skipped and we stay at 60 Hz.
3. **Wire mismatch between the plugin and the kernel presenter:** garbled frames or refused calls. Mitigation: the G8a size check. The plugin pin equals V52's.
4. **The framebuffer is mapped into backboardd** (client memory 0x5343, RW). This widens user access to the scanout, as upstream did. The scanout pages are firmware framebuffer, outside XNU's heap.
5. **The scanout is uncached device memory written by the GPU through the SMMU.** It was proven by G6c/G6d with an in-kernel IB, but never by a user VM here. A wrong PTE attribute faults; that is caught by the fault log.
6. **DSI writes (G8d):** a wrong FIFO sequence can blank the panel until reboot. A level-0 request sends display-off and sleep-in; decision 5 removes that path.
7. **Thermal:** the GPU works every frame. The G7f watch stays (max so far 58.4 C; stop at 70.0 C).
8. **Tearing** from the free-running timer: cosmetic, as upstream.

## 8. Decisions for you (recommendation first)
1. **Split:** G8a host, then G8b (presenter, 60 Hz), G8c (120 Hz), G8d (brightness), one change per boot. Alt: G8b + G8c in one boot.
2. **Vsync binding:** verify uke's 21H461 addresses against our kernelcache bytes and call graph, and bind only on an exact match. Alt: find the functions by our own signature scan (no outside addresses). Alt: stay at 60 Hz (skip G8c).
3. **Fallback:** CPU copy per failed frame; after 3 presenter failures in a boot, presenter off for the rest of the boot, logged. Alt: retry the presenter on every frame.
4. **Retire timing:** keep our fork's retire-on-completion (each swap tied to its GPU copy). Alt: port upstream's `sheng-early-retire` (lower latency, a lost frame on failure).
5. **Brightness:** only DCS 0x51 with levels clamped to 8..4095; never send display-off/sleep-in (level 0 → 8). Alt: V60 behaviour (level 0 = panel off, then on).
6. **Scanout mapping into backboardd:** accept it as upstream. Alt: a driver change that maps the scanout only into the GPU VA, with no CPU mapping in the task: a new Adreno pin, not upstream-tested.
7. **Panel rate:** add a read-only DSI0 timing read (the `amethyst-panel=1` snapshot) to G8b, so "120 Hz" can be compared with the panel's real rate. Alt: none.
8. **Command-line room:** if G7f-2 leaves less than 48 bytes, drop `amethyst-gpu-hold` in the G8 pass boots (the hold is a G7 tool). Alt: shorten other arguments.
9. **Boot mode and milestones:** --offset, 600 s, a milestone and a push request after each PASS (G8b, G8c, G8d). Alt: milestone only at G8d.

## 9. Time and boots (honest)
| Work | Estimate |
|---|---|
| G8a: presenter link and glue | 3-4 h |
| G8a: fallback + forwarding | 2-3 h |
| G8a: binding verification | 2-3 h |
| G8a: host tests + chain rows + build | 3-4 h |
| G8b: boot analysis + report | 1-2 h |
| G8c: bindings + build + analysis | 3-5 h |
| G8d: panel/backlight into the touch archive, write list, build, analysis | 3-5 h |

- **About 17-26 h of work over 3-4 sessions.**
- **At least 3 boots** (G8b, G8c, G8d). Realistically **5-6**: V51 shows the first presenter boot can fail visibly, and G8c depends on the binding check.
- Not counted: G7f-1c (12-18 h, one boot) and G7f-2 (one boot or more), which come first.

## 10. Owner decisions (2026-12-03): all nine as recommended
1. Split G8a (host) / G8b (presenter, 60 Hz) / G8c (120 Hz) / G8d (brightness), one change per boot.
2. Vsync/refresh: bind uke's 21H461 addresses only on an exact byte and call-graph match in our kernelcache f18b4df8; otherwise skip G8c.
3. Fallback: CPU copy per failed frame; 3 presenter failures in a boot switch the presenter off for that boot (logged).
4. Retire on completion (our fork); no `sheng-early-retire`.
5. Brightness: DCS 0x51 only, levels clamped 8..4095; never display-off/sleep-in (level 0 -> 8).
6. Scanout mapped into backboardd (client memory 0x5343), as upstream.
7. G8b adds the read-only DSI0 timing read (panel's real refresh rate).
8. Drop `amethyst-gpu-hold` in G8 pass boots if the command line runs short.
9. --offset, 600 s, milestone + push request after each PASS (G8b, G8c, G8d).
Build gate: nothing is built until G7f-2 passes on hardware.

## 11. Order (owner, 2026-12-09)
G8 alternates with Wi-Fi after G7f-2 (icon fix if simple, then touch preset): W0 → G8a → W1 → **G8b** → W2 → **G8c** → W3 → **G8d** → W4 → W5.
- **G8b also takes the buffering improvements** left from G7f-2c/2c-2 (frame backlog, skipped frames, frame times), with the 60 Hz presenter. They are separate from the presenter's own gates, and their results are logged apart from it.
- Parked until after W4 and G8d: WidgetRenderer encoder, brown blur, DVFS, GX clock above 763 MHz.
- The build gate in section 10 ("nothing is built until G7f-2 passes") now means: after the touch preset closes G7f-2.

## 12. G8a progress (2026-12-10, host only, nothing booted)
- **Binding report (3.4), `scripts/log/check-g8-binding.py`, read-only, PASS.** Both uke addresses are the original IOMobileFramebufferLegacy functions in our kernelcache. The check runs on the audited candidate 0ca5f0ba, which is f18b4df8 relinked with no original instruction modified (audit JSON).
  - `0xfffffff005796720` vsync sender:
    - 404 bytes, sha256 59f1a7b1…, callees 3;
    - 4 arguments; walks the client list at +5592 and sends 6 words to each; "dropped VBL message";
    - one caller, a 4-argument forwarder at 0xfffffff00578b06c.
  - `0xfffffff00579ebb8` setDisplayRefreshProperties:
    - 484 bytes, sha256 00a13a4c…;
    - calls original slot 301 (getRefreshAttributes); the 6 refresh keys; setProperty("IOMFBDisplayRefresh");
    - its own `__PRETTY_FUNCTION__` names it;
    - no caller in the original image. Only a platform subclass would call it, which is our display (NativeLegacyDisplay.cpp:327).
  - Shifted or swapped addresses fail.
  - Nothing is bound. G8c's builder must re-require these hashes before binding.
- **The [g8] row (3.6).**
  - `NativeGOPRow.h` holds the counters, the latency buckets (4/8/17/33/50/100/250 ms, then the max) and the formatter. The swap state keeps the last successful offer time.
  - The presenter logs `AMETHYST G8: [g8] t=… presenter=on|off offers done failed abandoned expired refused off-refused stale cpu waits timeouts lat p50<= p95<= max (n) refused-callers=presenter/accelerator`. The accelerator count is a weak reference.
  - The GPU watcher calls the weak `amethyst_gpu_g8_row` every 60 s, so it is absent unless the G8 display archive is linked.
  - Vsync, brightness and DCS fields join at G8c/G8d.
- **Tests.**
  - check-gop-swap: row, buckets, percentiles, formatter, offer time on success only.
  - Chain (live hold, 660 s): rows at exactly 60…660 s, only while holding. Two new mutants caught (252 total).
  - The presenter compiles with the kernel's flags; `amethyst_gpu_g8_row` is defined; the accelerator counter is a weak import. `build-native-legacy-display.py` (G8 mode) now requires the symbol.
- **Left for G8a:**
  - the kernel function diff (`sheng-fb-gpu` absent = only the new, unreached objects);
  - a G8 display-archive build in the tree (`XNU_G8_PRESENTER=1`, --no-cache);
  - the chain gate on the merged tree.
