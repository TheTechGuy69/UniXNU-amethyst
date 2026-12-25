#!/usr/bin/env python3
"""ERROR-CODES.md is the only source of the UniXNU error codes (owner rule 2026-12-24).

  errorcodes.py check              the file is well formed and the code uses no unregistered number (the build runs this first)
  errorcodes.py table -802 -816    a boot table with exactly these codes, taken from the file
  errorcodes.py next -8            the next free number of a range

One number = one meaning, forever: count up, never reuse, never renumber."""
import re, sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
DOC = REPO / 'ERROR-CODES.md'
COLS = ['code', 'name', 'stage', 'step', 'meaning', 'what to do', 'kind', 'first image']
KINDS = {'failure', 'not judged', 'warning', 'reserved', 'planned', 'retired'}
RANGES = {'-8': (-899, -800), '-16': (-1699, -1600), '-17': (-1799, -1700), '-18': (-1899, -1800), '-19': (-1999, -1900)}
# Where codes are defined, judged or tested. Patches are left out on purpose: their "@@ -813,6 @@" lines are not codes.
SOURCES = ('scripts/log/AmethystG*', 'scripts/log/check-*.c', 'scripts/log/check-*.cpp', 'scripts/log/build-gpu-*.py', 'scripts/stages.toml',
           'drivers/NativeMobileDisplay/*.h', 'drivers/NativeMobileDisplay/*.cpp', 'drivers/NativeMobileDisplay/Test/*.c',
           'drivers/Adreno740/*.h', 'drivers/Adreno740/*.cpp')
NUM = re.compile(r'(?<![\w.)\]])-(8\d\d|1[6-9]\d\d)(?![\w.])')
# Not codes: a table base in a mutant, output slices, console rows, and the test that -868 has no text yet.
NOT_CODES = re.compile(r"ngj_text\[-800 - code\]|\[-800:\]|rows \d+-\d+|strcmp\(ngj_reason_all\(-868\), NGJ_GR_TEXT\)")


def load(text):
    """({code: row}, [problems])"""
    rows, bad = {}, []
    for n, ln in enumerate(text.splitlines(), 1):
        if not re.match(r'\|\s*-\d', ln): continue
        cells = [c.strip() for c in ln.strip().strip('|').split('|')]
        if len(cells) != len(COLS): bad.append(f'line {n}: {len(cells)} columns, not {len(COLS)}'); continue
        r = dict(zip(COLS, cells))
        if not re.fullmatch(r'-\d+', r['code']): bad.append(f'line {n}: bad code {r["code"]}'); continue
        c = int(r['code'])
        if c in rows: bad.append(f'line {n}: {c} is defined twice')
        if not any(lo <= c <= hi for lo, hi in RANGES.values()): bad.append(f'line {n}: {c} is in no range')
        if r['kind'] not in KINDS: bad.append(f'line {n}: {c} has kind "{r["kind"]}"')
        if not all(cells): bad.append(f'line {n}: {c} has an empty column')
        rows[c] = r
    if not rows: bad.append('no codes found')
    return rows, bad


def used(repo=REPO):
    """{code: first place} of every code-like number in the sources."""
    out = {}
    for g in SOURCES:
        for p in sorted(repo.glob(g)):
            if not p.is_file(): continue
            for n, ln in enumerate(p.read_text(errors='ignore').splitlines(), 1):
                for m in NUM.finditer(NOT_CODES.sub('', ln)): out.setdefault(-int(m[1]), f'{p.relative_to(repo)}:{n}')
    return out


def check(repo=REPO, text=None):
    rows, bad = load((repo / 'ERROR-CODES.md').read_text() if text is None else text)
    for c, where in sorted(used(repo).items(), reverse=True):
        if c not in rows: bad.append(f'{c} is used in {where} and not in ERROR-CODES.md')
        elif rows[c]['kind'] in ('reserved', 'planned'): bad.append(f'{c} is used in {where} but the file says {rows[c]["kind"]}')
    return rows, bad


def table(rows, codes):
    out = ['| Code | What it means | What to do | Kind |', '|---|---|---|---|']
    for c in codes:
        if c not in rows: raise SystemExit(f'{c} is not in ERROR-CODES.md')
        r = rows[c]; step = '' if r['step'] == '-' else f' (step {r["step"]})'
        out.append(f'| {c} | {r["meaning"]}{step} | {r["what to do"]} | {r["kind"]} |')
    return '\n'.join(out)


def main(argv):
    cmd = argv[1] if len(argv) > 1 else ''
    if cmd == 'check':
        rows, bad = check()
        for b in bad: print('ERROR-CODES:', b)
        print(f'{"FAIL" if bad else "PASS"} error codes: {len(rows)} registered, {len(used())} used in the code')
        return 1 if bad else 0
    if cmd == 'table' and len(argv) > 2:
        print(table(load(DOC.read_text())[0], [int(a) for a in argv[2:]])); return 0
    if cmd == 'next' and len(argv) == 3 and argv[2] in RANGES:
        lo, hi = RANGES[argv[2]]
        n = min([c for c in load(DOC.read_text())[0] if lo <= c <= hi], default=hi) - 1
        if n < lo: raise SystemExit('this range is full: open a new one')
        print(n); return 0
    print(__doc__); return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv))
