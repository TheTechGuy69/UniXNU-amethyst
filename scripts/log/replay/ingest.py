#!/usr/bin/env python3
"""Feed a pulled log to the replay corpus (unixnu_build.py ingest <logdir>; `unixnu_build.py check` calls it, never fatally).

Runs extract-replay.py on the log and writes corpus/<log>.json (the submissions and timings of the new boot). Then looks at the failure shapes the log shows (a stuck
fence, a refused mount, a respawn, counted hangs or faults, fence timeouts) and, for every shape no scenario of scenarios.toml covers yet, writes
proposed/<log>-<n>.toml and prints "PROPOSED (needs owner approval)". A proposal is never run as a gate: only `unixnu_build.py replay-approve <file>` moves it into
scenarios.toml. A log without GPU submissions (an earlier stage) adds nothing."""
import importlib.util, json, sys, tomllib
from pathlib import Path

HERE = Path(__file__).resolve().parent


def extractor():
    spec = importlib.util.spec_from_file_location('extract_replay', HERE / 'extract-replay.py')
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def shapes(c):
    """The failure shapes a corpus shows."""
    out = []
    if c.get('stuck_fence'):
        out.append('stuck-fence')
    if c.get('mount_fail'):
        out.append('mount-refused')
    if c.get('respawn_t') is not None:
        out.append('respawn')
    h = c.get('hangcheck') or {}
    if h.get('hangs') or h.get('restarts') or h.get('submit_hangs'):
        out.append('hang-counted')
    if h.get('faults') or h.get('poisoned'):
        out.append('fault-counted')
    if any(r.get('timeouts') for r in c.get('fence_timeline', [])):
        out.append('fence-timeouts')
    return out


MODE_OF = {'stuck-fence': 's1', 'mount-refused': 's3', 'respawn': 's3', 'hang-counted': 's4', 'fault-counted': 's4', 'fence-timeouts': 's4'}


def covered():
    plan = tomllib.loads((HERE / 'scenarios.toml').read_text())
    got = set()
    for sc in plan.get('scenario', []):
        p = HERE / 'corpus' / f'{sc["corpus"]}.json'
        if p.is_file():
            got |= set(shapes(json.loads(p.read_text())))
    return got


def main(argv):
    if len(argv) != 2:
        raise SystemExit('usage: ingest.py LOGDIR')
    ex = extractor()
    try:
        corpus = ex.extract(argv[1])
    except SystemExit as e:
        print(f'ingest: {e}')
        return 0
    if not corpus['submissions']:
        print(f'ingest: {corpus["log"]} has no GPU submissions; nothing added')
        return 0
    out = HERE / 'corpus' / f'{corpus["log"]}.json'
    out.parent.mkdir(exist_ok=True)
    new = ex.dump(corpus)
    changed = not out.is_file() or out.read_text() != new
    out.write_text(new)
    print(f'ingest: {corpus["log"]}: {len(corpus["submissions"])} submissions, shapes {shapes(corpus) or "none"} -> {out.name}' + (' (changed)' if changed else ' (same)'))
    need = [s for s in shapes(corpus) if s not in covered()]
    prop = HERE / 'proposed'
    for n, shape in enumerate(need, 1):
        prop.mkdir(exist_ok=True)
        f = prop / f'{corpus["log"]}-{n}.toml'
        f.write_text(f'''# PROPOSED by ingest.py for the shape "{shape}" of {corpus["log"]}: not covered by any scenario yet. Fill match / desired / known_fail from what the phone
# showed, then the owner runs: python3 scripts/unixnu_build.py replay-approve {f.name}
[[scenario]]
name = "{corpus["log"]}-{shape}"
corpus = "{corpus["log"]}"
mode = "{MODE_OF[shape]}"
steps = "TODO: what is done to reproduce {shape}"
observed = "TODO: what the phone did (stuck fence {corpus.get("stuck_fence")}, mount fail {corpus.get("mount_fail")}, respawn {corpus.get("respawn_t")}, hangcheck {corpus.get("hangcheck")})"
expect = "known-fail"
issue = "TODO"
match = []
desired = []
known_fail = []
''')
        print(f'PROPOSED (needs owner approval): {f.relative_to(HERE.parent.parent.parent)}  [{shape}]')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
