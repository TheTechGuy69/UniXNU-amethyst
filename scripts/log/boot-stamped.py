#!/usr/bin/env python3
"""Stamp the PC's UTC time into a boot image's amethyst-epoch argument and boot it (PLAN-gpu-G6.md section 14).

The stamp is the time the kernel should set: the moment `fastboot boot` is started plus --boot-delay, the estimated seconds from there to the
kernel's clock thread (sending the image, the loader, XNU's first seconds). The kernel cannot measure that: its uptime counts from power-on.
Calibrate: compare the "UTC HH-MM-SS SET" line on the phone's screen with the PC's UTC clock and add the difference to --boot-delay.

`fastboot boot --cmdline` cannot reach XNU: the loader takes its arguments only from unixnu.toml inside the image. The image therefore carries the
fixed-width placeholder amethyst-epoch=0000000000; this tool writes a copy with that one value replaced (same length, so the FAT volume inside is
otherwise unchanged), waits until the stamped second arrives and then runs `fastboot boot` on the copy. The original is never changed.
The copy contains the same private files as the original (trust bundle): it stays in ~/unixnu/stamped/, never share it.

Usage: boot-stamped.py IMAGE [--lead S] [--boot-delay S]   phone in fastboot: stamp start + delay, wait for start (now + lead), boot
       boot-stamped.py IMAGE --stamp-only EPOCH --out FILE      write the copy only (no fastboot call at all)"""
import argparse, gzip, struct, subprocess, sys, time, zlib
from pathlib import Path

KEY = b'amethyst-epoch='
PLACEHOLDER = KEY + b'0000000000'
PAGE = 4096
OUTDIR = Path.home() / 'unixnu/stamped'


def stamp(image, epoch):
    """The image's bytes with amethyst-epoch=<epoch>; fails unless the layout and the one placeholder are exactly as expected."""
    if not 10**9 <= epoch < 10**10:
        raise SystemExit(f'boot-stamped: {epoch} is not a ten-digit Unix time')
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
    at = raw.find(PLACEHOLDER)
    if at < 0 or raw.count(KEY) != 1:
        raise SystemExit(f'boot-stamped: expected exactly one {PLACEHOLDER.decode()} in this image')
    raw[at:at + len(PLACEHOLDER)] = KEY + b'%010d' % epoch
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
    opt = ap.parse_args()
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
    data = stamp(opt.image, epoch)
    OUTDIR.mkdir(exist_ok=True)
    out = OUTDIR / (opt.image.stem + '.stamped.img')
    out.write_bytes(data)
    wait = start - time.time()
    if wait < 0:
        raise SystemExit(f'boot-stamped: repacking took {time.monotonic() - began:.0f} s, longer than --lead {opt.lead}; run again with a larger one')
    print(f'stamped amethyst-epoch={epoch} (start {start} + boot delay {opt.boot_delay}) into {out} in {time.monotonic() - began:.1f} s; booting in {wait:.1f} s', flush=True)
    time.sleep(wait)
    sys.exit(subprocess.run(['fastboot', 'boot', str(out)]).returncode)


main()
