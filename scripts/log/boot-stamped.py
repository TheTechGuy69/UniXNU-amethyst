#!/usr/bin/env python3
"""Stamp the PC's UTC time into a boot image's amethyst-epoch argument and boot it (PLAN-gpu-G6.md section 14).

The stamp is the time the kernel should set: the moment `fastboot boot` is started plus --boot-delay, the estimated seconds from there to the
kernel's clock thread (sending the image, the loader, XNU's first seconds). The kernel cannot measure that: its uptime counts from power-on.
Calibrate: compare the "UTC HH-MM-SS SET" line on the phone's screen with the PC's UTC clock and add the difference to --boot-delay.

`fastboot boot --cmdline` cannot reach XNU: the loader takes its arguments only from unixnu.toml inside the image. The image therefore carries the
fixed-width placeholder amethyst-epoch=0000000000; this tool writes a copy with that one value replaced (same length, so the FAT volume inside is
otherwise unchanged), waits until the stamped second arrives and then runs `fastboot boot` on the copy. The original is never changed.
The copy contains the same private files as the original (trust bundle): it stays in ~/unixnu/stamped/, never share it.

Unstamped boots with the learned RTC offset (2026-11-28): --offset fills the image's amethyst-rtc-offset=0000000000-0000000000 placeholder (same
fixed width) with ~/unixnu/rtc-offset.txt (written by rtc-learn.py from a stamped boot's log) and leaves amethyst-epoch at zero, so the kernel sets
the clock from offset + the RTC counter. An image without that placeholder is refused.

Restart check (2026-12-02, G7f-0 booted with the clock 2 d 21 h slow): the RTC restarted after the offset was learned and had counted 115836 s,
past the learned floor 16965, so the kernel took offset + counter as the time. The floor alone only catches a restart until the new counter
climbs past it. --offset therefore raises the floor in the copy to the counter an RTC that did NOT restart must show at least: now - offset -
RESTART_SLACK (the kernel reads the counter about 40 s after fastboot boot, so a running RTC is always above it). A restarted RTC reads less
(it counts from the restart, which is after the learn), the kernel refuses it (-158, clock not set, "the RTC restarted") instead of setting
a wrong time; then boot once stamped (boot-stamped.py IMAGE), pull, rtc-learn.py LOG --save. Works with every image that has the placeholder.

Usage: boot-stamped.py IMAGE [--lead S] [--boot-delay S]   phone in fastboot: stamp start + delay, wait for start (now + lead), boot
       boot-stamped.py IMAGE --stamp-only EPOCH --out FILE      write the copy only (no fastboot call at all)
       boot-stamped.py IMAGE --offset [--out FILE]               fill the learned offset; boot it (phone in fastboot), or with --out only write it"""
import argparse, gzip, struct, subprocess, sys, time, zlib
from pathlib import Path

KEY = b'amethyst-epoch='
PLACEHOLDER = KEY + b'0000000000'
PAGE = 4096
OUTDIR = Path.home() / 'unixnu/stamped'


OFFSET_KEY = b'amethyst-rtc-offset='
OFFSET_PLACEHOLDER = OFFSET_KEY + b'0000000000-0000000000'
RESTART_SLACK = 300   # seconds of RTC drift / host clock error tolerated before a running RTC would be taken for a restarted one
SAVED_OFFSET = Path(__import__('os').environ.get('RTC_OFFSET_FILE', Path.home() / 'unixnu/rtc-offset.txt'))   # the variable is for tests


def stamp(image, epoch, extra=()):
    """The image's bytes with amethyst-epoch=<epoch>; fails unless the layout and the one placeholder are exactly as expected."""
    if not 10**9 <= epoch < 10**10:
        raise SystemExit(f'boot-stamped: {epoch} is not a ten-digit Unix time')
    return fill(image, PLACEHOLDER, KEY + b'%010d' % epoch, extra)


def learned_offset():
    if not SAVED_OFFSET.exists():
        raise SystemExit(f'boot-stamped: {SAVED_OFFSET} is missing: boot once with boot-stamped.py, pull the log, run rtc-learn.py LOG --save')
    line = SAVED_OFFSET.read_text().splitlines()[0].encode()
    if len(line) != len(OFFSET_PLACEHOLDER) or not line.startswith(OFFSET_KEY) or line == OFFSET_PLACEHOLDER or \
            not line[len(OFFSET_KEY):len(OFFSET_KEY) + 10].isdigit() or line[len(OFFSET_KEY) + 10:len(OFFSET_KEY) + 11] != b'-' or \
            not line[len(OFFSET_KEY) + 11:].isdigit():
        raise SystemExit(f'boot-stamped: {SAVED_OFFSET} does not hold amethyst-rtc-offset=OOOOOOOOOO-FFFFFFFFFF')
    return line


def raise_floor(value, now):
    """The saved OOOOOOOOOO-FFFFFFFFFF with the floor raised to now - offset - RESTART_SLACK (never lowered): see the restart check above."""
    head = len(OFFSET_KEY)
    offset, floor = int(value[head:head + 10]), int(value[head + 11:])
    least = int(now) - offset - RESTART_SLACK
    if least >= 2**32:
        raise SystemExit('boot-stamped: the saved offset is too old for a ten-digit floor; boot stamped and run rtc-learn.py --save')
    new = max(floor, least)
    return OFFSET_KEY + b'%010d-%010d' % (offset, new), floor, new


def fill(image, placeholder, value, extra=()):
    """The image's bytes with the one `placeholder` replaced by `value` (same length): the FAT volume inside is otherwise unchanged."""
    assert len(placeholder) == len(value)
    d = Path(image).read_bytes()
    if d[:8] != b'ANDROID!' or struct.unpack_from('<I', d, 40)[0] != 4:
        raise SystemExit('boot-stamped: not an Android boot image of header version 4')
    size, ramdisk = struct.unpack_from('<II', d, 8)
    if ramdisk:
        raise SystemExit('boot-stamped: unexpected ramdisk')
    padded = lambda n: (n + PAGE - 1) // PAGE * PAGE
    kernel, rest = d[PAGE:PAGE + size], d[PAGE + padded(size):]
    z = zlib.decompressobj(31)
    raw = bytearray(z.decompress(kernel))
    if not z.eof:
        raise SystemExit('boot-stamped: the kernel is not one gzip stream')
    appended = z.unused_data                                   # the device tree after the stream
    key = placeholder.split(b'=')[0] + b'='
    at = raw.find(placeholder)
    # the epoch's key appears once in the whole payload; the offset's key also appears in the kernel's own log strings (AmethystRtc.cpp), so
    # for it the placeholder itself must appear once and end where the boot argument ends
    ends = at >= 0 and raw[at + len(placeholder):at + len(placeholder) + 1] in (b' ', b'\0', b'\n', b'"')
    if at < 0 or raw.count(placeholder) != 1 or not ends or (placeholder == PLACEHOLDER and raw.count(key) != 1):
        raise SystemExit(f'boot-stamped: expected exactly one {placeholder.decode()} in this image')
    raw[at:at + len(placeholder)] = value
    # G8c: other same-length boot-argument swaps (--present mbox): each exactly once, ending where the argument ends
    for old, new in extra:
        assert len(old) == len(new)
        at = raw.find(old)
        if at < 0 or raw.count(old) != 1 or raw[at + len(old):at + len(old) + 1] not in (b' ', b'\0', b'\n', b'"') or raw[at - 1:at] not in (b' ', b'"'):
            raise SystemExit(f'boot-stamped: expected exactly one boot argument {old.decode()} in this image')
        raw[at:at + len(old)] = new
    packed = gzip.compress(bytes(raw), compresslevel=6, mtime=0)
    new = packed + appended
    header = bytearray(d[:PAGE])
    struct.pack_into('<I', header, 8, len(new))
    return bytes(header) + new + bytes(padded(len(new)) - len(new)) + rest


def fastboot_devices():
    r = subprocess.run(['fastboot', 'devices'], capture_output=True, text=True)
    return [line for line in r.stdout.splitlines() if line.strip()]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('image', type=Path)
    ap.add_argument('--lead', type=int, default=10, help='seconds from now to the stamped moment; must cover the repacking')
    ap.add_argument('--boot-delay', type=int, default=25, help='estimated seconds from starting fastboot boot to the kernel setting its clock')
    ap.add_argument('--stamp-only', type=int, metavar='EPOCH')
    ap.add_argument('--out', type=Path)
    ap.add_argument('--offset', action='store_true', help='unstamped boot with the learned RTC offset (rtc-learn.py)')
    ap.add_argument('--present', choices=('fifo', 'mbox'), default='fifo',
                    help='G8c: mbox swaps the image\'s amethyst-present=fifo for amethyst-present=mbox (mailbox, same length) for this boot only')
    opt = ap.parse_args()
    if opt.offset:
        value, saved_floor, floor = raise_floor(learned_offset(), time.time())
        data = fill(opt.image, OFFSET_PLACEHOLDER, value)
        out = opt.out or OUTDIR / (opt.image.stem + '.offset.img')
        if opt.out and opt.out.exists():
            raise SystemExit('boot-stamped: --out names an existing file')
        if not opt.out and not fastboot_devices():
            raise SystemExit('boot-stamped: no phone in fastboot (adb reboot bootloader first); nothing written')
        OUTDIR.mkdir(exist_ok=True)
        out.write_bytes(data)
        print(f'filled {value.decode()} into {out} (floor {saved_floor} raised to {floor}: a counter below it = the RTC restarted)', flush=True)
        if opt.out:
            return
        sys.exit(subprocess.run(['fastboot', 'boot', str(out)]).returncode)
    if opt.stamp_only is not None:
        if not opt.out or opt.out.exists():
            raise SystemExit('boot-stamped: --stamp-only needs --out naming a new file')
        opt.out.write_bytes(stamp(opt.image, opt.stamp_only))
        print(f'wrote {opt.out}')
        return
    if not fastboot_devices():                                  # a wait for the phone after stamping would make the time wrong
        raise SystemExit('boot-stamped: no phone in fastboot (adb reboot bootloader first); nothing written')
    start = int(time.time()) + opt.lead                          # when fastboot boot is started
    epoch = start + opt.boot_delay
    began = time.monotonic()
    data = stamp(opt.image, epoch, ((b'amethyst-present=fifo', b'amethyst-present=mbox'),) if opt.present == 'mbox' else ())
    OUTDIR.mkdir(exist_ok=True)
    out = OUTDIR / (opt.image.stem + '.stamped.img')
    out.write_bytes(data)
    wait = start - time.time()
    if wait < 0:
        raise SystemExit(f'boot-stamped: repacking took {time.monotonic() - began:.0f} s, longer than --lead {opt.lead}; run again with a larger one')
    print(f'stamped amethyst-epoch={epoch} (start {start} + boot delay {opt.boot_delay}){" + amethyst-present=mbox" if opt.present == "mbox" else ""} into {out} in {time.monotonic() - began:.1f} s; booting in {wait:.1f} s', flush=True)
    time.sleep(wait)
    sys.exit(subprocess.run(['fastboot', 'boot', str(out)]).returncode)


main()
