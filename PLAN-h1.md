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
