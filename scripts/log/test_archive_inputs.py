#!/usr/bin/env python3
"""archive_inputs.py and run-archive.py: one byte changed in EVERY input must be noticed, and a record that cannot be trusted is never used.
Needs a record of a finished archive job. Nothing real is changed: the byte is flipped between reading and hashing. usage: test_archive_inputs.py"""
import copy, hashlib, json, os, subprocess, sys, tempfile, time
from pathlib import Path
KIT = Path(__file__).resolve().parent; sys.path.insert(0, str(KIT)); import archive_inputs as ai
def need(ok, what):
    if not ok: raise SystemExit('FAIL ' + what)
def kind(n):
    for k, t in (('patch', ('/patches/', ':patches/')), ('driver', ('NativeAdreno-',)), ('Wi-Fi module', ('vendor/asteroids-wifi',)), ('XNU header', ('xnu-work', '/fakeroot/', 'ios-obj'))):
        if any(x in n for x in t): return k
    if n.startswith('/') or '/bin/' in n: return 'tool' if not n.endswith('.h') else 'compiler header'
    if n.endswith('.py'): return 'script'
    if n.endswith('.txt'): return 'pin or import list'
    return 'header' if n.endswith(('.h', '.hpp', '.inc')) else 'source' if n.endswith(('.c', '.cpp', '.mm', '.S')) else 'other file'
def flips(d, builder, cur):
    """Every file input: its bytes with one bit of one byte in the middle turned, through the real compare."""
    paths, seen = {}, {}
    def note(p): h = ai.sha(p); paths[ai.short(p)] = Path(p); return h
    ai.now(builder, d['commands'], digest=note); count = {}
    for n, p in paths.items():
        b = bytearray(p.read_bytes()); 
        if b: b[len(b) // 2] ^= 1
        else: b = bytearray(b'x')
        cls = 'made' if n in cur['made'] else 'read'; c = {'made': dict(cur['made']), 'read': dict(cur['read'])}; c[cls][n] = hashlib.sha256(b).hexdigest()
        what, why = ai.decide(builder, current=lambda _: c, out=lambda: d['outputs'])
        need((what, why) == (('rebuild' if cls == 'made' else 'reuse'), [f'changed: {n}']), f'one byte in {n}: {what} {why[:2]}'); k = (cls, kind(n)); count[k] = count.get(k, 0) + 1
    return count
def main():
    d = json.loads(ai.RECORD.read_text()); builder = KIT / d['builder']; cur = {k: d[k] for k in ('made', 'read')}; same = lambda _: cur; good = lambda: d['outputs']
    t = time.time(); what, why = ai.decide(builder); need(what == 'reuse', f'nothing changed, but {what}: {why[:5]}'); print(f'PASS nothing changed: reuse, decided in {time.time() - t:.1f} s; read by tests only and changed: {len(why)}')
    count = flips(d, builder, cur); print(f'PASS one byte in each of {sum(count.values())} files noticed: ' + ', '.join(f'{k} {n} ({"rebuild" if c == "made" else "its tests"})' for (c, k), n in sorted(count.items())))
    need({'patch', 'driver', 'Wi-Fi module', 'XNU header', 'tool', 'script', 'pin or import list', 'header', 'source'} <= {k for c, k in count if c == 'made'}, f'a kind is missing: {count}')
    # not files: a flag, a switch, the builder, an output, one new header that hides another
    c = copy.deepcopy(d['commands']); c[0]['argv'][-1] += ' '; n = ai.now(builder, c, reads=lambda _: ai.compiler_reads(d['commands'])); need(any('command and flags' in x for x in ai.compare(cur['made'], n['made'])), 'a changed flag')
    n = ai.now(builder, d['commands'], env=dict(os.environ, AMETHYST_GR2F='0')); need(ai.compare(cur['made'], n['made']) == ['changed: switches (AMETHYST_*)'], 'a changed switch')
    need(ai.decide(KIT / 'build-gpu-gr2c.py')[0] == 'rebuild', 'another builder')
    for o in ai.OUTPUTS: need(ai.decide(builder, current=same, out=lambda: dict(d['outputs'], **{o: '0'}))[0] == 'rebuild', f'a changed output {o}')
    with tempfile.TemporaryDirectory(prefix='inputs-', dir=Path.home() / 'unixnu/work') as tmp:
        tmp = Path(tmp); (tmp / 'a').mkdir(); (tmp / 'b').mkdir(); (tmp / 'b/x.h').write_text('int x;'); (tmp / 's.c').write_text('#include "x.h"\n')
        cmd = [dict(src=str(tmp / 's.c'), obj='s.o', cwd=str(tmp), argv=['clang', '-c', '-I', 'a', '-I', 'b', 's.c', '-o', 's.o'])]
        need((tmp / 'b/x.h').resolve() in ai.compiler_reads(cmd), 'the header is not listed'); (tmp / 'a/x.h').write_text('int y;'); got = ai.compiler_reads(cmd)
        need((tmp / 'a/x.h').resolve() in got and (tmp / 'b/x.h').resolve() not in got, 'a header that hides another')
        # records that cannot be trusted
        bad = {'no record': None, 'cut in half': json.dumps(d)[:len(json.dumps(d)) // 2], 'a failed run': json.dumps(dict(d, passed=False)), 'another version': json.dumps(dict(d, version=0)),
               'no inputs': json.dumps({k: v for k, v in d.items() if k != 'made'}), 'no commands': json.dumps(dict(d, commands=[]))}
        for name, text in bad.items():
            f = tmp / 'r.json'; f.unlink(missing_ok=True)
            if text is not None: f.write_text(text)
            need(ai.decide(builder, record=f)[0] == 'rebuild', f'{name}: reused')
        def broken(_): raise ai.CannotTell('x')
        need(ai.decide(builder, current=broken)[0] == 'rebuild', 'cannot tell: reused')
        c = copy.deepcopy(d['commands']); c[0]['argv'].append('-I/none'); c[0]['src'] = c[0]['argv'][-1]; c[0]['argv'].append('/none.c')
        try: ai.compiler_reads(c); need(False, 'a compile that fails')
        except ai.CannotTell: pass
        ai.now(builder, d['commands'], started=time.time())   # nothing is newer than this moment: accepted
        try: ai.now(builder, d['commands'], started=1); need(False, 'a file changed during the build')
        except ai.CannotTell: pass
        # the two halves: each can fail, the RAM limit repeats the checks alone
        b = tmp / 'b.py'; arc = tmp / 'a.a'
        def go(body, **env):
            for f in (arc, Path(str(arc) + '.ok')): f.unlink(missing_ok=True)
            b.write_text('import os,sys,time\nfrom pathlib import Path\nL=os.environ.get("AMETHYST_LANE")\nA=Path(os.environ["AMETHYST_ARCHIVE"])\n' + body)
            q = subprocess.run([sys.executable, KIT / 'run-archive.py', b, tmp / 'l.log'], capture_output=True, text=True, env=dict(os.environ, AMETHYST_ARCHIVE=str(arc), AMETHYST_TEST_HALVES='1', **env))
            return q.returncode, q.stdout + q.stderr, Path(str(arc) + '.ok').is_file()
        rc, t, ok = go('print("half",L)\nif L=="build":time.sleep(1);A.write_text("x")\n'); need(rc == 0 and ok and 'two halves' in t and 'half checks' in (tmp / 'l.log').read_text(), f'halves good: {t}')
        rc, t, ok = go('if L=="checks":sys.exit("a check said no")\ntime.sleep(3);A.write_text("x")\n'); need(rc and not ok and 'a check said no' in t, f'the checks half failed: {rc} {t}')
        rc, t, ok = go('if L=="checks":time.sleep(1);sys.exit("late no")\nA.write_text("x")\n'); need(rc and not ok and 'late no' in t, f'the checks half failed after the archive: {rc} {t}')
        rc, t, ok = go('if L=="build":A.write_text("x");sys.exit("build no")\ntime.sleep(3)\n'); need(rc and not ok and 'build no' in t, f'the build half failed: {rc} {t}')
        rc, t, ok = go('Path(sys.argv[0]+"."+L).open("a").write("x")\nif L=="build":time.sleep(2);A.write_text("x")\nelse:time.sleep(1)\n', AMETHYST_MAX_RAM_GB='0.1'); need(rc == 0 and ok and 'again alone' in t, f'RAM limit: {rc} {t}')
        rc, t, ok = go('f=Path(sys.argv[0]+".n")\nif L=="build":time.sleep(2);f.write_text("");A.write_text("x")\nelif f.exists():sys.exit("second time no")\nelse:time.sleep(9)\n', AMETHYST_MAX_RAM_GB='0.1'); need(rc and not ok and 'second time no' in t, f'RAM limit, then a failure: {rc} {t}')
    print('PASS a flag, a switch, the builder, each output, a hiding header, 6 bad records, a file changed during the build, the two halves (3 failures, RAM limit twice)')
if __name__ == '__main__': main()
