#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""gate.py: a change may never get fewer tests than it needs. The real rules and the real file names of the last archive job, pass stamps in a temporary folder;
then planted mistakes in gate.py, each must be caught. Needs a record of a finished archive job. usage: test_gate.py"""
import json, os, re, subprocess, sys, tempfile, types
from pathlib import Path
KIT = Path(__file__).resolve().parent; GATE = KIT.parent / 'gate.py'; sys.path.insert(0, str(KIT)); import archive_inputs as ai
REAL = json.loads(ai.RECORD.read_text()); NAMES = sorted({**REAL['made'], **REAL['read']})


class Bad(Exception): pass


def need(ok, what):
    if not ok: raise Bad(what)


def load(text, checks):
    m = types.ModuleType('gate'); m.__file__ = str(GATE); old = os.environ.get('UNIXNU_CHECKS'); os.environ['UNIXNU_CHECKS'] = str(checks)
    try: exec(compile(text, str(GATE), 'exec'), m.__dict__)
    finally: os.environ.pop('UNIXNU_CHECKS') if old is None else os.environ.__setitem__('UNIXNU_CHECKS', old)
    need(m.CHECKS == Path(checks) and m.BASE.parent == Path(checks), 'the stamps do not go to UNIXNU_CHECKS'); return m


def rules(g):
    """Which tests a changed file needs."""
    must = {   # written here on its own, not read from gate.py: these are never RAM-only
        'storage': ['kit:drivers/ShengUfs/x.cpp', 'kit:scripts/log/BootLog.c', 'kit:scripts/log/BootCrashExport.c', 'kit:scripts/log/diskguard.py'],
        'loader': ['unixnu:scripts/unixnu/payload.py', 'unixnu:kits/XnuPrelink/native_prelink.py', 'kit:scripts/log/boot-stamped.py', 'kit:scripts/make-g9a-addon.py'],
        'hang recovery': ['kit:scripts/log/AmethystGpuCx.h', 'kit:scripts/log/AmethystGpuPublish.cpp', 'kit:scripts/log/AmethystSwitches.h', 'project:x/NativeAdreno/NativeAdrenoSubmit.cpp', 'project:x/NativeAdreno/tests/test_hang.cpp',
                          'kit:drivers/NativeMobileDisplay/AmethystGpuX.h'],   # also fits the display area: the big one decides
        'kernel patch': ['kit:patches/xnu/new.patch', 'unixnu:patches/new.patch', 'XNU commit']}
    for area, files in must.items():
        for n in files: full, areas = g.plan([n]); need(len(full) == 1 and full[0] == f'{area}: {n}' and not areas, f'{n}: {full} {areas}, not {area}')
    for part, area in (('/ShengUfs/', 'storage'), (':patches/', 'kernel patch')):   # the real files of the last job
        hit = [n for n in NAMES if part in n]; need(hit, f'no real file with {part}')
        for n in hit: need(g.plan([n])[0], f'{n} would be RAM-only')
    need(g.plan(['kit:scripts/log/never-seen.c'])[0] == ['no area known: kit:scripts/log/never-seen.c'], 'an unknown file is not a full run')
    small = {'GPU memory': 'kit:scripts/log/check-vm-tree.py', 'display and presenter': 'kit:scripts/log/check-boot1.py', 'archive tools': 'kit:scripts/gate.py', 'preflight': 'kit:scripts/log/preflight.py'}
    need(set(small) == {a for a, _, _ in g.AREAS}, 'an area of gate.py has no case here')
    for area, n in small.items():
        full, areas = g.plan([n]); need(not full and list(areas) == [area] and areas[area], f'{n}: {full} {areas}, not {area}')
        full, areas = g.plan([n, 'XNU commit']); need(full == ['kernel patch: XNU commit'], f'{n} hides a kernel patch')
    need(set(g.plan(sorted(small.values()))[1]) == set(small), 'several areas: one is lost')
    need(g.plan(['builder', 'switches (AMETHYST_*)', 'command and flags: a.c -> a.o']) == ([], {}), 'names that follow from other files ask for tests')
    for area, _, tests in g.AREAS:
        for cmd in tests: need((KIT / cmd[0]).is_file(), f'{area}: its test {cmd[0]} does not exist')


def state(g):
    """Changes add up until the next FULL pass; a pass counts for exactly one state."""
    files = {'kit:scripts/log/preflight.py': '1', 'kit:scripts/log/check-vm-tree.py': '1', 'kit:scripts/log/BootLog.c': '1'}; now = dict(files); what = ['reuse', []]; real = g.ai
    g.ai = types.SimpleNamespace(CannotTell=ai.CannotTell, RECORD=ai.RECORD, decide=lambda b: what, now=lambda b, c: {'made': {}, 'read': dict(now)})
    try:
        need(g.need('b')[1:] == ('full', ['no full pass recorded yet']), 'no base: not a full run'); need(g.ram_ok('b')[0] is False, 'no pass at all, but ram_ok')
        g.stamp(g.manifest('b'), 'full'); need(g.need('b')[1:] == ('ram', {}), 'just after a full pass'); need(g.ram_ok('b') == (True, 'full gate'), 'a full pass does not count')
        now['kit:scripts/log/preflight.py'] = '2'; need(g.ram_ok('b')[0] is False, 'a changed file, but the old pass counts'); m, kind, areas = g.need('b'); need(kind == 'ram' and set(areas) == {'preflight'}, f'first change: {kind} {areas}')
        g.stamp(m, 'ram'); need(g.ram_ok('b') == (True, 'ram gate'), 'a RAM pass does not count')
        now['kit:scripts/log/check-vm-tree.py'] = '2'; need(set(g.need('b')[2]) == {'preflight', 'GPU memory'}, 'a RAM pass made the base newer: changes do not add up')
        now['kit:scripts/log/new.c'] = '1'; need(g.need('b')[1:] == ('full', ['no area known: kit:scripts/log/new.c']), 'a new file'); del now['kit:scripts/log/new.c']
        old = now.pop('kit:scripts/log/BootLog.c'); need(g.need('b')[1:] == ('full', ['storage: kit:scripts/log/BootLog.c']), 'a file that is gone'); now['kit:scripts/log/BootLog.c'] = old
        h = g.stamp(g.manifest('b'), 'ram'); f = g.CHECKS / f'gate-ram-{h}.json'; good = f.read_text()
        for bad in (good.replace('PASS', 'FAIL'), good[:20], '{}'): f.write_text(bad); need(g.ram_ok('b')[0] is False, f'this stamp counts: {bad[:30]!r}')
        f.write_text(good); need(g.ram_ok('b')[0], 'the good stamp again'); what[:] = ['rebuild', ['changed: x']]; need(g.ram_ok('b')[0] is False, 'the archive on disk is another one, but ram_ok')
        try: g.manifest('b'); need(False, 'a manifest of an archive that did not pass')
        except ai.CannotTell: pass
    finally: g.ai = real


def runs(g, tmp):
    """A test's own exit code and words come back; the checks half gets its switches."""
    (tmp / 'ok.py').write_text('print("fine")'); (tmp / 'bad.py').write_text('import sys; print("no"); sys.exit(3)'); (tmp / 'env.py').write_text('import os; print(os.environ.get("AMETHYST_LANE"), os.environ.get("AMETHYST_GR2F"))')
    old, g.KIT = g.KIT, tmp
    try:
        env = {k: v for k, v in os.environ.items() if not k.startswith('AMETHYST_')}
        need(g.run_area(['ok.py'], env) == (['ok.py'], 0, 'fine\n'), 'a test that passes'); need(g.run_area(['bad.py'], env)[1:] == (3, 'no\n'), 'a test that fails')
        need(g.run_area(['gone.py'], env)[1] != 0, 'a test that does not exist'); need(g.run_area(['env.py'], env)[2] == 'None None\n', 'switches for a plain test'); need(g.run_area(['env.py', 'checks'], env)[2] == 'checks 1\n', 'the checks half has no switches')
    finally: g.KIT = old


def everything(text):
    with tempfile.TemporaryDirectory(prefix='gate-', dir=os.environ.get('AMETHYST_SCRATCH')) as t:
        t = Path(t); g = load(text, t / 'checks'); rules(g); state(g); runs(g, t)


MUTANTS = [
    ('an unknown file needs nothing', "        else: full.append(f'no area known: {n}')", '        else: pass'),
    ('the small areas are asked before the big ones', '        if hit: full.append(f\'{hit}: {n}\'); continue\n', '        if hit and not any(fnmatch.fnmatchcase(n, p) for _, ps, _ in AREAS for p in ps): full.append(f\'{hit}: {n}\'); continue\n'),
    ('the log writer is no storage', "'*/BootLog*', ", ''), ('the phone folder is no storage', "'*ShengUfs/*', '*RamBlock*', '*Ufs*', '*ufs*', ", ''), ('patches forgotten', "'kit:patches/*', ", ''), ('the XNU commit forgotten', ", 'XNU commit')", ')'),
    ('a RAM pass becomes the base', "    if kind == 'full':\n", '    if True:\n'), ('a full pass does not become the base', "    if kind == 'full':\n", '    if False:\n'),
    ('any stamp counts', ".get('status') == 'PASS'", ''), ('a stamp of another state counts', "(CHECKS / f'gate-{k}-{h}.json')", "next(CHECKS.glob(f'gate-{k}-*.json'), BASE)"),
    ('new files are not seen', 'sorted(set(old) | set(new))', 'sorted(set(old))'), ('files that are gone are not seen', 'sorted(set(old) | set(new))', 'sorted(set(new))'),
    ('an archive that did not pass is taken', "    if what != 'reuse': raise", '    if False: raise'), ('no base = RAM-only', "return m, 'full', ['no full pass recorded yet']", "return m, 'ram', {}"),
    ('a failing test passes', 'return cmd, p.returncode,', 'return cmd, 0,'), ('the checks half without its switches', "if cmd[1:] == ['checks']", 'if False'),
    ('a test that does not exist', "(['check-vm-tree.py'],)", "(['check-vm-tree-gone.py'],)"), ('only the first area is kept', '        if hit: areas[hit[0]] = hit[1]', '        if hit: areas.setdefault(hit[0], hit[1]) if not areas else None'),
]


def main():
    text = GATE.read_text()
    try: everything(text)
    except Bad as e: raise SystemExit(f'FAIL test_gate: {e}')
    print(f'PASS gate.py: rules, {len(NAMES)} real names, states and stamps, exit codes'); caught = 0
    for name, a, b in MUTANTS:
        if text.count(a) != 1: raise SystemExit(f'FAIL test_gate: planted mistake "{name}": expected its text once, found {text.count(a)}')
        try: everything(text.replace(a, b))
        except Bad as e: caught += 1; print(f'  {name}: caught ({str(e)[:90]})')
        else: raise SystemExit(f'FAIL test_gate: planted mistake not caught: {name}')
    print(f'PASS test_gate: planted mistakes {caught}/{len(MUTANTS)} caught')


if __name__ == '__main__': main()
