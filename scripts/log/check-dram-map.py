#!/usr/bin/env python3
"""D0 (~/unixnu/PLAN-dram-map-D-2026-12-03.md sections 7-9): read the survey lines of one boot (AmethystDramSurvey.cpp) and answer D1a:
does an 8 GiB window at today's base lie on memory the OS may own, in one contiguous run?

  check-dram-map.py <msgbuf.txt or log folder> [--iomem ~/unixnu/logs/android-mem/iomem.txt] [--target-gib 8]

Usable after ExitBootServices (UEFI types): 1 LoaderCode (the window itself), 2 LoaderData, 3 BootServicesCode, 4 BootServicesData,
7 ConventionalMemory. Everything else is a carve-out. With --iomem, the window and the target must also lie inside one Android
"System RAM" range and miss every range Linux marks reserved inside it (Linux's own view after ABL/Gunyah, a cross-check only).
Exit 0: the target fits; 1: it does not (or the survey is incomplete); 2: usage."""
import argparse, os, re, sys

USABLE = {1, 2, 3, 4, 7}
NAMES = {0: 'Reserved', 1: 'LoaderCode', 2: 'LoaderData', 3: 'BSCode', 4: 'BSData', 5: 'RTCode', 6: 'RTData', 7: 'Conventional', 8: 'Unusable',
         9: 'ACPIReclaim', 10: 'ACPINVS', 11: 'MMIO', 12: 'MMIOPort', 13: 'PalCode', 14: 'Persistent'}
GiB, MiB = 1 << 30, 1 << 20


def parse(text):
    """The survey: kernel line, map header, records, page lines."""
    out = {'kernel': None, 'header': None, 'records': [], 'pages': [], 'done': 'AMETHYST D0: survey done' in text, 'state': None}
    m = re.search(r'AMETHYST D0: kernel gPhysBase ([0-9a-f]+) gPhysSize ([0-9a-f]+) mem_size ([0-9a-f]+) mem_actual ([0-9a-f]+) max_mem ([0-9a-f]+) '
                  r'sane_size ([0-9a-f]+) vm_first_phys ([0-9a-f]+) vm_last_phys ([0-9a-f]+) vm_page_pages (\d+) page (\d+)', text)
    if m:
        k = [int(x, 16) for x in m.groups()[:8]]
        out['kernel'] = dict(zip(('phys_base', 'phys_size', 'mem_size', 'mem_actual', 'max_mem', 'sane_size', 'first_phys', 'last_phys'), k),
                             vm_page_pages=int(m.group(9)), page=int(m.group(10)))
    for state in ('absent', 'no /chosen', 'placeholder not filled'):
        if f'AMETHYST D0: uefi map: {state}' in text: out['state'] = state
    m = re.search(r'AMETHYST D0: uefi map: version (\d+) records (\d+) of (\d+) window ([0-9a-f]+) bytes ([0-9a-f]+)', text)
    if m:
        out['header'] = dict(version=int(m.group(1)), records=int(m.group(2)), total=int(m.group(3)), window=int(m.group(4), 16), window_bytes=int(m.group(5), 16))
    seen = {}
    for m in re.finditer(r'AMETHYST D0: uefi (\d+): type (\d+) start ([0-9a-f]+) pages ([0-9a-f]+)', text):
        seen[int(m.group(1))] = (int(m.group(2)), int(m.group(3), 16), int(m.group(4), 16) * 4096)
    out['records'] = [seen[i] for i in sorted(seen)]
    for m in re.finditer(r'AMETHYST D0: pages t=(\d+) s \(MiB\): wired (\d+) free (\d+) active (\d+) inactive (\d+) speculative (\d+); available pages (\d+); '
                         r'compressor mode (-?\d+) segments (\d+) compressed pages (\d+) bytes (\d+)', text):
        out['pages'].append(dict(zip(('t', 'wired', 'free', 'active', 'inactive', 'speculative', 'available', 'mode', 'segments', 'compressed', 'bytes'),
                                     map(int, m.groups()))))
    return out


def runs(records):
    """Contiguous runs of usable descriptors: [(start, end)], end exclusive."""
    out = []
    for typ, start, size in sorted(records, key=lambda r: r[1]):
        if typ not in USABLE or not size: continue
        if out and out[-1][1] == start: out[-1][1] = start + size
        else: out.append([start, start + size])
    return [tuple(r) for r in out]


def iomem(path):
    """Android /proc/iomem: top-level System RAM ranges and the reserved ranges nested in them, end exclusive."""
    ram, reserved = [], []
    for line in open(path, encoding='utf-8', errors='replace'):
        m = re.match(r'^(\s*)([0-9a-f]+)-([0-9a-f]+) : (.*)$', line.rstrip('\n'))
        if not m: continue
        lo, hi = int(m.group(2), 16), int(m.group(3), 16) + 1
        if not m.group(1) and m.group(4) == 'System RAM': ram.append((lo, hi))
        elif m.group(1) and m.group(4) == 'reserved': reserved.append((lo, hi))
    return ram, reserved


def judge(survey, target_bytes, android=None):
    """(fits, report lines)."""
    lines, ok = [], True
    k, h, recs = survey['kernel'], survey['header'], survey['records']
    if not k: return False, ['FAIL: no kernel line (AMETHYST D0: kernel ...): amethyst-dram-map=1 missing or the survey never ran']
    lines.append(f"kernel: gPhysBase {k['phys_base']:#x} gPhysSize {k['phys_size'] / GiB:.2f} GiB, mem_size {k['mem_size'] / GiB:.2f} GiB, max_mem "
                 f"{k['max_mem'] / GiB:.2f} GiB, VM pages {k['vm_page_pages']} ({k['vm_page_pages'] * k['page'] / GiB:.2f} GiB of {k['page']} B)")
    if not h:
        return False, lines + [f"FAIL: no UEFI map ({survey['state'] or 'no header line'}): the loader did not fill /chosen/amethyst-uefi-memory-map"]
    if len(recs) != h['records']: return False, lines + [f"FAIL: {len(recs)} records logged, header says {h['records']} (truncated log?)"]
    if h['records'] < h['total']: lines.append(f"warning: the placeholder held {h['records']} of {h['total']} descriptors; the rest are not known")
    base, size = h['window'], h['window_bytes']
    lines.append(f"window: {base:#x} + {size / GiB:.2f} GiB (loader)")
    if base != k['phys_base'] or size != k['phys_size']:
        ok = False; lines.append(f"FAIL: the kernel's gPhysBase/gPhysSize ({k['phys_base']:#x}/{k['phys_size']:#x}) differ from the loader's window")
    rs = runs(recs)
    high = [r for r in rs if r[1] > 4 * GiB]
    big = max(high, key=lambda r: r[1] - r[0]) if high else None
    if big: lines.append(f"largest usable run above 4 GiB: {big[0]:#x}-{big[1]:#x} ({(big[1] - big[0]) / MiB:.0f} MiB)")
    home = next((r for r in rs if r[0] <= base < r[1]), None)
    if not home: return False, lines + ['FAIL: the window is not inside any usable run']
    lines.append(f"window's run: {home[0]:#x}-{home[1]:#x} ({(home[1] - home[0]) / MiB:.0f} MiB); room from the base {(home[1] - base) / MiB:.0f} MiB")
    carve = [(t, s, n) for t, s, n in sorted(recs, key=lambda r: r[1]) if t not in USABLE and s + n > 4 * GiB and n]
    for t, s, n in carve[:16]: lines.append(f"  carve-out above 4 GiB: {NAMES.get(t, t)} {s:#x}-{s + n:#x} ({n / MiB:.1f} MiB)")
    end = base + target_bytes
    fits = end <= home[1]
    lines.append(f"target {target_bytes / GiB:g} GiB from the base ends at {end:#x}: {'fits in the run' if fits else 'does NOT fit in the run'}")
    if android:
        ram, reserved = android
        inside = any(lo <= base and end <= hi for lo, hi in ram)
        hit = [(lo, hi) for lo, hi in reserved if lo < end and base < hi]
        lines.append(f"android: {'inside one System RAM range' if inside else 'NOT inside one System RAM range'}; "
                     + (f"overlaps {len(hit)} reserved range(s), first {hit[0][0]:#x}-{hit[0][1]:#x}" if hit else 'misses every reserved range'))
        fits = fits and inside and not hit
    for p in survey['pages']:
        lines.append(f"pages t={p['t']} s: wired {p['wired']} free {p['free']} speculative {p['speculative']} MiB; compressor mode {p['mode']} "
                     f"segments {p['segments']} compressed pages {p['compressed']}")
    if not survey['done']: lines.append('warning: no "survey done" line (the 300 s counters are missing)')
    ok = ok and fits
    lines.append(('PASS' if ok else 'FAIL') + f": D1a ({target_bytes / GiB:g} GiB at today's base) {'can' if ok else 'cannot'} go ahead on this evidence")
    return ok, lines


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('log'); ap.add_argument('--iomem'); ap.add_argument('--target-gib', type=float, default=8.0)
    a = ap.parse_args()
    path = os.path.join(a.log, 'msgbuf.txt') if os.path.isdir(a.log) else a.log
    if not os.path.isfile(path): print(f'check-dram-map: no {path}'); return 2
    ok, lines = judge(parse(open(path, encoding='utf-8', errors='replace').read()), int(a.target_gib * GiB), iomem(a.iomem) if a.iomem else None)
    print('\n'.join(lines))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
