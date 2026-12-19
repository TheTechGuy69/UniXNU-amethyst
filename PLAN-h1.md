# H1: hardware buttons + real power-off / restart (2026-12-17)

Owner: build H1 next, one image, real power-off/restart proof; Safari GPU Process Feature Flags test rides along.

## What was wrong
- PSCI SYSTEM_OFF / SYSTEM_RESET are already wired (drivers/ArmDTPlatform dd969fc, ArmDTPlatform::haltRestart) but were never reached.
- G7c power-off (logs/m5-gpu-g7c, 2026-11-28): launchd `reboot(2)` with 0x8 (RB_HALT), then `vfs_unmountall(nonsystem)` unmounted `/`
  (this port's Route A root carries neither MNT_ROOTFS nor MNTK_SYSTEM, so the stock skip misses it), and launchd faulted at once on
  its shared cache (`amethyst-exc: pid 1 (launchd) ... sig 10`, instruction abort). The halt never got to the platform.

## H1 image (stage h1, build-gpu-h1.py, ~/unixnu/verify-h1/build-h1.sh)
- `patches/xnu/amethyst-halt-root.patch` (last in the series):
  - the non-system pass skips a mount on "/" that lacks MNT_ROOTFS and MNTK_SYSTEM (it is unmounted in the final pass, as a real root);
  - with amethyst-log-preflush=1, one row `amethyst-halt: unmounts and buffers done, howto 0x..: calling the platform for ...` and a
    log flush right before host_reboot, so the pull after the power-on shows the end.
- Buttons (AMETHYST_H1=1 adds scripts/log/AmethystButtons.cpp to the touch archive; amethyst-buttons=1):
  - SPMI observer reads every 10 ms, read-only: PMK8550 PON (ppid 0x013, RT_STS bit 7 power, bit 6 volume down) and volume up
    (PMXR2230 GPIO6, ppid 0x18d, active low);
  - reported through NativeHidInput's report 2 (Consumer Power / Volume Increment / Volume Decrement), two-sample debounce;
  - stops on the first SPMI read error; logs the first 32 raw status changes.
  - The Wi-Fi SPMI users use other APIDs (own observer channels).
- Boot args: amethyst-touch-pos=2 out (123 -> G8d), amethyst-buttons=1 in, amethyst-webkit-lc=1 kept. About 987/1000 bytes.

## Runs (same image, no rebuild)
- Run A: volume up, volume down (volume HUD), power (screen locks; press again to wake); Safari with the GPU Process feature flags off;
  then Settings > General > Shut Down. Pass: the phone goes dark and stays off until the power button; pull from Android.
- Run B: AssistiveTouch > Device > More > Restart. Pass: the phone restarts by itself (into its normal OS); pull.
- Check (both): button rows (run A), "unmount(1) / skipped (amethyst...)", "amethyst-halt: ..." present; no launchd exception, no
  "Halt/Restart Timed Out", no panic. Milestone h1-power-buttons after both runs pass.

## Risks
- The power button locks the screen: the display's sleep/wake path is untested on this port. If the screen stays black after a
  second press, holding power ~10 s forces a PMIC reset (that run then proves buttons only).
- A shutdown notification of our own drivers (GPU, Wi-Fi) could stall: PEHaltRestart's 30 s timer would panic ("Halt/Restart Timed
  Out", forbidden row); the flushed log shows the last stage reached.

## Run A result (2026-12-18, logs/m5-h1/untagged-337604fd): check FAIL, no milestone
- Buttons: the driver started (pon APID 3, GPIO APID 31), first raw read pon=10 gpio=01 at 43 s (nothing pressed: bit 4 set, gen-3
  power bit 7 and volume-down bit 6 clear; volume-up GPIO high = released). At 105.39 s one read came back status 0x09 (done + dropped)
  and the driver stopped by design ("No repeated commands"). Wi-Fi W2's S1J read failed at the same instant ("stopped at s1j").
  Cause: two threads issued SPMI observer commands at once (buttons every 10 ms, Wi-Fi bring-up). No press reached the driver
  (it was dead before the home screen was used); the HID path is untested, the bit layout still unconfirmed.
- Shut Down: launchd teardown 3019 ms, `reboot(2)` 0x8 at 252.02 s, the entry flush wrote. Nothing after that reached disk: the
  next flush point is the H1 row right before the platform call, so the stop is somewhere from vfs_unmountall to PSCI (or PSCI
  returned). The frozen on-screen timer proves little: the kernel timer is drawn into frames and backboardd was gone.

## H1b (proposed, one image, same runs)
1. One SPMI lock for every command (AmethystSpmiRead.h read8 and AmethystSpmiWrite.h write8: buttons, W0-W2 reads, N3b/W1 writes),
   bounded wait (busy -> no command issued, -16).
2. Buttons keep polling through transient errors (dropped / timeout / busy): log the first 4 errors, stop only after 100 in a row or
   on a denied status (bit 2). Raw rows stay (32).
3. Shutdown trail: a row + log flush before each step of reboot_kernel (process-exit notification, proc_shutdown x2, unmount x2,
   buffers, if_down_all), in PEHaltRestart before handlePlatformHaltRestart (driver power-off notices: GPU, Wi-Fi, display) and
   before / after the platform haltRestart (so "PSCI SYSTEM_OFF returned N" reaches disk). Also halt_log_enter steps print (no flush).
4. If SYSTEM_OFF / SYSTEM_RESET returns: log the PSCI result and PSCI_FEATURES(SYSTEM_OFF/RESET/RESET2) + PSCI_VERSION, then spin
   (no fallback writes in H1b). The Qualcomm PS_HOLD path (PMIC PON reset-type config + drop PS_HOLD) needs register facts this repo
   does not have (gen-3 PMK8550 PON lives in TZ-owned blocks on Linux, which only calls PSCI): plan it only if H1b shows PSCI returns.

## H1b built (2026-12-19, owner-approved as proposed)
- patches/xnu/amethyst-halt-trail.patch (after amethyst-halt-root.patch): `amethyst-halt: step <name>` + flush before process-exit
  notice, proc_shutdown x2, sync, root-unmount notice, unmount x2, DEXT notice, buffers, network-down; `power-off-notices` before
  handlePlatformHaltRestart; `psci version .. features off/reset/reset2` then `platform-call` before haltRestart and
  `platform-returned rc` after it; `timeout-30s` before the "Halt/Restart Timed Out" panic; `slow <step> N ms` for halt_log steps
  >= 100 ms. All only with amethyst-log-preflush=1. BootLog preflush cap 4 -> 24.
- AmethystSpmiRead.h / AmethystSpmiWrite.h: one weak `amethyst_spmi_busy` lock around every command (bounded 20000 polls, busy = no
  command, -16 / AN3B_TIMEOUT). AmethystButtons.h `amethyst_buttons_error`: keep polling on dropped/failed/timeout/busy, stop on
  denied or 100 in a row; first 4 errors logged; a stop releases held keys.
- check-buttons-spmi.c now runs in the gate with 8 mutants. Stage h1b; run B adds one volume press so both runs share the rows.

## H1b run A result (2026-12-19, logs/m5-h1b/untagged-384f475f): check FAIL, no milestone
- Buttons PASS at the driver: 0 read errors in 410 s (the lock held), every press seen and reported: volume up = GPIO6 00 -> report 04,
  volume down = PON 0x50 (bit 6) -> 08, power = PON 0x90 (bit 7) -> 02; idle PON 0x10 (bit 4 always set). Bit layout confirmed.
- Shutdown: reboot(2) 0x8 at 409.61 s, steps through process-exit-notice .. unmount-1 (/private/var etc. unmounted, both "/" skipped),
  dext-notice, proc-shutdown-2 ("Killing all processes"), `step unmount-2` flushed at 409.86 s, then nothing. The next row (`buffers`)
  never reached disk: the stop is inside vfs_unmountall(FALSE) (dounmount MNT_FORCE of this port's "/", "/dev", the real root).
  Its busy loop retries after 1+2+4+8+16+32 s = 63 s; its own rows ("Unmount of / failed (16)") are printed, never flushed.

## H1c (proposed): one rebuild, same runs
1. Final pass rows + flush: before and after each dounmount (mount name, fs type, MNT_ROOTFS, error) and before each busy retry.
2. Bound the final pass on this port: one busy retry (1 s) instead of six (63 s), then continue to buffers / network / PSCI.
   /private/var (the only persistent data) is already unmounted in the first pass. With amethyst-log-preflush=1 only.
3. BootLog flush cap 24 -> 48 (per-mount rows).

## H1c built (2026-12-19, owner-approved)
Owner, run A of H1b: volume presses reach iOS (Control Center slider animates; level and HUD unchanged = no audio route, audio stage),
power does nothing; after Shut Down the screen froze, power held at ~60 s.
- patches/xnu/amethyst-halt-final.patch: final pass `amethyst-halt: final unmount <name> (<fs>) rootfs r system s` + flush before each
  dounmount, `final unmount done <name> error e` + flush after (mount not read after), `final pass busy (n), one retry in 1 s`, then
  `still busy ... continuing` instead of the 63 s ladder. BootLog flush cap 48.
- Power: report 2 already sends Consumer Power 0x30 from a Built-In device (sheng-touch-hid=1 combined device), whose primary usage is
  the Generic Desktop keyboard; iOS took Menu and volume from it but not Power. ShengHidInput 0003 (AMETHYST_H1C only, own pinned hash):
  with amethyst-buttons=2 the buttons move to a separate device whose primary usage is Consumer Control (0x0C/0x01), Built-In, transport
  SPMI, report 4 (Power, Volume Increment, Volume Decrement); never touch-enabled; it alone owns the button sink. Rows:
  `amethyst-home: buttons device init/attached/running`, `buttons report N id/bits rc` (24), `amethyst-hid: dispatched keyboard N page
  usage down driver` (first 24 keyboard events any wrapped driver dispatches = what left the kernel for backboardd; the dispatch
  wrapper now also wraps the button device's driver when its dispatch is the same original).
- If power still does nothing with `page 0xc usage 0x30` dispatched from the button device's driver, the next suspect is backboardd's
  sender check (needs a user-space look), not the kernel path.

## H1c run A result (2026-12-19, logs/m5-h1c/untagged-339c010a): check FAIL, no milestone
- Shutdown: the final pass unmounted this port's "/" (apfs, rootfs 0) in 251 ms, error 0, and /dev (devfs) error 0, then started the
  real root "/" (apfs, MNT_ROOTFS 1) at 200.457 s and never returned: no "final unmount done" row, phone stayed on (owner). The hang is
  in dounmount(MNT_FORCE) of the MNT_ROOTFS mount, not a busy retry.
- Buttons: the separate device started (init/attached/running 1), every press became a report 4 accepted with rc 0 (vol+ 0x402,
  vol- 0x404), its driver (AppleUserHIDEventService) got the dispatch wrapper, but no keyboard event was dispatched (0 rows) and iOS
  reacted to nothing: volume no longer moves the Control Center slider (it did from report 2), power still nothing. The Consumer Control
  device is a step back. Home presses (report 2, combined device) still rc 0; that driver was never wrapped (wrapped on first touch).

## H1d built (2026-12-19, owner-approved)
- patches/xnu/amethyst-halt-rootskip.patch: in the final pass the MNT_ROOTFS mount is left mounted (preflush on only):
  `amethyst-halt: final unmount of the root / (apfs) skipped: mnt_flag 0x.. rdonly r`; if rdonly is 0 it is synced (MNT_WAIT) first and
  `is READ-WRITE: synced ... rc` is printed (owner wants that reported). The pass then goes on to buffers, network, PSCI.
- Buttons back on report 2 (amethyst-buttons=1). ShengHidInput 0003 stays (split off); its keyboard dispatch rows now cover the combined
  device (wrapped on first touch), so the pull shows whether page 0xc usage 0x30 leaves the kernel.
- Lock-button research (iPadOS 17.7.11 shared cache, strings only): backboardd tags every HID event with a BKSHIDEventSenderDescriptor
  (hardwareType, associatedDisplay, authenticated, primaryPage, primaryUsage, senderID) and SpringBoard consumes button presses through
  dispatching predicates built from sender descriptors (consumeLockButton*WithPriority, SBHardwareButtonService). Which primary
  page/usage or authenticated flag the lock predicate needs is not readable from strings: no fix in H1d (owner: only if clear). The
  separate Consumer Control device also produced no events at all in H1c (event driver side), so it is not usable for that test yet.
  Power-lock stays a known issue (K-POWER); H1 is judged on shutdown + restart.

## H1d run A (2026-12-19, logs/m5-h1d/untagged-4d21114d): check PASS, phone powered off by itself (owner)
- Final pass: this port's / (apfs) error 0, /dev error 0, real root skipped with mnt_flag 0x1480d001 rdonly 1 (no sync needed), buffers,
  network-down, PSCI version 0x10001 (1.1; features rows read 0x0 for off/reset/reset2), platform-call type 0 at 205.34 s = last row;
  no platform-returned: PSCI SYSTEM_OFF works. No PS_HOLD path needed.
- Buttons: volume works again (owner). All 20 keyboard rows come from the one combined-device driver: vol+ 0xe9, vol- 0xea, Home 0x40,
  and Power page 0xc usage 0x30 down 1 / down 0 at 177.0 s. Power leaves the kernel like volume and Home; iOS drops it after that
  (backboardd/SpringBoard sender predicate) = K-POWER, user-space, known issue.
- Run B (one volume press + Restart) still to do.

## RTC read=-155 on every H1 boot (owner asked, 2026-12-19)
- Every boot from W1b..W5b: control=80 read=1. Every boot from H1 on (h1, h1b, h1c, h1d): control=01 read=-155 ("disabled"), raw 0,
  same APIDs 94/516. H1 is when AmethystButtons polling started.
- H1d timing: button polling thread starts 66.384 s, its first PON/GPIO reads 66.397 s, the RTC read finishes 66.401 s. The RTC reader
  (AmethystRtc.h art_command) drives the SPMI observer directly and does NOT take amethyst_spmi_lock (H1b added it to read8 and the Wi-Fi
  write path only). control=01 is a button-register-shaped value: the RTC read collided with button polling, the RTC is not disabled.
- Fix (small, with G8c): the RTC sequence takes amethyst_spmi_lock for each command and releases it (same bounded wait; busy = a new
  -157 "busy", never a guess), plus a check-rtc fault mode for the busy lock.

## K-POWER update (owner, 2026-12-19): iOS does receive Power
- Power + volume up shows "slide to power off": backboardd/SpringBoard accept our Consumer Power 0x30 (it is not a sender/usage filter).
- H1d single press: one down at 176.993 s, one up at 177.080 s (87 ms), raw PMIC rows one change each way: no bounce, no repeat, no
  timing problem. Nothing display-related logged after it (no display power-state or brightness request reached our driver's rows).
- Likely: a single press means "lock = turn the display off", which iOS does through the display/backlight path (display power state and
  brightness on the framebuffer service), which this port does not implement: so the press is taken and nothing visible happens.
- Plan (with G8d brightness, same build): log every display power-state / brightness / property request backboardd sends to our display
  driver (first N, with values); then map display-off to panel off (backlight 0 / DCS display off) and display-on back. If no request
  arrives at all, the gap is earlier (a missing backlight service backboardd looks up) and the log says which lookup fails.
