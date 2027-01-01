#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""archive_list.py: a result that is gone from a log, or comes less often, is always found; the list in git fits the compiler commands, the archives and the scripts of the last
archive job that passed. usage: test_archive_list.py"""
import collections, json, os, subprocess, sys, tempfile, tomllib
from pathlib import Path
KIT = Path(__file__).resolve().parent; sys.path.insert(0, str(KIT)); import archive_inputs as ai, archive_list as al


def need(ok, what):
    if not ok: raise SystemExit('FAIL test_archive_list: ' + what)


def logs(want):
    """Every single result of the real list taken out of a log that has them all, and each of its fixed numbers changed."""
    full = [w.replace('#', '7') for w in want]; need(al.missing(want, '\n'.join(full)) == ([], []), 'a log with every result is refused'); n = 0
    for i, w in enumerate(want):
        gone, more = al.missing(want, '\n'.join(full[:i] + full[i + 1:])); need(len(gone) == 1 and not more, f'taken out, not noticed: {w[:100]}')
    for i, w in enumerate(want):
        x = al.NUM.search(w)
        if not x: continue
        other = w[:x.start()] + str(int(x[0]) + 100000) + w[x.end():]; gone, more = al.missing(want, '\n'.join(full[:i] + [other.replace('#', '7')] + full[i + 1:])); need(len(gone) == 1 and len(more) == 1, f'another number, not noticed: {w[:100]}'); n += 1
    need(al.missing(want, '\n'.join(full + ['PASS new thing 1'])) == ([], ['PASS new thing 1']), 'a new result is not named')
    need(al.proofs('PASS a: 3/3 caught in 5 ms', 'PASS a: 3/3 caught in 9 ms') == ['PASS a: 3/3 caught in # ms'], 'only the number that differs is left open')
    for a, b in (('PASS a', 'PASS b'), ('PASS a', 'PASS a\nPASS b')):
        try: al.proofs(a, b)
        except SystemExit: continue
        need(False, 'two logs of different builds are taken')
    return len(want), n


def real(d):
    """Drift: what is compiled or packed today and not in the list, or the other way round."""
    rec = json.loads(ai.RECORD.read_text()); need(d['archive']['builder'] == rec['builder'], f'the list is for {d["archive"]["builder"]}, the last job was {rec["builder"]}')
    fl, src = al.sources(rec['commands']); need(d['flags'] == fl and d['source'] == src, 'sources or flags differ from the last job: write the list again'); need(d['archive']['outputs'] == ai.OUTPUTS, 'the outputs differ')
    for o in ai.OUTPUTS:
        if o.endswith('.a'): need(d['members'][Path(o).stem] == al.members(KIT / o), f'{o}: other objects or another order')
    c = collections.Counter(s['name'] for s in d['script']); need(c['check-rtc.py'] == 1, f'the clock check runs {c["check-rtc.py"]} times, not once')
    need(all(s['name'] in c for s in d['script']) and all(s['started_by'] in c or s is d['script'][0] or s['started_by'] == 'a shell script' and s['name'] in ('apply-ath12k-patches.py', 'apply-os-patches.py', 'prepare-mac80211.py', 'prepare-crypto.py', 'prepare-cfg80211-native.py', 'prepare-cfg80211-events.py') for s in d['script']), 'a script without the one that started it'); need(all(s['reads'] for s in d['script'] if s['name'].startswith(('check-', 'build-gpu-g7d3'))), 'a check that reads no file')
    need(str(Path.home()) not in al.LIST.read_text(), 'a folder of this PC is in the list'); return len(src), len(d['script'])


def notes():
    """The note taker with real small scripts: a child, an exec, a compile."""
    with tempfile.TemporaryDirectory(prefix='.list-', dir=KIT) as t:   # inside the project: only project files are noted
        t = Path(t); (t / 'n').mkdir(); (t / 'x.h').write_text('#define X 1\n'); (t / 'x.c').write_text('#include "x.h"\nint x = X;\n'); (t / 'data.txt').write_text('1'); (t / 'written.txt').write_text('')
        (t / 'b.py').write_text('import subprocess, sys\nsubprocess.run(["clang", "-c", "x.c", "-o", "x.o"], check=True)\n')
        (t / 'a.py').write_text('import os, subprocess, sys\nopen("data.txt").read(); open("written.txt", "w").write("1")\nsubprocess.run([sys.executable, "b.py"], check=True)\nos.execv(sys.executable, [sys.executable, "c.py"])\n'); (t / 'c.py').write_text('pass\n')
        env = {k: v for k, v in os.environ.items() if not k.startswith('CC_PRINT')}; subprocess.run([sys.executable, 'a.py'], cwd=t, env=dict(env, BUILD_NOTES=str(t / 'n'), PYTHONPATH=str(KIT / 'notes')), check=True); obj = (t / 'x.o').read_bytes()
        subprocess.run(['clang', '-c', 'x.c', '-o', 'x.o'], cwd=t, env=env, check=True); need((t / 'x.o').read_bytes() == obj, 'the notes change what the compiler makes')
        got = al.checks(t / 'n'); need([(s['name'], s['started_by'], s['compiler_runs']) for s in got] == [('a.py', '', 0), ('b.py', 'a.py', 1), ('c.py', 'a.py', 0)], f'scripts: {[(s["name"], s["started_by"], s["compiler_runs"]) for s in got]}')
        at = f'kit:scripts/log/{t.name}/'; a, b = ({r.removeprefix(at) for r in s['reads'] if r.startswith(at)} for s in got[:2])
        need('data.txt' in a and 'written.txt' not in a and 'x.h' not in a, f'files of the first script: {a}'); need({'x.c', 'x.h'} <= b, f'files of the compile: {b}')


def main():
    d = tomllib.loads(al.LIST.read_text()); n, m = logs(d['results']['lines']); print(f'PASS results: each of {n} taken out, {m} with another number: all noticed')
    notes(); print('PASS notes: child, exec, compile and its header; the same object with and without them')
    s, c = real(d); print(f'PASS archive.toml fits the last job: {s} sources, {c} script runs, clock check once')


if __name__ == '__main__': main()
