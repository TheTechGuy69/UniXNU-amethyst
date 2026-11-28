#!/usr/bin/env python3
"""Learn the RTC offset from a pulled log of a STAMPED boot (boot-stamped.py), for later unstamped boots (boot-stamped.py --offset).

The PMIC RTC counter counts seconds from an arbitrary start and restarts when the PMIC loses power (2026-11-28: 7366 after a forced reboot).
A stamped boot knows both the time (the stamp) and the counter, so offset = stamp - counter, and that counter becomes the floor: a later counter
below it means the RTC restarted again, and the kernel refuses the offset (-158) until a new stamped boot is learned from.

Newer kernels log "AMETHYST RTC: learn amethyst-rtc-offset=OOOOOOOOOO-FFFFFFFFFF"; older ones only "epoch=E wall=W clock=1 (clock set) counter=C"
with a "read=1" line, from which the same is computed. Nothing on the phone is written; the result goes to ~/unixnu/rtc-offset.txt.

Usage: rtc-learn.py LOG            LOG = a pulled log folder (its untagged-*/msgbuf.txt) or a msgbuf.txt; shows what would be saved
       rtc-learn.py LOG --save     writes ~/unixnu/rtc-offset.txt"""
import argparse, re, sys, time
from pathlib import Path

SAVED = Path.home() / 'unixnu/rtc-offset.txt'
WALL_MIN, WALL_MAX = 1767225600, 2082758400      # 2026-01-01 .. 2036-01-01, as AmethystRtc.h


def msgbufs(path):
    if path.is_file():
        return [path]
    found = sorted(path.glob('msgbuf.txt')) + sorted(path.glob('*/msgbuf.txt'))
    if not found:
        raise SystemExit(f'rtc-learn: no msgbuf.txt in {path}')
    return found


def learn(text):
    """(offset, floor, how) from one boot's message log, or a reason it cannot be learned from."""
    m = re.findall(r'AMETHYST RTC: learn amethyst-rtc-offset=(\d{10})-(\d{10})\n', text)
    if m:
        offset, floor = map(int, m[-1])
        return offset, floor, 'learn line'
    read = re.findall(r'AMETHYST RTC: control=[0-9a-f]+ raw=(\d+) .* read=(-?\d+)\n', text)
    clock = re.findall(r'AMETHYST RTC: epoch=(\d+) wall=(\d+) clock=(-?\d+) \(clock (?:not )?set\) counter=(\d+)', text)
    if not read or not clock:
        return None, None, 'no AMETHYST RTC lines (amethyst-rtc=1 not in this image?)'
    if read[-1][1] != '1':
        return None, None, f'the RTC read failed in this boot (read={read[-1][1]})'
    epoch, wall, status, counter = map(int, clock[-1])
    if status != 1 or not epoch:
        return None, None, f'not a stamped boot (clock={status}, epoch={epoch}): boot with boot-stamped.py'
    return wall - counter, counter, 'epoch and counter lines'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('log', type=Path)
    ap.add_argument('--save', action='store_true')
    opt = ap.parse_args()
    results = []
    for f in msgbufs(opt.log):
        offset, floor, how = learn(f.read_text(errors='replace'))
        print(f'{f}: ' + (f'offset {offset}, floor {floor} ({how})' if offset is not None else how))
        if offset is not None:
            results.append((f, offset, floor))
    if not results:
        raise SystemExit('rtc-learn: nothing learned')
    if len(results) > 1:
        raise SystemExit('rtc-learn: more than one boot in this folder; name its msgbuf.txt')
    f, offset, floor = results[0]
    if not (WALL_MIN <= offset + floor < WALL_MAX) or offset >= 10**10 or floor >= 2**32:
        raise SystemExit(f'rtc-learn: offset {offset} + counter {floor} is not a time in 2026-2035; not saved')
    value = f'amethyst-rtc-offset={offset:010d}-{floor:010d}'
    old = SAVED.read_text().splitlines()[0] if SAVED.exists() else '(none)'
    print(f'learned: {value}\nsaved now: {old}')
    if not opt.save:
        print('dry run: add --save to write', SAVED)
        return
    SAVED.write_text(f'{value}\n# learned from {f} on {time.strftime("%Y-%m-%d %H:%M:%S UTC", time.gmtime())}\n')
    print(f'wrote {SAVED}')


main()
