#!/usr/bin/env python3
"""Replay of real submissions (corpus/*.json) through the real driver objects of the chain: check-gpu-replay.cpp, scenarios in scenarios.toml.

  check-gpu-replay.py [--no-cache] [--wait-idle] [--src DIR] [-j N] [--tier full|fast] [--verbose]

Built like check-gpu-chain.py (chain_engine.prepare: the same objects, flags and cache entries, so a warm cache makes this a few seconds), run with
nice 19 / ionice idle, one heavy run at a time (chainlock.py). Output: the replay check per corpus (how many recorded ring words the real driver reproduces), then
every scenario: PASS, KNOWN-FAIL (fails exactly as recorded: OK), or FAIL.

Rules (scenarios.toml): `match` lines are what the phone showed and must hold. `desired` lines are what the driver should do; with expect = "known-fail" they must
FAIL, with the values in `known_fail`; a known-fail that now passes is a FAIL ("fixed? the owner approves flipping it"), and any other values are a FAIL
(the behaviour moved). The stand-in of NativeAdrenoPublish.cpp's functions is pinned by hash: a changed original fails "stand-in out of date"."""
import difflib, argparse, hashlib, json, os, re, shutil, subprocess, sys, tempfile, time, tomllib
from pathlib import Path

HERE = Path(__file__).resolve().parent
KIT = HERE.parent
sys.path.insert(0, str(KIT))
import chain_engine, chaincache, chainlock

NICE = 19
PINNED = {'mount': 'bool AGXDeviceUserClient::mount(bool kernel)', 'client_close': 'IOReturn AGXDeviceUserClient::clientClose()',
          'hangcheck': 'static void nativeAdrenoHangcheck(void *,wait_result_t)', 'new_user_client': 'extern "C" IOReturn native_adreno_new_user_client(',
          # G7f-2j: the teardown and its retry, which the stand-in also copies
          'teardown': 'IOReturn AGXDeviceUserClient::teardown(uint32_t timeout_us,uint32_t *step)', 'reap': 'static unsigned nativeAdrenoReap(AGXDeviceUserClient **done)'}


def function_text(text, signature):
    """The text from `signature` to the brace that closes its body."""
    start = text.index(signature)
    i = text.index('{', text.index(')', start))
    depth = 0
    for j in range(i, len(text)):
        depth += (text[j] == '{') - (text[j] == '}')
        if depth == 0:
            return text[start:j + 1]
    raise ValueError(f'unbalanced braces after {signature}')


# gr2b: the copied functions against the real ones, statement by statement (names mapped, comments and spaces removed). Every difference must be in
# standin-differences.txt, where the reason stands beside it; a new one, or one that is gone, fails.
COPIES = {'mount': 'bool Conn::mount(bool kernel) {', 'client_close': 'IOReturn Conn::clientClose() {', 'teardown': 'IOReturn Conn::teardown(uint32_t timeout_us, uint32_t *step) {',
          'reap': 'static unsigned reap() {'}
SAME_NAMES = [('native_adreno_mount_fail', 'mount_fail'), ('native_adreno_teardown', 'teardown_stats'), ('native_adreno_close_ms', 'close_ms'), ('IOLockLock(g.lock)', 'lockLock()'),
              ('IOLockUnlock(g.lock)', 'lockUnlock()'), ('AGXDeviceUserClient::', 'Conn::'), ('NativeAdrenoClientRecord', 'ClientRecord'), ('std::', '')]


def statements(text):
    text = re.sub(r'/\*.*?\*/|//[^\n]*', '', text, flags=re.S)
    for a, b in SAME_NAMES:
        text = text.replace(a, b)
    text = re.sub(r' ?([^\w ]) ?', r'\1', re.sub(r'\s+', ' ', text))
    return [s for s in re.split(r'(?<=[;{}])', text) if s.strip()]


def differences(real, copy):
    out = []
    for name, signature in COPIES.items():
        a, b = statements(function_text(real, PINNED[name])), statements(function_text(copy, signature))
        out.append(f'[{name}]')
        for op, i, j, k, m in difflib.SequenceMatcher(None, a, b, autojunk=False).get_opcodes():
            if op != 'equal':
                out += [f'only real: {s}' for s in a[i:j]] + [f'only copy: {s}' for s in b[k:m]]
    return out


def pins(publish_cpp):
    text = Path(publish_cpp).read_text()
    return {k: hashlib.sha256(function_text(text, sig).encode()).hexdigest() for k, sig in PINNED.items()}


def corpus_input(corpus):
    """The text input of check-gpu-replay.cpp for one corpus file."""
    out = [f'stuck {corpus["stuck_fence"]}']
    for s in corpus['submissions']:
        ibs = ','.join(f'{i["iova"]:x}:{i["dwords"]}' for i in s['ibs'])
        out.append(f'sub {s["fence"]} {s["first_t"] if s["first_t"] is not None else 0} {s["word_count"]} {s["words_recorded"]} {ibs}')
        out.append(f'w {s["words"]}')
    return '\n'.join(out) + '\n'


def holds(values, line):
    key, op, want = line.split()
    have, want = values.get(key), int(want, 0)
    if have is None:
        return False
    return {'eq': have == want, 'ne': have != want, 'ge': have >= want, 'gt': have > want, 'le': have <= want, 'lt': have < want}[op]


def read_values(stdout):
    out = {}
    for line in stdout.splitlines():
        m = re.match(r'([A-Z][A-Z0-9_]*) (0x[0-9a-f]+|\d+)$', line)
        if m:
            out[m.group(1)] = int(m.group(2), 0)
    return out


def fmt(v):
    return '-' if v is None else hex(v) if v > 0xffff else str(v)


def judge(sc, values):
    """-> (verdict PASS|KNOWN-FAIL|FAIL, [lines])"""
    lines = []
    bad = [m for m in sc.get('match', []) if not holds(values, m)]
    for m in sc.get('match', []):
        lines.append(f'    phone-match {"ok  " if m not in bad else "FAIL"} {m}   (value {fmt(values.get(m.split()[0]))})')
    if bad:
        return 'FAIL', lines + ['    the host run diverges from what the phone showed']
    failing = [d for d in sc.get('desired', []) if not holds(values, d)]
    for d in sc.get('desired', []):
        lines.append(f'    desired     {"ok  " if d not in failing else "no  "} {d}   (value {fmt(values.get(d.split()[0]))})')
    if sc['expect'] == 'pass':
        return ('PASS' if not failing else 'FAIL'), lines
    if not failing:
        return 'FAIL', lines + [f'    fixed? every desired line now holds (issue {sc.get("issue", "?")}); the owner approves flipping it to pass']
    recorded = dict(kv.split('=') for kv in sc.get('known_fail', []))
    moved = [f'{k}: recorded {v}, now {fmt(values.get(k))}' for k, v in recorded.items() if fmt(values.get(k)) != v]
    if moved:
        return 'FAIL', lines + ['    the failure moved: ' + '; '.join(moved)]
    return 'KNOWN-FAIL', lines


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('-j', type=int, default=4)
    ap.add_argument('--no-cache', action='store_true')
    ap.add_argument('--wait-idle', action='store_true')
    ap.add_argument('--src', default=str(KIT), help='the scripts/log folder whose check-gpu-chain.py is the chain (default: this checkout)')
    ap.add_argument('--tier', choices=('full', 'fast'), default='full', help='accepted for unixnu_build.py test; the replay suite always runs everything')
    ap.add_argument('--verbose', action='store_true', help='print every KEY value line and all S4 ticks')
    opt = ap.parse_args()
    if opt.j < 1 or opt.j > 4:
        raise SystemExit('check-gpu-replay: -j 1..4')
    os.nice(max(0, NICE - os.nice(0)))
    subprocess.run(['ionice', '-c3', '-p', str(os.getpid())], check=False)
    began = time.monotonic()
    plan = tomllib.loads((HERE / 'scenarios.toml').read_text())
    R = chain_engine.load_runner(opt.src)
    adreno = Path(R.cg.ADRENO)
    now = pins(adreno / 'NativeAdrenoPublish.cpp')
    stale = [k for k, h in plan['standin'].items() if k in now and now[k] not in ([h] if isinstance(h, str) else h)]   # a list: the texts of several drivers in use, each read against the stand-in
    if stale:
        raise SystemExit(f'FAIL check-gpu-replay: stand-in out of date: {", ".join(stale)} of {adreno.name}/NativeAdrenoPublish.cpp changed since scenarios.toml pinned it.\n'
                         f'Re-read the stand-in in check-gpu-replay.cpp against the new text, then update the hashes in scenarios.toml:\n' +
                         '\n'.join(f'  {k} = "{now[k]}"' for k in stale))
    found = differences((adreno / 'NativeAdrenoPublish.cpp').read_text(), (HERE / 'check-gpu-replay.cpp').read_text())
    known = [l for l in (HERE / 'standin-differences.txt').read_text().splitlines() if l and not l.startswith('#')]
    if found != known:
        raise SystemExit('FAIL check-gpu-replay: the copied functions differ from the real ones in a way standin-differences.txt does not explain:\n' + '\n'.join(difflib.unified_diff(known, found, 'explained', 'found', lineterm='', n=0)))
    print(f'PASS stand-in: {len(COPIES)} copied functions equal the real ones but for {sum(not l.startswith("[") for l in known)} explained statements')
    chainlock.admit(opt.no_cache, opt.wait_idle, 'check-gpu-replay')
    cache = chaincache.Cache(not opt.no_cache)
    corpora = {p.stem: json.loads(p.read_text()) for p in sorted((HERE / 'corpus').glob('*.json'))}
    with tempfile.TemporaryDirectory() as t:
        work = Path(t)
        c = chain_engine.prepare(R, work, cache, opt.j)
        d = work / 'replay'; d.mkdir()
        shutil.copyfile(HERE / 'check-gpu-replay.cpp', d / 'check-gpu-replay.cpp')
        flags = ['-std=c++23', '-Wno-format', *c.flags, '-I', '../inc', *c.incs, '-I', '../kit']
        o = cache.object('clang++', 'check-gpu-replay.cpp', flags, d, d / 'replay.o')
        exe, sha = cache.binary('clang++', [('replay.o', o[1]), *c.objs], R.SAN, d, d / 'replay')
        results = {}

        def run(corpus_name, mode, env=None):
            key = (corpus_name, mode, tuple(sorted((env or {}).items())))
            if key not in results:
                f = d / f'{corpus_name}.txt'
                f.write_text(corpus_input(corpora[corpus_name]))
                e = {'ASAN_OPTIONS': 'detect_leaks=0', 'PATH': '/usr/bin', **(env or {})}
                r = subprocess.run([str(exe), str(f), mode], capture_output=True, text=True, errors='replace', env=e)
                if r.returncode:
                    raise SystemExit(f'FAIL check-gpu-replay: {corpus_name} {mode} exited {r.returncode}\n{r.stdout[-2000:]}\n{r.stderr[-4000:]}')
                results[key] = r.stdout
            return results[key]
        failed = 0
        print(f'REPLAY corpora: {", ".join(corpora)}')
        for name in plan['replay']['corpora']:
            out = run(name, 'check'); v = read_values(out)
            sub = corpora[name]['submissions']
            n = v['REPLAY_SUBMISSIONS_RECORDED']   # the log's board self-tests (IBs below the client window, CP switch check) are not client submissions: not replayed
            ok = (n > 0 and v['REPLAY_FENCE_MATCH'] == n and v['REPLAY_WORDCOUNT_MATCH'] == n and v['REPLAY_IBCOUNT_MATCH'] == n and v['REPLAY_WORDS_OTHER_MISMATCH'] == 0)
            print(f'{"PASS" if ok else "FAIL"} replay-check {name}: {v["REPLAY_SUBMISSIONS_RECORDED"]} recorded submissions through the real submit path '
                  f'(+{v["REPLAY_SUBMISSIONS_FILLER"]} filler for fences the log did not keep): fences {v["REPLAY_FENCE_MATCH"]}, word counts {v["REPLAY_WORDCOUNT_MATCH"]} (all of {n}), '
                  f'IB counts {v["REPLAY_IBCOUNT_MATCH"]} of {n} ({len(sub) - n} of the {len(sub)} log records are board self-tests, not replayed); ring words exact {v["REPLAY_WORDS_EXACT"]} of {v["REPLAY_WORDS_COMPARED"]} compared '
                  f'({v["REPLAY_WORDS_IB_ADDRESS_ONLY"]} IB address words differ, {v["REPLAY_WORDS_OTHER_MISMATCH"]} other; {v["REPLAY_INCOMPLETE_RECORDS"]} record(s) kept only a prefix)')
            for line in out.splitlines():
                if line.startswith('REPLAY_NOTE'):
                    print('    ' + line)
            failed += not ok
        for sc in plan['scenario']:
            env = {k: str(v) for k, v in sc.get('env', {}).items()}
            out = run(sc['corpus'], sc['mode'], env); v = read_values(out)
            verdict, lines = judge(sc, v)
            failed += verdict == 'FAIL'
            print(f'{verdict} {sc["name"]} ({sc["corpus"]}, {sc["mode"]}): {sc["steps"]}')
            print(f'    phone: {sc["observed"]}')
            if sc.get('assume'):
                print(f'    ASSUMPTION: {sc["assume"]}')
            print('\n'.join(lines))
            if sc['mode'] == 's4':
                ticks = [l for l in out.splitlines() if l.startswith('TICK ')]
                keep = ticks if opt.verbose else ticks[:8] + (['...'] if len(ticks) > 12 else []) + ticks[-4:]
                print('    hangCheck inputs per tick (the public ones; hang_fence_ and progress_retries_ are private):')
                for l in keep:
                    print('      ' + l.strip())
            if opt.verbose:
                print('\n'.join('    ' + l for l in out.splitlines() if not l.startswith('TICK ')))
        cache.evict()
        print(f'{"FAIL" if failed else "PASS"} check-gpu-replay: {len(plan["replay"]["corpora"])} replay checks, {len(plan["scenario"])} scenarios, {failed} failed')
        print(f'TIMING check-gpu-replay: {time.monotonic() - began:.0f} s, cache {"off" if opt.no_cache else "on"}; {cache.summary()}')
        if failed:
            raise SystemExit(1)


if __name__ == '__main__':
    main()
