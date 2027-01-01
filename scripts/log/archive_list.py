#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""archive.toml: what the chain of builders really compiles, packs and checks, written out FROM a build that passed, never typed (owner 2027-01-01, PLAN-build-engine.md step 4).
The chain still builds; this list is for the one builder that may follow, and it notices a check that is gone.
  archive_list.py write <notes folder> <archive log> [<older log>]   archive.toml from commands.jsonl, the outputs on disk, the notes (notes/sitecustomize.py) and the log
  archive_list.py log <archive log>                                  every PASS and every caught planted mistake of the list is in this log, as often as in the list
A number that differs between the two logs (a measured time) is kept as #; every other number must stay the same."""
import collections, json, re, subprocess, sys, tomllib
from pathlib import Path
KIT = Path(__file__).resolve().parent; sys.path.insert(0, str(KIT)); import archive_inputs as ai
LIST = KIT / 'archive.toml'
NUM = re.compile(r'\d+')


def need(ok, what):
    if not ok: raise SystemExit('FAIL archive_list: ' + what)


def short(text):
    """Names without the folders of this PC."""
    for a, b in ((str(ai.DEV) + '/', 'kit:'), (str(ai.UNI) + '/', 'unixnu:'), (str(ai.PROJECT) + '/', 'project:'), (str(Path.home()) + '/', '~/')): text = text.replace(a, b)
    for a, b in ((str(ai.DEV), 'kit:'), (str(ai.UNI), 'unixnu:'), (str(ai.PROJECT), 'project:')): text = text.replace(a, b)
    return text


def results(log): return [short(l.rstrip()) for l in log.splitlines() if 'PASS' in l or 'caught' in l]


def proofs(log, older=None):
    new = results(log)
    if older is None: return new
    old = results(older); need(len(old) == len(new) or older is log, f'the two logs have {len(old)} and {len(new)} results'); out = []
    for a, b in zip(old, new):
        need(NUM.sub('#', a) == NUM.sub('#', b), f'the two logs differ in more than numbers: {b[:120]}'); x = iter(NUM.findall(a)); out.append(NUM.sub(lambda m: m[0] if next(x) == m[0] else '#', b))
    return out


def missing(want, log):
    """What is in the list and not, or not as often, in the log; and what the log has more."""
    left = collections.Counter(results(log)); gone = []
    for w in sorted(want, key=lambda w: '#' in w):   # exact lines first
        hit = w if left[w] else next((l for l, n in left.items() if n and re.fullmatch(re.escape(w).replace(r'\#', r'\d+'), l)), None) if '#' in w else None
        if hit is None: gone.append(w)
        else: left[hit] -= 1
    return gone, sorted((+left).elements())


def checks(notes):
    """Every script of the build in the order of its start: who started it, what it read, what it cost."""
    ev = [json.loads(l) for f in sorted(Path(notes).glob('*.jsonl')) for l in f.read_text().splitlines()]; need(ev, 'no notes in this folder'); by = collections.defaultdict(list)
    for e in ev: by[e['pid']].append(e)
    spans = []
    for pid, es in by.items():
        es.sort(key=lambda e: e['t']); starts = [e for e in es if e['e'] == 'start']
        for i, s in enumerate(starts):   # one process can run several scripts, one after the other (exec)
            to = starts[i + 1]['t'] if i + 1 < len(starts) else float('inf'); mine = [e for e in es if s['t'] <= e['t'] < to]; end = [e for e in mine if e['e'] == 'end']
            name = next((a for a in s['argv'][1:] if a.endswith('.py')), None); need(end or not name, f'{name}: no end noted, the build did not finish')
            read = set(end[-1]['read']) if end else set()
            for e in mine:
                h = Path(e['headers']) if e.get('headers') else None
                if h and h.is_file(): read |= {str((Path(e['cwd']) / x).resolve()) for x in h.read_text(errors='replace').splitlines()}
            spans.append(dict(pid=pid, ppid=s['ppid'], name=name, args=s['argv'][s['argv'].index(name) + 1:] if name else [], a=s['t'], b=end[-1]['t'] if end else s['t'], read=read,
                              cpu=end[-1]['cpu'] if end else 0, mb=end[-1]['mb'] if end else 0, compiles=sum(e.get('compiles', False) for e in mine), before=spans[-1] if i else None))
    out = []; spans = sorted((s for s in spans if s['name']), key=lambda s: s['a'])
    for s in spans:
        up = s['before'] or next((p for p in spans if p['pid'] == s['ppid'] and p['a'] <= s['a'] <= p['b']), None); n = Path(s['name']).name
        if s['before']: s['cpu'] -= s['before']['cpu']   # the kernel counts a process's children over an exec
        keep = sorted({short(str(Path(p))) for p in s['read'] if ai.PROJECT in Path(p).parents and Path(p).is_file() and not {'.scratch', 'work', '__pycache__'} & set(Path(p).relative_to(ai.PROJECT).parts[:1])}
                      | {short(p) for p in s['read'] if '/.scratch/gpu-src/' in p or '/.scratch/gmu-gen/' in p or '/.scratch/sm7635-reference/' in p})
        out.append(dict(name=n, args=[short(a) for a in s['args']], started_by=Path(up['name']).name if up else 'a shell script' if out else '', seconds=round(s['b'] - s['a'], 1), cpu_seconds=round(s['cpu'], 1),
                        largest_program_mb=s['mb'], compiler_runs=s['compiles'], archives=[o for o in ai.OUTPUTS if any(r.endswith('/' + o) for r in s['read'])], reads=keep if n != 'run-archive.py' else []))   # run-archive.py reads every input, to hash it
    return out


def sources(commands):
    flags, out = [], []
    for c in commands:
        f = (short(c['cwd']), [short(a) for a in c['argv'] if a not in (c['src'], c['obj'])])
        if f not in flags: flags.append(f)
        out.append(dict(source=short(c['src']), object=short(c['obj']), flags=flags.index(f)))
    return [dict(number=i, folder=d, args=a) for i, (d, a) in enumerate(flags)], out


def members(archive):
    p = subprocess.run(['llvm-ar', 't', str(archive)], capture_output=True, text=True); need(p.returncode == 0, f'{archive} cannot be read'); return p.stdout.split()


def toml(d):
    """Only what this list needs: strings, numbers, lists of strings, one level of tables."""
    q = lambda v: json.dumps(v, ensure_ascii=True) if isinstance(v, str) else str(v)
    def val(v): return q(v) if not isinstance(v, list) else '[]' if not v else '[' + ', '.join(map(q, v)) + ']' if sum(len(str(x)) for x in v) < 120 else '[\n  ' + ',\n  '.join(map(q, v)) + ',\n]'
    lines = ['# Written by scripts/log/archive_list.py from a build that passed. Do not edit: write it again.']
    for k, v in d.items():
        for t in v if isinstance(v, list) else [v]:
            lines += ['', f'[[{k}]]' if isinstance(v, list) else f'[{k}]'] + [f'{json.dumps(a) if not re.fullmatch("[A-Za-z0-9_-]+", a) else a} = {val(b)}' for a, b in t.items()]
    return '\n'.join(lines) + '\n'


def build(notes, log, older, commands, builder, outputs, packed):
    fl, src = sources(commands); ch = checks(notes); env = commands[-1].get('env', {})
    lists = sorted({r for c in ch for r in c['reads'] if re.search(r'(-imports|-pin)\.txt$', r)})
    return dict(archive=dict(builder=builder, outputs=outputs, pins_and_import_lists=lists), switches={k: short(v) for k, v in sorted(env.items())}, members=packed, flags=fl, source=src, script=ch, results=dict(lines=proofs(log, older)))


def main(a):
    if len(a) in (3, 4) and a[0] == 'write':
        need(not ai.NOT_GOOD.exists() and ai.RECORD.is_file(), 'the last archive build did not pass'); rec = json.loads(ai.RECORD.read_text())
        log, older = Path(a[2]).read_text(errors='replace'), Path(a[3]).read_text(errors='replace') if len(a) == 4 else None
        packed = {Path(o).stem: members(KIT / o) for o in ai.OUTPUTS if o.endswith('.a')}
        text = toml(build(a[1], log, older, rec['commands'], rec['builder'], ai.OUTPUTS, packed)); d = tomllib.loads(text); gone, more = missing(d['results']['lines'], log); need(not gone and not more, f'the list does not fit its own log: {gone[:2]} {more[:2]}')
        need(str(Path.home()) not in text, 'a folder of this PC is in the list'); LIST.write_text(text)
        print(f'PASS archive.toml: {len(d["source"])} sources with {len(d["flags"])} sets of flags, {len(d["script"])} script runs, {len(d["results"]["lines"])} results'); return 0
    if len(a) == 2 and a[0] == 'log':
        want = tomllib.loads(LIST.read_text())['results']['lines']; gone, more = missing(want, Path(a[1]).read_text(errors='replace'))
        for x in gone: print('MISSING ' + x)
        for x in more: print('not in the list: ' + x)
        need(not gone, f'{len(gone)} results of the list are not in the log'); print(f'PASS all {len(want)} results of the list are in the log, {len(more)} more'); return 0
    raise SystemExit(__doc__)


if __name__ == '__main__': sys.exit(main(sys.argv[1:]))
