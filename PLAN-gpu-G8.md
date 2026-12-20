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

## 13. Re-plan G8a → G8d toward the Dec 25 bar (2026-12-11, DECIDED §13.1, planning only, nothing built)
Scope change from §4 (owner request 2026-12-11): G8a now ends with the first presenter boot (old G8b). G8b becomes KB-1 + buffering at a steady 60 Hz. G8c is the vsync binding. **Re-plan 2026-12-12 (owner, §13.5): G8d = screen fixes (layout vs the panel's real size and aspect) + the 30-minute acceptance boot; brightness joins G8d only if cheap, else after. New G8e = 120 Hz (stretch). The Dec 25 bar = through G8d.**
Stop codes -800..-899 are proposed here for the G8 judge in the G7f watcher (W4 uses -700, G7f uses -2xx).

| Stage | Goal | What changes on the phone | Pass | Stop codes (proposed) | Boots | Risks |
|---|---|---|---|---|---|---|
| **G8a** (host, then boot 1) | Finish the host items, then prove the hand-off presenter on hardware at 60 Hz | Host: kernel function diff with `sheng-fb-gpu` absent (only the new, unreached objects differ from the W4 kernel), G8 display archive built `--no-cache` (`XNU_G8_PRESENTER=1`), chain gate on the merged tree. Boot: `sheng-fb-gpu=1`; backboardd's plugin blits each frame into the GOP framebuffer through the GPU; the CPU copy is only the fallback | `[g8]` rows every 60 s for 600 s: presenter=on all run; offers ≥ 1000; done = offers − abandoned; failed 0; CPU fallbacks 0 after the first completion; swap done p50 ≤ 15 ms, p95 ≤ 33 ms; 0 SMMU faults; 0 stuck jobs (or each one recovered); the G7f rows unchanged; DSI0 timing snapshot logged (real panel rate, decision 7); owner: correct text and icons (no V51 garbling), UI moves | -801 presenter never attached by 180 s; -802 presenter off after 3 failures; -803 a wait timeout with no fallback; -804 SMMU fault on a scanout page; -805 a stuck fence not recovered in 10 s; -806 frame-time p95 > 100 ms for 60 s | host 0; 1-2 boots | wire mismatch → garbled frames (guarded by the G8a wire check); first presenter boot failed upstream (V51); the user VM writing the uncached scanout never tested here |
| **G8b** | Zero resprings from KB-1 (keyboard/Messages → SpringBoard DeviceLost, §61 of PLAN-gpu-G7f) and a steady 60 Hz | **b1 probe** = G7f-2u folded in: per connection, the first non-zero driver status on submit/wait/map/import (process, selector, status, t), printed in the next dump; repro = Messages, one key, home; and App Library search (W4 boot 2026-12-11: SpringBoard abort at 190 s, the same RenderBox "unable to create quad buffer", buffer refused DeviceLost). **b0 W4b GPU failure** (boot 2026-12-11, owner: out of W4's scope, in G8b): g7f1 -228 = GPU SMMU context bank 0 (stream match SID 0 = GPU) translation fault at 69 s, FSR 80000402 (stalled), FAR 0x04bd3000, FSYNR0 00150002; service closed; stuck job at 79 s (submitted 85, completed 83); dead-client leak; then backboardd's **CPU fallback** crashed (SIGSEGV, far 0x0, pc 0x1063d2bb0, resprings 1). W4 (same GPU archive) had g7f1 verdict=1, so not every boot. b1 adds CBFRSYNRA (the faulting SID) and the FAR's buffer (owner, size, freed?) to the fault row; the fallback must survive a closed service (no NULL use) — a fault is -814 in G8b. **b2 fix**, chosen by b1: no driver error before DeviceLost → metal2vulkan host-import residency (keep a no-copy import's pages until the last GPU use; plugin change = CI + new add-on + trust pin); a driver error first → driver fix (local, NativeAdreno). **b3 buffering**: frame backlog ≤ 1, skip a frame instead of queueing (the G7f-2c/2c-2 leftovers), paced at 1/60 s | b1: the first error found (or its absence) for the repro. b2/b3: the repro ×10 plus 10 min of typing gives 0 resprings and 0 DeviceLost lines; frame interval p50 16.7 ± 1 ms on a home-screen swipe; skipped < 5%; backlog p95 ≤ 1; G8a's numbers held | -810 DeviceLost on any connection; -811 a respring (SpringBoard/backboardd exit); -812 skipped ≥ 20% for 60 s; -813 backlog > 3 for 60 s; -814 a GPU SMMU fault or a CPU-fallback crash after the service closes | 3-4 (probe 1, fix 1-2, buffering 1) | the m2v fix needs an owner CI run and a new add-on (pin and trust bundle change, as in M1); DeviceLost may have more than one cause (one probe boot per cause) |
| **G8c** | Vsync from the original IOMobileFramebufferLegacy sender at a steady 60 Hz | Bind `0xfffffff005796720` / `0xfffffff00579ebb8` only after the builder re-checks the §12 hashes; `sheng-vsync=60`; the slot-301 software pacing replaced | Vsync sent 60 ± 1 /s while clients are queued, idle when not; refresh properties set once; G8b's frame numbers held or better; 0 panics | -820 a hash mismatch at build (no image); -821 vsync rate outside 55-65 for 60 s; -822 vsync sent with no queued client for 10 s | 1-2 | a wrong binding panics (guarded by the hash re-check); the timer is not locked to the panel (no TE line) so tearing stays possible |
| **G8d** (re-planned 2026-12-12, §13.5) | **Screen fixes**: iPadOS's layout fills the real panel with the right aspect, nothing stretched or cut off; then the **acceptance boot** for the Dec 25 bar | **d0 survey (host + log, no new behaviour):** the panel is 1220×2712 portrait (20:9; GOP, PLAN-m5-display), published with `display-scale=2` (610×1356 pt), while touch is mapped to iPad7,1 landscape points 1366×1024 (4:3, `AmethystTouchPos.h`, NativeHidInput 0..30480 × 0..20320). Log once per boot: the mode the display driver publishes (width, height, scale, rotation), the surface size backboardd composes (the swap's width/height/stride from the presenter), the scanout mode, and SpringBoard's `FBSDisplayMode`/interface orientation. **d1 fix**, chosen by d0: (a) iPadOS composes at a size other than the panel's → publish the panel's own mode (1220×2712 at scale 2, or the closest size iPadOS accepts, with the rotation iPadOS expects) so layout and panel agree, and map touch to the same point space; or (b) iPadOS must keep an iPad size → the presenter's GPU blit scales with the aspect kept (letterbox bars, no stretch), and touch is mapped through the same transform (a plugin change = CI + a new add-on). **Brightness** (DCS 0x51, `amethyst-panel=3`, levels 8..4095, no display-off) rides here **only if cheap**: one boot, no new DSI sequence work; otherwise after G8d. Then the bar test below with Wi-Fi (W4) on | d0: the four sizes logged and the mismatch named. d1: owner sees the home screen, Settings and a photo with correct proportions (circles round, nothing cut off at any edge, both orientations if rotation is on); touch lands on what is shown (the G8a calibration taps: corners, edges, centre, keyboard incl. 123) within 1 key; G8a-c numbers held. Plus **the bar** | -830 the published mode and the composed surface differ (after d1); -831 a swap whose size is not the published mode; -832 a touch point outside the shown area; brightness (if in): -833 a DCS DMA timeout, -834 level < 8 sent; the G8a-c codes stay armed | d0 0-1 (log rows can ride on G8b/G8c boots), d1 1-2, acceptance 1 | iPadOS may refuse a non-iPad size (FBSDisplayMode aborted before, ABORT-AUDIT 482-570: scale 0) → then (b), which needs CI; the 30-minute run is the first long GPU soak (thermal) |
| **G8e** (stretch, after the Dec 25 bar) | **120 Hz** | The panel's 120 Hz mode (DSI timing from the vendor panel driver; the G8a DSI0 timing snapshot tells the current rate), `sheng-vsync=120`, the vsync binding of G8c at 120 /s, frame budget 8.3 ms. Likely needs the parked DVFS (G7f-2g: 70/75/80/85 C, load = queue depth + give-ups) and the clock climb above 763 MHz (895/960/1050), every step under the thermal guard (70 C → 510 MHz, back to 763 below 65 C) | Panel reports 120 Hz; vsync 120 ± 2 /s while active; frame interval p50 8.3 ± 0.5 ms on a home-screen swipe, skipped < 10%; peak < 70 C over 10 min of swiping without a thermal drop; G8a-d numbers held (60 Hz fallback still passes the bar) | -840 the panel mode switch failed (back to 60 Hz); -841 vsync rate outside 115-125 for 60 s; -842 frame p95 > 16.7 ms at 120 Hz for 60 s; -843 thermal drop during the run | 2-4 (mode 1, DVFS/clock 1-2, soak 1) | a wrong DSI timing can blank the panel until reboot; 120 fps is likely out of reach at 763 MHz (§5 estimated 60-70 fps), so G8e may end at "120 Hz panel, adaptive frame rate" |

**G8a boot 1 also carries `amethyst-touch-pos=1`** (owner 2026-12-11; log only, no touch change). Before anything else, the owner taps the calibration list: 4 corners, 4 edge middles, centre, then on the keyboard 123 ×3, q, p, a, l, z, m, space (20 presses; positions are logged for the first 64). The stage expects the pos log on, `pos down 1` and the regions row; the owner's tap list is compared with the `pos down/refused/missed` rows afterwards (offset/scale vs dead zone).

**The Dec 25 bar, "GPU-accelerated iPadOS"** (one acceptance boot, stamped, 30 minutes of scripted use: home-screen swipes, Settings, Messages with typing, Photos/Notes open and close, Control Center, app switcher):
1. **Every UI client renders through Metal on the Adreno.** CPU switches (SW) 0, no CoreImage/EAGL CPU fallback lines, and refused opens limited to an approved list (today: WidgetRenderer, parked).
2. **The GPU puts every frame on the panel.** Presenter on for the whole run, CPU fallbacks 0 after attach.
3. **60 Hz.** Frame interval p50 16.7 ± 1 ms and skipped < 5% over the run; vsync 60 ± 1 /s while active.
4. **Stable.** 0 resprings, 0 panics, 0 DeviceLost, 0 SMMU faults, every hang recovered by the driver (with none visible to the owner).
5. **Thermal.** Peak < 70 C at 763 MHz, with no thermal drop needed.
6. **Visual (owner).** Correct text and images, no garbling or freeze. Icons and blur are **not** GPU criteria (lsd/networking and m2v blur are parked), but both are visible on a demo: decision B below.

**Parked until after G8d:** the WidgetRenderer encoder (G7f-2l); brown blur; brightness if it did not fit in G8d; icons, if W4 (en0 for lsd's IONetworkController watch) does not bring them back. **Moved into G8e (2026-12-12):** 120 Hz, DVFS (G7f-2g) and the clock climb above 763 MHz (each step under the thermal guard 70/65 C; a 1050 MHz stress boot only after DVFS is in).

**Order.** The owner proposed W4 → G8b → W5 → G8c → G8d. Recommended: **W4 → G8a → G8b → G8c → G8d → W5**.
- G8a's presenter boot has to come before G8b: G8b's buffering and frame numbers are measured with the presenter on.
- W5 (DHCP) is not part of the Dec 25 bar. Each G8 stage builds on the one before, so putting a Wi-Fi boot between them only delays the deadline path by a boot or more. W4 is already in every image, so the acceptance boot still runs with Wi-Fi connected.
- If the Dec 25 deal needs internet (Safari), keep W5 where the owner put it, after G8b.

**Boots and time.** W4 1-2, G8a 1-2, G8b 3-4, G8c 1-2, G8d 1-2: **7-12 boots in 14 days**, about one boot a day. The tight part is G8b if the fix is in metal2vulkan, which needs a CI round trip. A KB-1 fix that can't be found in 2 boots means the 0-respring bar is at risk.

**Command line.** W4 is at 882/1000 bytes. G8 adds `sheng-fb-gpu=1` (15), `sheng-vsync=60` (15) and `amethyst-panel=3` (17), for ~929, under the 980 warning. `amethyst-gpu-hold` can be dropped if needed (§10.8).

**Decisions (recommendation first).**
- **A. Order:** W4 → G8a → G8b → G8c → G8d → W5. Alt: the owner's order with W5 after G8b.
- **B. Bar items 1 and 6:** WidgetRenderer stays on the refused list and icons/blur are not bar criteria. Alt: add icons to the bar (needs W4 to fix them, or an IONetworkController stub).
- **C. G8c vsync rate:** 60 Hz. Alt: 120 Hz in G8c (pacing only, §5).
- **D. 30-minute acceptance boot:** inside G8d. Alt: its own stage after G8d (one more boot, but brightness is then isolated from the soak).
- **E. KB-1 fix path:** decided by the G8b probe as above. Alt: go straight to the m2v residency fix without the probe (saves a boot if the guess is right, costs two if wrong).

### 13.1 Owner decisions (2026-12-11): all five as recommended
- **A. Order:** W4 → G8a → G8b → G8c → G8d → W5. This replaces §11.
- **B. The bar:** WidgetRenderer stays on the refused list. Icons and blur are not bar criteria.
- **C. G8c vsync:** 60 Hz (`sheng-vsync=60`). 120 Hz stays parked after G8d.
- **D. The 30-minute acceptance run:** inside G8d.
- **E. KB-1:** the probe first (G8b b1). The fix path follows from what it shows.

### 13.2 Order change (owner, 2026-12-11, after the G8a boot 1 build): replaces decision A
**G8a → G8b → W5 → G8c → G8d.** W5 (DHCP/DNS, internet) moves before G8c, **timeboxed to about 2 boots**. If W5 is not done after them, G8c and G8d go first (the Dec 25 GPU bar: vsync 60, brightness, the 30-minute acceptance run), then W5 resumes. W4 stays in every G8 image (Wi-Fi up to the supplicant; joining optional unless the stage says otherwise).

### 13.3 G8a boot 1 result and boot 2 (owner, 2026-12-11)
**Boot 1 = -802** (log `~/unixnu/logs/m5-g8a-boot1`, image `boot-m5-g8a-boot1-83780953.img`): 4 offers, 1 done (94 ms), 3 expired → presenter off at 141 s, CPU copy for the rest of the boot (cpu=1911 at 600 s). Cause: the plugin (`GpuScanoutClient.h` `serveOne`) runs `verify()`, which reads 400 rows of the uncached scanout with 32-bit loads, **before** `COMPLETE_SWAP` for its first 4 frames, so it uses up the 100 ms deadline.

**Boot 2 (kernel side only, no CI):** expiries among swaps 1..4 of the boot (`NGS_WARMUP_SWAPS`; sequences never restart) are counted as `warm=`, not as failures. Any later expiry, any GPU error and any client death count from swap 1. Each warm-up swap logs `[g8w] swap=N offer-deliver=… deliver-complete=… ms expired=… status=…`. deliver-complete is the plugin's GPU copy plus its readback; the GPU copy alone is the few ms of the `lat` rows. The screen shows `G8A P=ON V=<code> T=<s>` / `CPU=<n> <temps>` (`amethyst-stage=g8a`), and g7f1's code stays in the log. G3c..G5f are quiet at log level 1 (verdicts, failures, TrustZone calls, the g5b readback kept).

**G8b list, added:** **b4 move the plugin's scanout readback after the completion** (or drop it after the first frame): CI + a new add-on (pin and trust bundle change, as in M1). Then `NGS_WARMUP_SWAPS` can go back to 0. Also from the W4b/G8a boots: **KB-1 in App Library search** (b1 repro) and **misplaced keyboard taps / "123" key bottom-left**: map the owner's calibration taps (`amethyst-touch-pos=1`) against the keyboard layout before b2.

### 13.4 G8a boot 2 result (2026-12-12) and boot 3
**Boot 2 = -807, a judge problem, not the presenter.** Warm-up rows: deliver-complete 214/123/110/121 ms, all 4 expired as expected (excused, warm=4). After the warm-up: offers 870, done 864, lat p50 ≤ 4 ms, p95 ≤ 50 ms, max 75 ms, presenter on all boot, 0 GPU faults/stuck. Offers grew 366 → 863 in t=60..180 s (the owner's activity), then +7 in 420 s (idle UI). **No frame went around the presenter:** cpu=14 = refused 8 (start-up, client not yet waiting) + expired 6, and it stayed constant from 180 s; the plugin's `FW n 912` ≈ offers + refused up to the log end. **Thin margin:** 2 expiries after the warm-up (failures 2 of the limit 3) at 120–180 s, under use. One more and the presenter switches off. Watch this in boot 3; if it repeats, G8b b3 (buffering) comes before b4.
**Boot 3 judge (applied, 2026-12-12):** -807 = at 600 s fewer than 300 offers (sample floor) **or** more than 2% of frames (offers + refused) CPU-copied after the warm-up (warm expiries excused). Boot 2's counters pass it (10 / 878 = 1.1%). Protocol: the owner swipes the home screen / App Library for 2 min between 120 and 300 s, so the -806 latency windows get data.

### 13.5 Re-plan G8d / G8e (owner, 2026-12-12)
- **G8d = screen fixes + the 30-minute acceptance boot.** Screen: iPadOS's layout must fill the real panel (1220×2712 portrait, 20:9) with the right proportions: no stretching, nothing cut off, touch on what is shown. d0 measures the four sizes (published mode, composed surface, scanout, SpringBoard's display mode); d1 fixes by (a) publishing the panel's own mode, or (b) an aspect-kept GPU scale in the presenter's blit (CI) if iPadOS refuses a non-iPad size. Touch mapping follows the same choice (today 1366×1024 iPad landscape points). The d0 rows are log-only and can ride on G8b or G8c boots.
- **Brightness:** in G8d only if cheap (one boot, the existing DCS 0x51 path, no new DSI sequence work); else after G8d.
- **G8e = 120 Hz, a stretch goal after the bar:** panel 120 Hz mode, vsync 120, frame budget 8.3 ms. It takes in the parked DVFS and the clock climb above 763 MHz, under the 70/65 C guard. The bar must still pass at 60 Hz.
- **Dec 25 bar = through G8d** (the bar list above is unchanged; item 3 stays 60 Hz). Order: G8a → G8b → W5 (timebox ~2 boots) → G8c → G8d, then G8e.
- **Boots:** G8a 3 used; G8b 3-4, W5 ~2, G8c 1-2, G8d 2-4 (d0 may ride earlier): **8-12 boots to Dec 25**, about one boot a day, which is tight. If time runs short, the order to drop is: brightness → W5 (after the bar) → d1 option (b)'s CI round trip (ship letterboxed via (b) only if (a) fails fast).


### 13.6 G8a boot 3 result (2026-12-12) and the proposal: G8a boot 4 (kernel only) now, plugin changes batched into G8b (NOT BUILT, owner to approve)
**Boot 3 = -802 at 343 s** (log `~/unixnu/logs/m5-g8a/untagged-33a84411`, image 2fa91d85, pulled at 374 s). Warm-up rows: swap 1 deliver-complete **809 ms** (first use: the blit's pipeline and mappings), swap 2 120 ms, swap 3 99 ms (in time), swap 4 104 ms → warm=3. After the warm-up: **offers 3207, done 3201, 3 expiries** (two between 120 and 180 s, one at ~343 s, all during the swipe window) → 3 failures → off. Completed-frame latency p50 ≤ 8 ms, p95 ≤ 50 ms, **max 99 ms**: the tail sits on the 100 ms deadline. Thermal fine (peak 61.5 C at 763 MHz), 0 GPU faults/stuck jobs, 0 resprings.
**Cause: GPU queueing under load, not the readback and not the wait.** The readback runs only for frames 1-4 (excused). offer-deliver is 0-1 ms (the plugin was waiting). The display path's own rows show the load: swap-to-retire `FT lat` 17 of ~3300 frames over 100 ms (max 291 ms); backlog at the swap `FD depth` ≥ 2 for 36 frames (5+ for 3); the render-fence wait gave up (50 ms bound) 45 times, `FL skip 45`. The presenter's GPU copy is queued in the same ring behind backboardd's render jobs; when the backlog is 2-5 frames deep it finishes after 100 ms. The kernel does not yet time swaps after swap 4, so the per-swap split is inferred from the display rows. Boot 4 logs it.
**Decision: a small G8a boot 4, kernel only; the plugin changes go into G8b.** Reasons:
1. The presenter works: 3201 of 3207 swaps completed, 0.1% late. What fails is the rule that 3 late frames per boot switch it off. That is a kernel rule (no CI) and can be fixed and proven in one boot, so G8a gets its milestone on what it set out to prove.
2. Both plugin changes (buffering = skip instead of queue, readback after completion) need a CI run, a new add-on and a trust pin. G8b's KB-1 fix may also land in metal2vulkan (CI). One CI round trip for all three saves 1-2 days against Dec 25.
3. Readback-after-completion is now low value: it only touched frames 1-4, which the warm-up already excuses. Buffering is the real fix for the tail, and it belongs with G8b's frame pacing (b3).
**G8a boot 4 contents (kernel + log only, same add-on):**
- **Late is not a failure.** An expired swap that later completes with status 0 counts as `late=` (the display already took the CPU copy for that frame). A failure is a GPU error, a client death, or an expired swap with no completion within 1000 ms (a new -803 case: the expired swap blocks every later offer). The switch-off still protects against a broken path. The cost of late frames stays judged: each is a CPU copy under the 2% coverage rule (-807), and -806 still judges p95.
- **`[g8x]` row per expiry after the warm-up** (first 32, then a count): sequence, t, offer-deliver, deliver-complete (when it arrives), late/failed, plus the display path's backlog depth at that swap. This confirms the queueing cause per frame.
- **Touch-phase log for the keyboard's bottom row** (`amethyst-touch-pos=2`; =1 unchanged): for presses whose down is in the bottom 120 pt band, one row per press: down position, every report's position until up (up to 16 points, then a count), max displacement in pt, duration, the report count, how it ended (up, or **lost** = no up within 2 s; logged only, the touch path is not changed), and the tip/in-range bits sent to iOS on the last two reports. iOS's own cancel is not visible to the kernel; a press with moved 0, a clean up and normal timing that iOS ignores points to iOS-side handling (system gesture zone or key hit-testing), which d0 of G8d then checks against the layout size.
- Judge, warm-up, screen line and boot args otherwise unchanged (`amethyst-touch-pos=2` replaces =1: +0 bytes).
- Pass for boot 4: verdict=1 at 600 s with the 2-min swipe; late ≤ 2% of frames; failures 0.
**Into G8b (one CI batch):** b3 buffering in the plugin (backlog ≤ 1, skip a frame instead of queueing behind render work, paced at 1/60 s), b4 readback after completion (or only on frame 1), and the KB-1 fix if b1 points to metal2vulkan.
**G8a boot 4 as built (owner approved 2026-12-12):**
- NativeGOPSwap.h: `ngs_expire` no longer fails a post-warm-up swap; `ngs_complete_at` counts `late` (status 0) or `late_bad` (an error, a failure); `ngs_abandon_at` counts `dead` (a failure); `ngs_overdue` at offer + 1000 ms marks an expired swap still not completed (a failure, once; warm-up swaps excused). The presenter's one thread call re-arms itself after the expiry for the overdue check (under the lock). `[g8x]` row per resolved post-warm-up expiry (first 32): `swap= t= offer-deliver= deliver-done= offer-done= depth= late|late-bad|overdue|dead status=`. depth = submitted - retired at the swap's first fence poll (NativeLegacyDisplay.cpp `native_legacy_backlog`, -1 unknown).
- NativeGOPRow.h: the row adds `late= late-bad= overdue= dead= failures=` (buffer 448); judge -803 also for an overdue swap or any live swap > 1000 ms; new **-808** at 600 s = any presenter failure. The verdict line adds `late N failures N`.
- Touch (`amethyst-touch-pos=2`, log only): `AmethystTouch: phase N: bottom left|middle|right third, D ms, R reports, max-move M pt, moving 0|1, end up|lost (no release in 2 s)`, plus `; down pt x,y path ...` inside the 64-press window. Presses starting at y >= 904 pt; at most 128 rows.
- Gate: 54 swap/judge mutants, 13 new touch-phase mutants (24 touch-pos in total), 20 source proofs; chain --full --no-cache PASS; image f102a0af (db5d9a5 + b6f5d89), boot-cmd g8a --stamped. Boot 3 kept as boot-m5-g8a-boot3-2fa91d85.img + logs/m5-g8a-boot3.
**G8a boot 4 result (2026-12-13): PASS on G8a's scope.** verdict=1 at 600 s, failures 0, late 7 (0.27%), CPU copies after the warm-up 0.58%, presenter on to the end; [g8x]: the delay is always the plugin's GPU copy (offer-deliver 0-1 ms, deliver-done 102-260 ms). Full stage FAILs only on the display queue's `refused 1` (one queued-retirement refusal at ~385 s uptime during a load burst; frames and retirements continued, UI responsive) → milestone on stage `g8a-presenter` by the owner's decision; G8b logs the refused queue shape. Touch: all bottom-row taps clean (123 = iOS side, G8b); keyboard cut off on the right (G8d). Report ~/unixnu/REPORT-boot-m5-g8a.md.

### 13.7 G8b plan (2026-12-13, owner's list; NOT BUILT, awaiting owner) and the order after it
**What the plugin does today** (UniXNU drivers/AdrenoMetal: GpuScanoutClient.h serveOne, GpuScanoutPresenter.h present): WAIT_SWAP, import the
frame's pages (newBufferWithBytesNoCopy, every frame), one blit/convert command buffer on its own queue, commit, **waitUntilCompleted**,
verify() for frames 1-4 (400 uncached rows, before the completion), COMPLETE_SWAP. NBWaitInFlight is off (earlyOn() false). So a late frame
(boot 4: deliver-done 102-260 ms) is import + the copy waiting in the GPU queue behind the render server's work; nothing in the plugin can
cancel a copy once committed. "Skip instead of wait" therefore has to happen before the copy is queued, and the render load is cut by pacing.
**Two steps, ONE CI run:** the probe must come before the CI run, otherwise a metal2vulkan KB-1 fix could need a second one.
- **G8b-1 probe boot (kernel + NativeAdreno only; current add-on; no CI):**
  - b1 KB-1 probe (G7f-2u): per GPU connection the first non-zero driver status on submit/wait/map/import (process, selector, status, t),
    printed in the next dump; repro = App Library search ×10, Messages one key + home, 123 taps.
  - b0: the SMMU fault row adds CBFRSYNRA (the faulting SID) and the FAR's buffer (owner, size, freed or not); a fault = -814.
  - Display queue: on a refused retirement, log the queue shape once (current/head/tail, the request's next/previous, the follower's
    previous) — the boot-4 `refused 1`.
  - Phase rows get a timestamp (t= ms), so 123 taps line up with b1's driver-status rows and the g7f dumps (is something failing at the tap?).
  - Baseline for the pass rules: [g8] row gains the swap interval (offer to offer) p50/p95 and skipped/dropped counts per 60 s window.
  - Pacing switched on: `sheng-vsync=60` (the existing work-loop tick; no bindings, those stay G8c). Measured, not judged in this boot.
- **G8b-2 (ONE CI run + new add-on + trust pin, then 1-2 boots):**
  - b4 readback: verify() after COMPLETE_SWAP, frame 1 only (stops costing the first frames the deadline).
  - b3 plugin timing: per frame import / encode+commit / GPU wait (us) returned in NGPComplete.reserved; the kernel adds them to [g8x].
  - b3 "skip instead of wait" (kernel, no CI): offer a swap to the GPU only when its render fence has retired (backlog 0 at the offer);
    otherwise G7f-2c's path (wait up to the bound, skip it if a newer swap is queued). At the 100 ms expiry, drop the frame instead of the
    CPU copy when a newer swap is already queued. Backlog ≤ 1 and 60 Hz pacing (G8b-1) limit how much render work a copy can sit behind.
  - KB-1 fix by b1's answer: no driver error before DeviceLost → metal2vulkan host-import residency (in this CI run); a driver error first
    → NativeAdreno fix (local, no CI). The plugin also logs metal2vulkan's DeviceLost reason (in this CI run either way).
  - b0 fallback: backboardd's CPU fallback must survive a closed service (the W4b SIGSEGV at far 0x0) — in this CI run if b0's probe
    places it in the plugin/bridge, else kernel.
  - 123: the fix depends on b1 + phase timestamps; if no driver error lines up with the taps, the cause is iOS-side outside the GPU path
    (keyplane switch) and moves to G8d with the layout fix (the keyboard is cut off on the right there too).
- **Pass (G8b-2 boot):** 0 resprings and 0 DeviceLost over App Library repro ×10 + 10 min typing; frame interval p50 16.7 ± 1 ms over a
  home-screen swipe; skipped < 5%; G8a's numbers held (failures 0, CPU copies ≤ 2%). Codes: -810 DeviceLost on any connection; -811 a respring;
  -812 skipped ≥ 5% at 600 s (was ≥ 20% for 60 s); -813 backlog > 1 at an offer for 60 s (was > 3); -814 GPU SMMU fault or a CPU-fallback crash;
  -815 interval p50 outside 15.7-17.7 ms over a swipe window (≥ 300 swaps).
- **Boots:** G8b-1 1, then the CI run, G8b-2 1-2. Risk: KB-1 may have more than one cause (one probe boot each).

**G8b-1 as built (2026-12-13, stage g8b1, image ~/unixnu/boot-m5-g8b1.img):**
- KB-1: NativeAdreno 60f96ee (local branch amethyst-g8b1; NativeAdrenoStatusLog.h): per connection the first/last non-zero, non-timeout
  status (selector, status, uptime ms), errors, timeouts (only on a connection that already has a row), calls; own lock (not g.lock). Rows:
  `g8b status t=N s conn i <process>: first sel S status X at T ms; last ...; errors E timeouts O (last T ms) calls C` (first error at once,
  then at most every 30 s; timeouts alone once a minute).
- b0: the watcher reads FAR, FSYNR0 and CBFRSYNRA(0) (0x1400, added to the SMMU read list, read only in the fault branch) before the close:
  `g8b fault t=N s: fsr .. far .. fsynr0 .. cbfrsynra .. (sid N)`. The driver's stall snapshot looks FAR up in the stalled job's address
  space: `g8b far t=N s: snapshot n, job's address space <process>: buffer handle H base B K KiB owner context C | no live buffer covers
  the address (never mapped or freed); vm next handle N` (a handle at or above the job's vm_next was mapped after its submission).
- Display queue: `[g8q] retirement refused n: check k (<which test>), GPU|CPU path` for the first 8 refusals (native_legacy_take_head_why).
- Phase rows: `AmethystTouch: phase N: bottom <third> third, t=<down uptime ms>, <duration> ms, ...`.
- `[g8i] t=N s intervals=n p50<=a p95<=b max=c ms skipped=k (x%) idle-gaps=g dropped=d` per 60 s window: offer to offer in 0.25 ms bins,
  gaps >= 100 ms are idle (kept out), skipped = 60 Hz periods beyond the first, dropped = CPU copies in the window. Measured only.
- `sheng-vsync=60` on (the display report's `vsync hz=60 sent=...` in the slots). Pass = G8a's rules held + the probe rows present.

### 13.8 G8b-1 result (2026-12-13, image 5d66258e, log logs/m5-g8b1/untagged-463b8f2f) and the G8b-2 plan (NOT BUILT, awaiting owner)
**Owner:** App Library repro from ~3:50; 1 respring; then the UI froze for good (timer kept running). Check PASS (judge blind to it).
**What hung: backboardd's render side, in user space.** Uptime clock:
- 232 s first stall snapshots (fences needing >= 10 polls; all completed later); 238 s Spotlight opens (App Library search).
- **~254 s: the last GPU submission (fence 2637) and the last fence poll of any client.** Fence 2637 completed; to the end: outstanding 0,
  ring/submit not poisoned, hangs 0, no driver call in flight (dump at 300 s: inflight 0). Display queue refused 0 (no [g8q]); presenter
  idle with nothing pending (offers stuck at 1243 from <= 316 s; failures 0). So not the GPU, not a fence, not the presenter/display queue.
- backboardd stays alive: its scanout plugin thread keeps waiting for swaps to 660 s; its conn 1 made ~16k more timed-out calls (selector not
  recorded) until 315 s (~60 s after the stop), then nothing. The driver never refused backboardd (its only errors: selector 17 unsupported
  at open, every client, baseline).
- 267.7 s SpringBoard SIGSEGV pc 0 in RenderBox RB::RenderFrame::encode (+0x29080: the nil render encoder, as WidgetRenderer) = KB-1.
  Before it: no driver error, 5 timed-out waits (last 267.8 s). It came 13 s AFTER backboardd stopped.
**KB-1 answer:** no driver error before the crash -> metal2vulkan/bridge (CI). The freeze is the bigger bug and is also user side.
**Other:** [g8i] works: t=120 p50 17.00 ms (60 Hz pacing holds at light load); App Library load t=180/240 p50 35 ms, skipped 52-55%.
vsync hz=60 ran. No SMMU fault this boot (b0 not reproduced); `g8b far` fired on fault-free stall snapshots (FAR 0): useless as built.
123: no bottom-row tap before the freeze (first at 266.8 s), so untested.
**G8b-2 plan (ONE CI run + kernel):**
- CI a. KB-1: the bridge never hands RenderBox/CA a nil encoder or command buffer; on failure a no-op encoder that marks its command buffer
  failed, and the reason (call, VkResult) streamed to the driver's client text row.
- CI b. Freeze probe in backboardd: the plugin's watchdog thread, when no submission for >= 3 s while frames are owed, streams what the
  render thread waits on (VkFence / timeline semaphore / shared event: id, wanted vs current value, age) + its backtrace offsets, every 5 s.
- CI c. b4 readback after COMPLETE_SWAP, frame 1 only. CI d. b3 per-frame plugin timing in NGPComplete.reserved.
- Kernel e. status log: per connection the last call time (any selector) and the last timed-out selector; `g8b far` only on a real fault,
  printing FSR/FAR. Kernel f. judge -816 "UI frozen": >= 20 s with touch presses and no offers and no GPU submissions (+ a one-time row:
  last submission time, each connection's last call).
- Moved out to G8b-3 (kernel only): b3 "skip instead of wait" and the skipped < 5% rule, so G8b-2 isolates the freeze and KB-1.
- Pass (G8b-2): 0 resprings, 0 DeviceLost, no -816 over App Library x10 + 10 min typing; G8a's rules held.

**Order after G8b (owner 2026-12-13):** W5 (timebox ~2 boots: DHCP/DNS, status-bar icon, faster scans) → **H1 hardware buttons + PSCI
shutdown/reboot** (new, ~1-2 boots; plan written before it starts) → G8c (60 Hz vsync from the original sender) → G8d (screen dimension fixes
incl. the keyboard cut off on the right + the 30-min acceptance run) → G8e (120 Hz stretch). Dec 25 bar = through G8d.

### 13.9 G8b-2 as built (2026-12-13; owner approved §13.8 a-f; image waits on the owner's gpu-addon CI run)

Owner decisions (2026-12-13): a+b+c+d in one CI run with kernel e+f; skip-instead-of-wait, pacing, the skipped < 5% rule and the present mode
`amethyst-present=mailbox|fifo` (default fifo; mailbox boot first, then fifo; no immediate) move to a kernel-only **G8b-3**; 123 has never
switched the layout on any boot (G8a boots 2-4, G8b-1: taps after the freeze).

**Plugin (CI).** The CI builds UniXNU at bd4766ae (AdrenoMetal 243d63c, GopFramebuffer e47c1b8), which is not ours: the device carries its
changes as `patches/plugin/g8b2-plugin.patch`, applied by `scripts/plugin_overlay.py` to a temporary copy (the checkout is never written);
`build-asteroids-metal-plugin.py` compiles that copy, the workflow records each patch's sha256 in inputs.txt (`plugin-patch <sha> <name>`).
- a, KB-1: no encoder refusal returns nil (after commit, foreign colour/depth-stencil/visibility attachment: a refusing encoder whose calls
  fail on its null handle); concurrent compute is served serially; `computeCommandEncoderWithDescriptor:` / `blitCommandEncoderWithDescriptor:`
  exist (a missing selector answered nil). The refusal reason reaches the kernel as the process's text line (`g8b text`).
- b, freeze probe: `NativeBridgeWaiters.h` (lock-free, 32 slots) registers every blocking wait (drain, completion, its handlers, scheduling,
  its handlers, shared event, resource, in-flight, an encode batch running); `native_bridge_metal_waiters/progress` export them. The plugin's
  watchdog (backboardd): no commit for 3 s while a wait is >= 2 s old or encoding is queued -> one round of `FZ` (counters), `FW0..3`
  (oldest waits: kind, Mach thread, object, value, age ms), `FB<k><piece>` (24-frame stacks of the two oldest waiting threads), each line
  held 2.1 s; at most 6 rounds, 20 s apart. Kinds: 1 drain, 2 completion, 3 completed handlers, 4 scheduling, 5 scheduled handlers, 6 event,
  7 resource, 8 in-flight, 9 encode batch.
- c: the scanout check runs on frame 1 only and reads the scanout after COMPLETE_SWAP; the surface rows are hashed before it (the frame's
  pages leave the task at the completion: reading them after would fault).
- d: NGPComplete.reserved = 4 x 8-bit time codes (in-flight wait, import, encode+commit, GPU copy; 100 us steps to 12.8 ms, then 1 ms to
  138.8 ms). Kernel: `[g8t]` row every 60 s (p50/p95/max per phase), the late frames' `[g8x]` get a `plugin ...` row.
- G8b-3 readiness: a COMPLETE_SWAP answered `NGP_STALE` (kIOReturnNotFound) keeps the client serving (counted), so G8b-3's mailbox can drop
  or replace a frame from the kernel alone. Nothing else in the plugin is needed for mailbox/fifo: both are queue policies of the kernel's
  swap state machine.

**Kernel (no CI).** NativeAdreno 25a3360 (branch amethyst-g8b2, local): status rows from a connection's first call (32 rows), last call
time, last timed-out selector; the FAR record carries the snapshot's FSR/FAR. The probe: `g8b far` only with FSR non-zero (G8b-1's
fault-free snapshots are counted, not printed); `g8b text t=.. s <who>: <line>` for backboardd's stream, the scanout line (<= every 10 s) and
each process's line, printed once stable over 2 consecutive seconds; e/f `-816`: no frame offered/refused and no GPU submission for 20 s
while the screen was pressed >= 2 times since (AmethystG8bWatch.h; armed by the first offer; once) -> `g8b fail -816` + one `g8b frozen
conn` row per connection (last call, timeouts with selector, last error); the G8a judge takes -816 as a verdict (`g8a fail -816`).

**Gate:** `build-gpu-g8b2.py`: status 11/11, watch 11/11, timing 11/11, waiters (TSan) 10/10 mutants; the patch applied to `git archive`
copies of the CI pins; 30 source proofs; then G8a's gate with AMETHYST_G8B2=1 (archive from 25a3360). Stage `g8b2`, image script
`~/unixnu/verify-g8b2/build-g8b2.sh` (refuses until `~/unixnu/gpu-addon-g8b2/inputs.txt` records this tree's patch hash and
check-owner-trust's PINS_G8B2 and AG7H_METAL/AG7H_VULKAN hold the CI run's hashes).

**After the CI run (owner):** artifact decrypted into `~/unixnu/gpu-addon-g8b2/`; then (me) adopt: PINS_G8B2 + AG7H constants, W4 merge
(`AMETHYST_ADDON_BASE=~/unixnu/gpu-addon-g8b2 make-w4-addon.py ~/unixnu/w4-supplicant ~/unixnu/gpu-addon-g8b2-w4`), check-g8-wire.py on the
new unstripped plugin, full no-cache chain gate, build, boot-cmd.

### 13.10 G8b-2 boot result (2026-12-16)

Image 128d5bf7, logs `~/unixnu/logs/m5-g8b2/untagged-3459a5ed`. G8a verdict=1, no -816, no freeze; check FAIL only on the forbidden
DeviceLost (2 SpringBoard resprings during App Library search typing). Root cause of KB-1: SpringBoard submits, NativeAdrenoSubmit::useVm
(table_mode 1, CPU table switch) waits for the GPU to go idle, the board's idle hook caps that wait at ~50 ms, the submit answers
kIOReturnTimeout, and the darwin Turnip patch turns every non-Busy failure into vk_device_set_lost. m2v then hands out nil command buffers,
so RenderBox+0x29080 calls through NULL (or RBDevice hits a precondition abort). Timeline: Submit timeout conn 5 at 171.1 s, DeviceLost at
172.5 s, crash ~179 s. Correction to the earlier report: a full ring already answered kIOReturnBusy (not lost). Selector 17 e00002c7
(SetPriority) is benign. "g8b far" FSR 0x400 / FAR ffaf1b9cc62f stayed latched all boot with no fault bit. [g8i] skipped 36-52% under load
(GPU copy p50 28-47 ms): GPU-bound.

### 13.11 G8b-3 as built (owner 2026-12-16; kernel only, the G8b-2 add-on)

- NativeAdreno 1987fd4 (amethyst-g8b3, local): a table switch that cannot wait answers kIOReturnBusy; a full ring goes through the same
  bound. Bounds: 2 s without GPU fence progress in one busy streak = a real hang (kIOReturnTimeout, "g8b busy error" row); 5 s waiting for
  one switch = starved (real error). While a process waits for its switch, submits on the current table yield (busy) so the GPU drains;
  the reservation lapses 250 ms after the waiter's last try. native_adreno_busy[12] counters; the status log counts busy per connection.
- Display (amethyst-present=mailbox|fifo; absent = G8b-2 behaviour): skip instead of wait (a running swap with a newer one queued is
  skipped), mailbox presents only the newest ready swap, pacing at 88% of the 60 Hz period, a deadline expiry with a newer swap waiting is
  dropped instead of CPU-copied. [g8p] row. Mailbox boot first, fifo next.
- Judge: -810 = a process printed DeviceLost/DEVICE_LOST. -812 smoothness (skipped >= 5% of 60 Hz periods at 600 s, >= 300 periods) is
  its own "g8b3 smooth" line, outside the pass: expected to fail while the GPU copy costs 28-47 ms.
- "g8b far" only with an FSR fault bit (0xc00001fe). The [g8t] t=60 expectation dropped.
- Pass: App Library x10 + 10 min typing -> 0 resprings, no DeviceLost, no -810/-816, no busy error, G8a verdict=1. No milestone (owner).
- Gate: build-gpu-g8b3.py (3 host tests + mutants, 25 source proofs, then the G8b-2/G8a gates on the 1987fd4 tree); full no-cache chain.

### 13.12 G8b-3 boots and G8b-3b as built (owner 2026-12-16)

- G8b-3 boot 1 (mailbox, idle after ~3 min): 0 resprings, no DeviceLost/-816/-810/busy error (SpringBoard busy 1368, longest 64 ms);
  -807 only from the idle frame count (CPU 10 of 474 = 2.1%). Mailbox active window: interval p50 29-30 / p95 68-74 ms, skipped 50%,
  late 5.3%, held 5, dropped-expired 1.
- G8b-3 boot 2: -803 at 208 s in normal use (swap 816 delivered to backboardd's GPU copy, never completed; GPU ~139 ms per frame); then
  Display Zoom restarted backboardd (254 s) and validateSwap ("verify_swap failed") refused every new swap: screen frozen.
- G8b-3b (NativeAdreno cbebefd, pin gpu-g8b3b-pin.txt; stage g8b3b, mailbox): backboardd's submits never yield (busy[12] display-exempt;
  its own switch stays bounded busy); the display prunes its 8-entry validated table when full (entries the family no longer holds),
  logs the first 8 refusals with the reason ([g8r] swap refused), and when the render server's presenter client ends it clears the
  present policy, drops the late frame, prunes, and lets a held frame go ([g8r] render server gone); an overdue swap gets a
  "[g8x] ... overdue busy" row. Pass as G8b-3; Display Zoom once after the verdict = restart test, judged from the log.

### 13.13 Owner decision (2026-12-16): present-mode comparison moved to G8c
- No fifo boot now. Mailbox vs fifo is compared at G8c (real vsync), by the numbers asked for in §13.11 (frame-interval p50/p95,
  skipped/dropped/repeated %, late/CPU-copy %; tie -> fifo).
- Default stays fifo until then: stages built after G8b-3b pass amethyst-present=fifo (G8b-3b itself boots mailbox, as built).
- After G8b-3b passes: the G8b milestone (push asked first), then the W5 plan.

### 13.14 G8b-3b boot result and the G8b-4 plan (2026-12-16; NOT BUILT, awaiting owner)
Log logs/m5-g8b3b/untagged-49b53ade (stamped, 626 s, RTC re-learned). 0 resprings, no DeviceLost/-810, no busy error.
- -803 between t=240 and 300 s (failures=1, overdue=1). The G8b-3b overdue row did NOT print: it reused the late-row budget
  (NGS_X_ROWS 32), all spent on late swaps by t~168 s. My bug; no busy/fence snapshot at the moment.
- -816 at t=379 s: no display offer and no GPU submission for 50 s while pressed 3 times; last fence 4723 submitted = retired
  (GPU idle, user side stalled, the G8b-1 shape). Busy streak longest jumped 120 ms -> 654 -> 1044 ms in t=300..420 s.
- yield 0 all boot; display-exempt 113; switch-busy 41326; ring 0. So the reservation never held anyone back: the time goes into
  the address-space switch itself (CPU table switch = drain the GPU to idle) and into in-order queueing on the one ring.
- 25 of 32 late rows show gpu=138.8 ms = the code's ceiling ("or more"); p50 4-5 ms. The display copy's GPU wait is real but
  its length above 138.8 ms is unknown.
- Mailbox: presented 1309 vs skipped-running 1316 at 300 s (half the frames skipped while the previous one runs), late 107.
- backboardd conn 5: 543244 calls, 506858 selector-6 timeouts (short polling waits: CPU spent spinning).
- Display Zoom skipped. Photos Hidden/Recently Deleted passcode bug -> backlog B-AKS (after G8/W5, with persistence/AKS).

G8b-4 (one kernel image, fifo default per §13.13, no CI):
a. Overdue row on its own budget (8), plus at that moment: the swap's fence vs retired fence, fences queued ahead and their
   owners, current table owner, whether backboardd is inside a switch drain and for how long, busy counters. -816 adds the same.
b. Switch cost row (60 s): switches, drain ms p50/p95/max, submits per switch, per process.
c. Batching: the table owner keeps the GPU for a quantum (8 ms or until its queue empties); others get busy meanwhile; the
   display process gets the next switch first (priority, not just exemption). Bounds unchanged (2 s hang, 5 s starved).
d. Widen the gpu time code past 138.8 ms (plugin, CI) -> deferred; the kernel row gives the fence-side time instead.
Later stages, by what a-b show: G8b-5 switch on the GPU itself (CP SMMU table update in the ring, no CPU drain) or one shared
GPU address space; display copy on its own higher-priority ring; then DVFS (G7f-2g) / >763 MHz.

### 13.15 G8b-4 as built (owner 2026-12-16: a + b + c of §13.14; one kernel image, fifo, no CI)
- NativeAdreno b386ddd (branch amethyst-g8b4, local; pin scripts/log/gpu-g8b4-pin.txt): NativeAdrenoTurn.h (pure C) replaces G8b-3's
  reservation in admit(): the owner keeps the GPU 8 ms (NAT_QUANTUM_US) or until the GPU is idle; the next switch goes to backboardd (display)
  first, a waiter of 50 ms (NAT_FAIR_US) before it, oldest first; only the chosen waiter drains (useVm), others answer busy (turn-wait);
  the owner yields after its quantum while a waiter is chosen. Lapse 250 ms, starved 5 s, hang 2 s (unchanged). busy[16]: [12] turn-wait,
  [13] display-first, [14] quantum-kept, [15] no-slot (G8b-3b's display-exempt is gone).
- Switch cost per process (native_adreno_turn_costs): switches, submits, log2 histogram of the GPU-idle wait each switch took over all its
  tries, longest. Row each minute: "g8b switch cost t=... <name>: switches, GPU-idle wait p50<= p95<= max ms; submits (per switch)".
- Snapshot (native_adreno_turn_snapshot): owner + for how long, drain running (who, ms), waiters (display flag, waited, drained), backboardd's
  last submit age, fences; the jobs of the last 16 submits not done (fence, process, age). Printed at an overdue swap ([g8x] ... overdue
  turn/queue, own budget 8, after the warm-up) and at -816 (g8b frozen turn/queue).
- Gate: check-g8b4-turn.c (quantum, display first, fair bound, only the chosen drains, lapse, starvation, cost, 3-process simulation: no
  starvation, display worst wait <= 40 ms) 19/19 mutants; 12 G8b-4 source proofs; G8b-3/3b/2/G8a/W4 gates; chain --no-cache.
- Stage g8b4, image boot-m5-g8b4.img, boot stamped. PASS: 0 resprings, g8a verdict=1, no -803/-810/-816, no busy hang/starved; -812 only
  reported. Phone: App Library x10 + typing through 600 s, note any freeze with its uptime.

Next, decided from the G8b-4 rows (PLAN ONLY, not built):
1. Display copy on its own high-priority GPU queue (a second ringbuffer with preemption, or the copy submitted ahead of queued app work) if
   the overdue/-816 snapshots show backboardd's job queued behind other processes' jobs, or the switch-cost rows show backboardd's waits
   dominated by other processes' drains.
2. G8b-5 only if turns + (1) are not enough: GPU-side table switching (CP SMMU table update in the ring, table mode 2, no CPU drain) or one
   shared GPU address space.
3. DVFS stays in G8e. The 138.8 ms plugin time ceiling stays (no CI).

### 13.16 G8b-4 boot result (2026-12-17, logs/m5-g8b4/untagged-37ca6265, stamped, 628 s; RTC re-learned) and the next step (NOT BUILT)
- 0 resprings, no DeviceLost/-810, no busy hang/starved. FAIL -816 at t=197 s (freeze ~25 s while in Spotlight), then -803 at t~252 s.
- Turns work: backboardd's GPU-idle wait p50/p95 <= 0.1 ms every minute (0 drains), SpringBoard p95 <= 102-205 ms (max 104 ms),
  Spotlight p95 <= 12.8 ms; longest busy streak 406 ms (G8b-3b 1044); busy totals frozen from t=180 s (switch 3077, yield 208, turn-wait 313).
- The freeze is NOT the GPU: at -816 the snapshot says owner backboardd for 21.6 s, no drain, no waiter, nothing queued, fences 3556 = 3556,
  backboardd's last submit 21 s earlier. At the -803 (swap 1475): queue empty, no waiter, backboardd's last submit 687 ms before, the swap
  delivered and never completed (the copy never submitted). User side, like G8b-1 and G8b-3b's -816.
- Before it: SpringBoard's busy count jumped 1118 -> 3364 between t~225 and 235 s (wall), its last call at 235.2 s; the driver's busy
  totals did not move, so those busy answers came from another method (deferred frees / map waits / zombie fences), not submit.
  Spotlight's last call 224.9 s, backboardd's last submit 239.6 s.
- After t=240 s almost no frames (offers 1474 -> 1520 in 6 min; [g8i] 0 intervals at 480/540 s).
- Smooth -812: 40.7% skipped (fifo). Presenter overdue row: fences "(unknown)" (the weak native_adreno_fences does not bind in the
  display archive; the GpuLive copy does).
- So §13.15's options 1 (display high-priority queue) and 2 (GPU-side switching) are NOT indicated by this data.

Proposed G8b-5 (freeze probe, kernel only, no CI):
a. Busy per selector: each connection's busy answers counted by method (which call answered busy, last time), so a burst like
   SpringBoard's 2246 names its source.
b. Freeze stacks: at -816, at an overdue swap, and when backboardd or SpringBoard makes no driver call for 5 s after being active, each of
   their threads once: run state, wait event / blocked syscall or Mach message, user PC and LR as image+offset. Bounded rows.
c. Fix: the presenter's fence numbers (strong reference through the display archive's link, or a copy published by the driver).

### 13.17 G8b-5 as built (owner 2026-12-17: a + b + c of §13.16; the LAST G8b boot)
- NativeAdreno ba74198 (amethyst-g8b5, local; pin gpu-g8b5-pin.txt): each status row keeps its latest call's method and busy answers by
  method (4 with the most); the turn snapshot's fence read retries a held driver lock 20 x 1 ms, else says "the driver lock held".
- XNU patches/xnu/amethyst-thread-dump.patch (task.c, adds only): amethyst_threads_dump(name, why) prints "[g8s]" rows: pid, thread count,
  shared cache slide, then per thread: state, block hint (port-recv, semaphore, ulock, condvar, workloop-sync, ...), priority, wait event,
  x16 (syscall), user pc (region start + offset, region size), lr, sp, up to 6 frame-pointer return addresses. Reads only, one at a time.
- Watcher: dumps backboardd + SpringBoard at -816; backboardd at each new overdue row; backboardd/SpringBoard when they called the driver,
  then made no call for 5 s while the screen was pressed ("g8b silent" row; 3 per process). 10 dumps per boot. Status and -816 rows show
  "busy ... by method sel:count@ms" and the latest call's method.
- Presenter: the overdue busy row no longer reads fences itself (the turn row does, waiting out the lock); counts overdue rows.
- Same pass and phone test as G8b-4. Afterwards, whatever the result (owner): freeze findings in the report, the freeze a G8 known issue,
  the G8b milestone if 0 resprings + no DeviceLost (KB-1 fixed), then W5, then G8c. No G8b-6 without the owner.

### 13.18 G8b-5 result (2026-12-17) and G8b closed
- Full check FAIL on -807 only: offers 2693, CPU copies 90 = refused 54 + expired 36 = 3.3% > 2%. Resprings 0, DeviceLost/-810/-816/busy
  errors 0, overdue 0, no freeze (owner). Milestone scope [g8b5-kb1] PASS -> milestone g8b-kb1-fixed (KB-1 fixed).
- Freeze probe: 3 SpringBoard silence dumps (t=187/196/206) = all threads parked (port-recv 28, parked-wq 24, condvar 24), main thread in
  its run loop's mach_msg receive: idle, not a hang. G8b-4's 21 s backboardd freeze (GPU idle, turn owned, queue empty) not reproduced.
- Known issue K-FREEZE (G8 backlog): user-side freeze, GPU idle; the G8b-5 -816 dump stays in the image line to catch it. No G8b-6 without
  the owner. The 123 key -> G8d (geometry); refused/expired CPU copies -> G8c. Next: W5, then G8c. Report REPORT-boot-m5-g8b5-2026-12-17.md.

### 13.19 G8c plan (2026-12-19; NOT BUILT, awaiting owner; budget 2 boots)
Research (1 Sonnet agent, read-only, own worktree; key facts re-checked by Opus in the disassembly):
- check-g8-binding.py PASS again on f18b4df8 / 0ca5f0ba. Vsync sender 0xfffffff005796720: 404 B, sha256 59f1a7b1dfc4…565f,
  callees memset/send wrapper/log, one caller (the forwarder 0x578b06c, called once from 0x578a8c4 in slot 346 = the swap-retire pump).
  setDisplayRefreshProperties 0xfffffff00579ebb8: 484 B, sha256 00a13a4c8f2e…a2a2, no caller, publishes IOMFBDisplayRefresh (6 numbers
  from slot 301: min/max interval in 32.32 s + mach time, step). No PAC/BTI in either; no lock taken by either.
- **Our call is wrong today (never reached: no stub panic ever happened = no vsync client ever registered).** Original call site
  0x578a8b8..c4: x1 = this+256 (vblank COUNT, ++ per vblank by 0x579662c), x2 = this+264 (vblank time), x3 = this+272 (interval, mach).
  vsyncTick passes (now, continuous time, interval). G8c passes (our own count, mach_absolute_time, interval in mach ticks).
- The sender walks the client list at +5592 and sends 6 words per client through the stored async reference (inferred
  sendAsyncResult64 with CanDrop; "dropped VBL message" on failure, no unlink). Original pacing: one send per slot-346 retire pass while
  clients exist; the vblank stamp function has no caller in the image (its platform subclass is absent). None when no client.
- At 60 Hz nothing publishes IOMFBDisplayRefresh today (registerService publishes only for sheng-vsync > 60).

Build (G8C on top of H1d, kernel + display archive only, no CI):
1. Bind both hooks only if the builder re-proves: full sha256 + length of both functions, the forwarder's single caller 0x578a8c4 in
   slot 346 (vtable entry 0x578a428), the x1/x2/x3 loads at 0x578a8b8..c0, no pac/aut/bti words. Any mismatch: builder prints -820 and
   makes no image. The panicking stubs leave the probe only in the G8C build.
2. vsyncTick: (count, mach_absolute_time(), interval); refresh properties published at sheng-vsync=60 too (G8C only).
3. [g8v] row every 60 s: clients registered/removed (selector 72), vsync sent, per-second rate min/max over windows with a client, sends
   with no client (must be 0), dropped-VBL count (log text), late ticks, refresh published once; first 3 sends logged with their args.
4. Present mode: fifo default. amethyst-present accepts `mbox` (= mailbox, same length as fifo); boot-stamped.py --present mbox swaps the
   one exact `amethyst-present=fifo` in the image (same image, same sha before stamping).
5. RTC: art_command takes amethyst_spmi_lock (bounded, same 20000 polls) around each command, unlocks on every exit; busy -> ART_BUSY ->
   verdict -160 (new; -157/-158/-159 are taken) with no guessed value; check-rtc fault "busy" + mutants (lock dropped, unlock missing).
6. Gate: G8C proofs + mutants, chain --no-cache, kernel/archive string checks; stage g8c, milestone g8c-vsync-60.

Codes: -820 binding mismatch (build, no image); -821 vsync rate outside 59-61 /s in a 60 s window with a client registered and frames
queued; -822 a vsync sent while no client is registered, or sends continuing 10 s after the last client left; -823 (new, decision)
no vsync client registered by 300 s (binding unused: honest negative, not a pass).
Pass: 60 ± 1 vsync/s while frames are queued, none when idle; frame interval p50 16.7 ± 1 ms; skipped < 5%; G8b rules (0 resprings, no
DeviceLost/-803/-816); RTC read=1.

### 13.20 G8c as built (owner 2026-12-19: decisions 1-4 as recommended; Notes if Messages asks for iMessage)
- Binding: build-native-legacy-display.py (AMETHYST_G8C=1, G8 archive) re-proves the sender (404 B, sha256 59f1a7b1…565f) and
  setDisplayRefreshProperties (484 B, 00a13a4c…a2a2), both after a ret with their prologue, the caller's loads (x1 +256 count, x2 +264
  time, x3 +272 interval), slot 346 -> forwarder -> sender, vtable slot 346 = 0x578a428, no PAC/BTI; else "G8c verdict=-820", no archive.
  The probe's stubs compiled out only in G8c.
- NativeGOPVsync.h (host test Test/check-gop-vsync.c + 12 mutants): [g8v] per 60 s (client, registrations/removals, sends, window rate
  over client time, judged with >= 50 s of client time, no-client sends, late, first registration uptime); -821 rate outside 59-61,
  -822 send with the head null, -823 never registered by 300 s. [g8v] send 1..3 args rows. Refresh published at 60 Hz ([g8v] refresh
  properties published at 60 Hz: ok|FAILED).
- Swipe window: the owner's first volume-up press (AmethystButtons: "volume up = G8c swipe-window mark") starts it at the next offered
  frame; 60 s of every offer; [g8s] row; -824 p50 bin outside 15.75-17.75 ms or skipped >= 5 %; -825 no press or < 30 intervals.
  One line `g8c verdict=N at 600 s`.
- amethyst-present=fifo in the image; `mbox` = mailbox (NativeGOPPresent.h); boot-stamped.py --present mbox swaps the one boot argument.
- RTC: art_command under amethyst_spmi_lock (lock before the guard; unlock on every exit); busy -> read=-160 (the clock field's
  clock=-160 is a different field). check-rtc: case busy + 4 mutants (27 caught).
- Stages g8c (boot 1, fifo) and g8c-mbox (boot 2): [g8b5-kb1]'s rules + the G8c rows/verdict + RTC read=1; milestone g8c-vsync-60.

### 13.21 Brown blur closed (owner, 2026-12-19, during G8c boot 1)
- Cause: Reduce Transparency (com.apple.Accessibility EnhancedBackgroundContrastEnabled) set ON by our seed since touch5
  (skip-setup-seed.py, "no blur until the GPU"). With it on, iOS draws a flat tinted stand-in for every material (the M0 "wallpaper mean").
  The owner turned it off in Settings: the real blur renders. M0/M1 closed; no metal2vulkan change needed.
- Seed: skip-setup-seed.py now writes EnhancedBackgroundContrastEnabled = False (self-check updated); takes effect with the next seed
  build (amethyst-ram-seed.yml, owner's CI run), batched with the pending Asia/Manila time zone item.
- Real blur costs GPU (blur passes per material). Measure it in the perf stage (G8e): the same swipe window with Reduce Transparency on vs
  off; until the new seed, G8c's numbers depend on what the owner's Settings toggle was at boot (it persists only for that boot: RAM Data).

### 13.22 Tearing (owner, 2026-12-19, G8c boot 1): plan, NOT BUILT
Seen: a horizontal split, the next frame above/below the previous one, with Reduce Transparency on or off.
Cause (expected since §5/§7): one scanout buffer (the GOP framebuffer), and the panel is a video-mode panel (every amethyst panel in
live.dtb is `o16u_*_dsc_vid`), so the display engine reads that buffer continuously at the panel rate while the presenter's GPU copy
writes it at an unrelated moment. No TE line, no DSI interrupt; the G8c vsync timer is software and not locked to the scan.
Options:
- A. Scan-synced copy (no new hardware writes): read the display engine's interface line/frame counter (read-only MMIO), start each GPU
  copy right after the scan passes the bottom (vertical blanking) and keep the copy ahead of the scan; also gives the real panel rate
  and a real vblank time for the vsync sender (G8c's timer can lock to it).
- B. Double buffer + flip: a second scanout buffer (1220x2712x4 = 13.2 MiB, display-reachable), copy into the hidden one, then switch the
  display engine's source address and flush; in video mode the switch latches at the next vblank by itself. The real fix, but new
  writes to display-engine registers UEFI configured (their own guard, read-back, owner approval).
Order: G8d-0 read-only survey first (with G8d's geometry survey): which panel/mode/rate is live, the interface's line and frame counter
registers (do they move, at what rate), the source-address register (does it equal our scanout buffer), the flush register, the
display SMMU route for a second buffer. Then A (G8d-1); B only if A cannot keep the copy ahead of the scan (G8d-2, own approval).
Pass: no split visible in the swipe window (owner) + [g8s]-style row of copies started outside vblank = 0 (A) or flips latched = frames (B).
- Owner decisions (2026-12-19): tearing goes into G8d: G8d-0 read-only survey (shared with the screen-size survey), G8d-1 option A
  (scanline-timed copy), G8d-2 option B (double buffer + flip) only if A cannot stay ahead, with separate approval + guard + read-back.
  G8c boot 2 stays mailbox on the same image. G8d inside the Dec 25 budget: survey + A in one build if possible (A runs only when the
  survey's counters prove usable in the same boot, else it stays off and logs why).
- Owner (2026-12-19, later): keep Reduce Transparency ON in the seed for performance until the perf stage / G8e, then re-evaluate. The seed
  change above is reverted (skip-setup-seed.py back to True, comment records the cause); M0/M1 stay closed.

### 13.23 G8c boot 1 (fifo) result, 2026-12-19 (logs/m5-g8c/untagged-36658947): g8c verdict=-823
- Vsync: refresh properties published at 60 Hz ok; NO client ever registered (selector 72 never reached the list: registered 0,
  sends 0 for 600 s) -> -823 "binding unused". The binding itself is untested, not wrong. iOS's compositor did not ask our framebuffer for
  vsync at all, so it paces itself some other way (its own timer / a different display source): research before boot 2.
- Swipe window (volume-up mark 165 s, closed 242 s): intervals 1153, p50<=24.75 ms, p95<=50 ms, max 99 ms, skipped 38.3% -> -824
  (same as the G8b-5 baseline: GPU-bound at 763 MHz; vsync pacing cannot help while no client uses it).
- G8b rules held: 0 resprings, no DeviceLost, no -803/-816/-810, map waits 0 timed out. RTC read=1, refused 0 (fix works, no -160).
  Logged only: -807 (offers 3276, CPU copies 68 = 2.1% vs 2%), -812 (36% skipped since boot). Peak 59.6 C.
- Wi-Fi: w3 self-test scan found 0 networks (-644 scan-empty) -> w4 not started; stage check FAIL on that (router reachable?).
- Bug: the swipe-window tag [g8s] collides with the old SpringBoard silent-5-s dump rows ([g8s] silent): rename the window row in the
  next build.
- Boot 2 (mailbox, same image) would repeat -823: decision 4 says boot 2 is the fix when boot 1 fails on the binding, so it waits for
  the registration research.

### 13.24 Why nobody registers for vsync (research 2026-12-19; agent notes ~/unixnu/research-g8c-vsync-2026-12-19.md, key steps re-checked by Opus)
- QuartzCore (backboardd's render server) picks its vsync source once per process: global byte 0x1f4919ed0 =
  `getenv("CA_FORCE_TIMER")` parsed with strtol base 10 (non-zero = on) OR MobileGestalt ChipID == 0x7000 / 0x8010
  (QC 0x189582620, verified). The display's vsync object copies it into bit 1 of [obj+0x39d] (ctor 0x1895c55fc, verified).
  Start 0x189510f9c (verified): bit 1 clear -> its own mach-timer display timer (stored at +0x300), never asks the framebuffer;
  bit 1 set -> framebuffer notification port kind 5 -> selector 72 kind 5 (= our +5592 list) -> our [g8v] sender.
  On the original A10 iPad (ChipID 0x8010) QC uses the framebuffer's vsync; on amethyst the ChipID differs, so it uses its timer.
  The env name is misleading (it forces the IOMFB vsync path); the polarity is the same in all uses.
- Kernel: slot 208 accepts kinds 0..5 without a property gate; IOMFBDisplayRefresh (published at 60 Hz since G8c) only sets the
  timer's period. Nothing kernel-side blocks registration.
- Ways to set the flag: (a) CA_FORCE_TIMER=1 in backboardd's environment; (b) ChipID 0x8010 (MobileGestalt-wide: many daemons
  change behaviour; no); (c) setenv in the Metal plugin's constructor (CI build, and load order vs QC's dispatch_once unknown).
  launchd's job plists come from its built-in cache (sealed root), so (a) needs a kernel hook: when /usr/libexec/backboardd is
  exec'd, append "CA_FORCE_TIMER=1" to its environment strings (exec_extract_strings, after the user's envp), boot-arg gated
  (amethyst-ca-env=1), one log row with the pid and the result.
- Risk: in framebuffer-vsync mode QC has no timer fallback: if our sender stops, the compositor stops. G8c's sender ticks
  every period while a client is registered (software timer), so it cannot stop while the system runs; -822/-821 catch gaps.

### 13.25 G8c boot 2 BUILT 2026-12-19 (owner-approved)
- amethyst-ca-env.patch (last in the series): with amethyst-ca-env=1, exactly /usr/libexec/backboardd gets CA_FORCE_TIMER=1 after its own
  environment (exec_extract_strings, accounted like an env entry; a failure fails that exec); row
  `amethyst-ca-env: /usr/libexec/backboardd gets CA_FORCE_TIMER=1 rc 0 (env N)` per exec.
- Command line 991/1000: amethyst-rtc=1 folded (the reader runs when amethyst-rtc-offset= is present; explicit amethyst-rtc=0 still wins;
  check-rtc 41 cases / 29 mutants). amethyst-present=fifo kept (absent = no present policy, not fifo).
- [g8m] swipe-window tag. Gate PASS (6 G8c2 proofs), chain --no-cache PASS (270 mutants), image ~/unixnu/boot-m5-g8c2.img sha256 7b0c9ce5…,
  17 kernel strings. Stage g8c2 (milestone g8c-vsync-60 on PASS).

### 13.26 Lag ranking accepted (owner, 2026-12-19): ~/unixnu/research-lag-ranked-2026-12-19.md
Before Dec 25, added to G8d:
- (a) Raise the GPU memory-bandwidth vote (HFI index 5 = 6.67 GB/s today, never changed). Cheap, guarded, read back: refuse on a
  bad vote/ack, log before/after, keep 763 MHz. Goal: scanout copy p50 below the 4.7 ms seen at idle in G8c boot 1.
- (b) G8d-0 read-only survey, alongside the screen-size and scanline survey:
  - CPU clock state (EPSS, read-only; Route A never sets it);
  - fence-poll time (native_adreno_wait_outer[1], plus user-side polls);
  - cache-flush counters (native_adreno_maint[]);
  - changed-area sizes (the swap-request update rect, as a distribution).
After Dec 25 (perf/G8e):
- pipeline warm-up / a prebuilt pipeline cache in the seed (CI);
- GPU clock climb 895 -> 960 -> 1050 MHz under the 70/65 C guard;
- CPU governor;
- CPU-fallback copy speedup.
Unchanged: G8d keeps screen size, 123 key, tearing (G8d-1 A / G8d-2 B), brightness/K-POWER, and the 30-min acceptance.

### 13.27 G8d perf + tearing plan (owner request 2026-12-19): PLAN ONLY, NOT BUILT, awaits owner
Research, read-only, verified by Opus where noted.
- Damage: QuartzCore calls IOMFB swap_dirty_region (0x1b63cfcb0; call site 0x189503910) on every swap.
  - The rect lands at fb+0x2b0..0x2bc with flag fb+0x2e4. In our request that is inferred +273 (x,y,w,h) and flag +325.
  - Inferred from the active-region rects at +17/+81, 64 bytes apart (= pipe stride).
  - "Non-Dirty Frames"/"Skipped Frames" stats strings exist. CA_DISABLE_DIRTY_REGIONS exists.
  - No IOSurface seed is reachable, so hashing would need a full read. Hashing is rejected: a GPU compare reads 26.5 MB, the same as the copy.
- Pipelines (Opus-checked):
  - The 1869 builds / 36.4 s are mostly the background primer: `PR made=1655`. About 214 are UI-driven.
  - Every cache sits on the RAM Data: `drv load 0 save 274`, `SC fn 0/2064 cp 0/1622 rp 0/200`, 77 MB written then lost.
  - The primer sorts its list (std::set, PrimeShaders.h:47/61), so QuartzCore/CoreUI come after MPS/MetalFX (not reached by 704 s). It starts at 90 s.
  - The designed fix is capture-on-phone: `NativeAdrenoMetal.cacheexport` → export over the UFS log → `--pipeline-pack` → `.m2vpack` imported before the device opens. It is keyed by the exact m2v+Turnip build.
  - A populated pack therefore needs CI run → capture boot → a 2nd CI run with the same m2v/Turnip.
- Upstream (asteroids, same SM7635) already has zero-copy direct scanout (`dpu-scanout=2`, GopFramebuffer NativeLegacyDisplay.cpp:43-268).
  - The display pipe fetches the compositor surface through the display SMMU bank (NativeUfs native_ufs_dpu_map).
  - The flip latches in vblank (i562: ≤5.4 ms). It is flicker-free with gpuwait (T49).
  - It is off upstream only for iPadOS 27 artifacts.
  - DPU 9.2 layout from there: MDP 0xae01000; VIG0/1 0x4000/0x6000 (SRC0 addr +0x14, stride +0x24); CTL0 0x15000 (flush +0x18).

**CI add-on run (one, optimized), patch patches/plugin/g8d-plugin.patch over g8b2:**
- P1 damage copy:
  - New wire NGP_METHOD_WAIT_SWAP2: NGPSwap + flags + ≤4 rects; NGP_VERSION bump; old kernels use the old method.
  - The copy kernel dispatches only over the rect union (16x8 tiles).
  - Full copy when: no hint, first frame, after any failed/stale completion, after a scanout change, and on every 60th frame (self-heal).
  - Audit frames (1 in 60): a compare pass counts tiles that differ OUTSIDE the hint (hint misses). Any miss → the kernel turns damage off for the boot and logs it.
- P2 skip unchanged = a valid hint with an empty rect: complete with no GPU work. No hashing (see above).
- P3 pipelines:
  - (a) Primer: ordered list, QuartzCore/CoreUI/RenderBox/SpringBoard libraries first, start at 30 s, keep waitForQuiet.
  - (b) `[g8k]` 60 s delta row: pipelines n/ms, cache hit/miss, render/compute split, primer libs done/made, pack imported y/n.
  - (c) Ship `NativeAdrenoMetal.cacheexport` so this boot captures the cache. The export runs only after 540 s idle; int-245: an export halves the frame rate while it scans.
  - (d) After that boot (after Dec 25): CI run 2 with `--pipeline-pack` from the capture, same m2v/Turnip build.
- P4 NGP_METHOD_COMPLETE_SWAP2: the plugin returns bytes copied, tiles copied, audit misses and frames skipped, on top of the G8b-2 timing.

**Kernel, same G8d image:**
- K1 hint:
  - validateSwap reads +273/+325; the first 16 swaps log raw words +260..+330 (offset proof).
  - The hint is used only if flag ∈ {0,1} and the rect lies inside the surface.
  - Rects are unioned over dropped/replaced swaps (mailbox/expiry).
  - `[g8y]` row every 60 s: frames full/partial/skipped, MB copied, MB a full copy would have cost, the boot's total GB (the "87 GB" baseline = offers × 26.5 MB), audit misses, hint off y/n.
- K2 bandwidth vote:
  - `amethyst-gpu-bw=<index>`: 6 = 8.17 GB/s, 7 = 18.6 GB/s; today index 5 = 6.67.
  - Applied inside gpuVote, so the thermal guard and every re-vote keep it.
  - A/B in one boot: table bandwidth until 300 s, then the raised index.
  - Guard: the HFI blocking ack; a failed or late ack reverts to the table index and logs.
  - Read back: the ack status plus native_gpu_perf_vote in a `[g8y] bw` row; the effect shows as [g8t] copy p50 before/after.
- K3 G8d-0 survey, read-only:
  - CPU: EPSS DOMAIN_STATE/LUT/PERF_STATE from CpuFreqProbe's read-only stage (0x17d91000/2000/3000).
  - Display (MDP window 0xae01000, uncached, reads only):
    - VIG0/1 SRC0 address vs our scanout PA; CTL0 flush.
    - INTF_0..3 TIMING_ENGINE_EN 0x0, FRAME_COUNT 0xAC, LINE_COUNT 0xB0 (DPU layout, survey proves which one moves). From these: rate, lines/frame, frame period.
  - GPU counters: native_adreno_wait_outer[] (fence-poll time), native_adreno_maint[] (cache-flush counters).
  - Damage: rect size distribution (from K1).
  - Plus the G8d geometry survey.
  - The IO allowlist grows exactly by these windows.
- K4 option A, scanline-timed copy: on only if K3 proves the counter usable in the same boot (monotonic, wraps at a plausible line count, 59-61 or 119-121 Hz).
  - waitSwap holds the hand-off ≤ 8 ms until the scan is outside the damage band for the copy's expected time.
  - It logs the scan line at hand-off and at completion: copies that overlapped the scan band.
  - Limit: the copy shares the in-order GPU ring, so its start is not fully controllable; the row shows how often A fails.
- Command line: 991/1000. A stage preset carries the new defaults: `amethyst-stage=g8d` implies damage=1, survey=1, scan-A=1 and gpu-bw=7 after 300 s. Explicit args win.
**Gates:** host tests for the wire, union, audit, hint plausibility and the A window, with mutants; G8d proofs in the builder (the BW vote is the only new store: the HFI command and its doorbell, as gpuVote does today); chain --no-cache.
**Pass (G8d perf):**
- `[g8y]` total GB ≥ 50% below the full-copy baseline, with audit misses 0;
- no tear in the swipe window (owner), and A overlaps ≤ 5% when A runs;
- the BW ack is OK and the [g8t] copy p50 before/after is reported;
- `[g8k]` shows the primer reaching QuartzCore by 300 s;
- the G8c rules hold (0 resprings, no DeviceLost/-803/-816).
**Not in G8d:**
- populated pipeline pack (CI run 2, after a capture boot);
- zero-copy direct scanout (= option B's better form, G8e, own approval: display SMMU bank + pipe source writes);
- real-descriptor warm-up from the R journal;
- `out->reserved=0` re-import (import p95 0.2 ms: Nah).
- Owner decisions (2026-12-19): (1) bandwidth index 7 (18.6 GB/s) at 300 s; refused/reverted without the ack, read back, temperatures
  watched (70/65 C guard stays). (2) Cache export at the end of boot 1 (after 540 s idle). (3) Boot 1 = perf/tearing + survey; boot 2 =
  screen size, 123, brightness/K-POWER, 30-min acceptance. (4) Zero-copy scanout -> G8e, own approval. One CI run only. Build only after
  G8c boot 2 (g8c2) is pulled and evaluated.

### 13.28 123 key -> G8d boot 2 (owner clue 2026-12-20): PLAN ONLY, NOT BUILT

Owner clue: tapping 123 turns shift off (iOS takes the key and starts the plane switch), but the number plane never appears. It is not a
hit-test or geometry miss. Look at the keyboard processes (kbd, InputUI, the app's TextInput) around the tap.

What the kernel logs already show (read 2026-12-20, m5-g8c, m5-g8c2, m5-wifi-w5b):
- kbd starts and spawns InputUI on first keyboard use (g8c2 207 s, g8c 216 s). After that there are no rows from either process:
  no crash, no exit, no sandbox denial, no MIG denial.
- W5b: the sandbox refused InputUI's GPU opens (InputUI 46 opens, 45 refused, macf 1, e00002e2: iokit-open-user-client
  AGXDeviceUserClient). Its Metal device failed with "no-cachedir device: Vulkan(VkResultCode(-3))". InputUI also had file-write-create
  denials (Saved Application State, /private/var/mobile/tmp/m2v) and a user-preference-write denial.
  In g8c/g8c2, InputUI never opened the GPU.
- Swiping an app away from the switcher is followed by runningboardd "SBSUIUserSwipedToKillAction InputUI timeout" (g8c2 530 s, w5b 636 s):
  SpringBoard waits on InputUI and times it out. This may be a second sign that InputUI does not answer.
- The kernel log cannot show the keyboard's own os_log errors (layout or plane load, missing resource). Only kernel-visible failures can be
  logged without a CI run.

Proposed for G8d boot 2 (kernel only, keyed on amethyst-stage=g8d2, no new boot-arg bytes):
- K1 failed lookups: one row per (process, path) when kbd, InputUI or the foreground app gets ENOENT/EACCES/EPERM on a path containing
  Keyboard, TextInput, KB, InputUI or .car. Limited to the first 96 rows, then a total.
- K2 IOSurface and GPU refusals from kbd and InputUI, with size and format (does the new plane fail to get a surface?).
- K3 a 5 s window after each bottom-row tap: rows from K1/K2, sandbox and MIG denials, and exits, stamped with ms since the tap. This needs
  the bottom-row tap phase log (touch-pos=2 logic) turned on by the stage, not by a boot argument.
- K4 the openers row also reports InputUI and kbd when they open nothing.
Phone A/B on boot 1 or 2 (no commands): try 123 in Notes, Spotlight and Safari, in portrait and landscape; also try the emoji/globe key.
If the emoji plane appears but 123 does not, the fault is in loading the number layout; if no plane change appears, it is in drawing a new plane.

### 13.29 G8d boot 1 result (2026-12-20) and the G8d boot 2 plan: PLAN ONLY, NOT BUILT, owner decisions D1-D5 open

Boot 1 (log ~/unixnu/logs/m5-g8d/untagged-3f3b62f9, image c38864e3, pulled at ~935 s): check FAIL, no milestone. Owner: tearing
mostly gone; 0.5-1.5 s freezes after 300 s; 123 still shows no number plane.

Why the check failed (all four reasons understood):
1. My bug: ags_name() stores the stage upper case ("G8D"); g8dStage() and g7hTrust compare lower case "g8d". So the bandwidth raise
   never ran (no [g8y] bw rows at all), and the add-on check expected 8 files and saw 9 -> g7f0 -215. The host tests never ran the
   stage name through ags_name. Fix: compare against ags_name's output, plus a host case through ags_name.
2. -825 (no swipe window): the g8c2 rules came along, but boot 1 asked for no swipe test (volume up came only at 798 s).
3. -816 at 901 s: "frozen" while the display was off (powerstate0 at 880.9 s). The judge must pause while iOS has the display off.
4. -807: CPU copies 80/2753 = 2.9% (> 2%). They come from the 40 expired/late GPU copies (below).

Findings:
- Damage hint: wrong layout. Request bytes +256..+335 were zero in all 16 sampled requests; hints none=4989, ok=0. Every frame stayed
  a full copy (shadow mode, 35.6 GB copied in 780 s). Nothing was audited or trusted, so nothing could go wrong on screen.
- Freezes = the primer. All 30 late swaps of 100-624 ms fall at uptime 176-499 s. The worst (300-624 ms) fall at 314-499 s, while the
  primer went from 358 to 861 pipelines. After the primer stopped (530 s) there were no more late swaps. The bandwidth was never raised,
  so it is not the cause. Fence waits: 65 s in total by 780 s, longest 258 ms.
- [g8k]: pipeline cache hit=0 all boot (miss 2038, driver loads 0). Primer 37/155 libraries, 861 pipelines, stopped as designed.
- Cache export: nothing arrived. Header export_bytes=0, export_below=0 (no export region?), no [export] row, and the plugin's
  0x69xx export markers are not logged. So boot 2 cannot start from this export.
- Survey: panel INTF1 counts 120 frames/s (the panel runs at 120 Hz; we present at 60). The line counter moves (0..2711) and the tear
  check is off, so option A (scanline-timed copy) is feasible. VIG0 scans out the console buffer e3940000, stride 4880 (1220 px).
  CPU clusters: d1/d2 at their top (2400/2496 MHz); d0 1017 MHz at 120 s, 1593 MHz at 420 s (top 1804).
- Lock (K-POWER): power+vol-up makes iOS ask the display for powerstate0 (798.9 s, 880.9 s) and powerstate1 (812.4 s, 914.0 s)
  ("request_power_change second_external 0 powerstateN"). A plain power tap (807 s, 840 s) produced no request. Nothing acts on the
  request: the panel stays powered, backboardd draws black and our timer is still drawn over it.
- 123: boot 1 has no kbd/InputUI rows at all (no GPU opens or denials). The section 13.28 probe is still needed.

G8d boot 2 (stage g8d2):
- B0 fixes: stage case (bandwidth raise at 300 s, add-on file count), -816 pauses while the display is off, no -825 forbid. Keep -807
  but count CPU copies after the primer's stop only, or D4 decides.
- B1 lock: hook the display power request. powerstate0 -> panel off through the existing DCS path (0x28 display off, then 0x10 sleep in)
  and the presenter idles; our timer overlay is not drawn while off. powerstate1 -> 0x11, 120 ms, 0x29, and a full redraw. Each step is
  read back and logged; if a DCS send fails, fall back to black + overlay off. (D1)
- B2 brightness: log iOS brightness requests and map them to DCS 0x51 (existing path), clamped, logged. (D1)
- B3 screen size: section 13.5 (iPadOS layout on the 1220x2712 20:9 panel, touch matched). (D2: which of 13.5's options)
- B4 123: section 13.28 K1-K4.
- B5 GPU 895 MHz step: after the bandwidth raise is acked (300 s), vote 895 MHz at 360 s. The 70/65 C guard drops to 763/510;
  refused = back to 763 and logged.
- B6 Reduce Motion in the seed (Accessibility ReduceMotion on in the seed Data; owner wants it).
- B7 cache: no export arrived, so nothing to bake in. Boot 2 logs the export markers and the [export] row to find out why. (D3)
- B8 damage: dump the request at +0..+512 for 16 swaps to find the real dirty rectangle, or drop the kernel hint and let the plugin
  compare (CI). (D5)
- Primer freezes (D4): (a) kernel only: the primer keeps running and freezes stay until ~530 s; (b) a CI run: the primer compiles only
  while the UI has been idle for 5 s and no frame is queued, which also gets the export fixed in the same run.

### 13.30 G8d boot 2 as built (2026-12-20; owner D1-D5, B6 dropped; CI run 50611368170 adopted)
- B0: `ags_stage_is` (case-insensitive prefix; boot 1 compared "G8D" with "g8d": no bw raise, g7f0 -215). -816 and the silent rows rest
  while iOS has the display off (re-arm after the wake); the screen line is not drawn while off. -825 is not judged in [g8d2]. -807 unchanged.
- B1 lock: NativeLegacyDisplay owns slot 229 (`requestPowerChange(state,arg)`; the builder proves the original's gated (state,arg) body and
  that the override calls original 229 only). It records the state, asks the panel (thread call), then runs the original. Panel off = DCS 28
  (checked) then 10 + 120 ms; a failed 28 sends nothing more (panel lit, screen black). On = 11, 120 ms, 29; one retry after 50 ms; then
  the level again. Rows `[g8l]`.
- B2 brightness: AmethystPanel + AmethystBacklight in the touch archive (AMETHYST_G8D2), class registered in a preModLoad/postModLoad
  window (Route A has no OSKextRegisterBoardClasses), started by amethyst-stage=g8d2 in mode 3 (no boot arg). Write guard: DSI0 version
  read, ctrl enabled + video mode, active-v sane, else read only (-95). Level 0 = minimum 8; no levels while off. `[g8l] level` rows.
- B3 screen: boot 1 composed 1220x2712 (metal2vulkan texture rows) = the panel, published at scale 2 (610x1356 pt). Option (a) is
  therefore already in effect: nothing stretched; the right-edge keyboard crop is iPadOS laying out below its 744 pt minimum width, not a
  mode mismatch. No change in boot 2; next step needs an owner decision (publish scale 1 = 1220 pt wide, tiny UI; or (b) letterbox).
- B4 123: K1+K3 = amethyst-lookup-watch.patch (namei error exit, weak hook) + AmethystLookupWatch.c: `[g8n] lookup <proc> err <e> +<ms>
  since press: <path>` for Keyboard/TextInput/KB/InputUI/.car paths, 96 distinct rows, counts every 60 s. K2/K4: the refused-openers row.
- B5: 895 MHz (perf 7, vote 01400907, dep 0fffc9ff, bw row 7) once at 360 s after the acked raise; refused = re-vote 763/bw 7; guard 70 C ->
  510, cooled -> 763 (never 895 again). `[g8y] climb` row; `climb N` in the 60 s bw row.
- B7: export refusals logged with the code (`[g8k] export refused`, `why=` bits in [export]); crash/GPU diag rounds use the upper half and
  never own the region; the plugin export always the lower half; the shutdown flush header carries export/diag fields; marker at=1560.
- B8: `[g8y] hint N +0..+192` (request bytes 0..255) and `fb+2a0` (display object +0x2a0..+0x2ef, where swap_dirty_region stores the rect).
- Plugin (CI): primer compiles only after 5 s without UI commits; export time from the marker.
