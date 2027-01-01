#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""preflight.py: today's state passes, every planted mistake is found by the rule meant for it, and run-archive.py does not start the builder after a no.
The mistakes live in a compiler overlay, no file of the repo is touched. Needs the record of a passed archive build."""
import json, os, subprocess, sys, tempfile
from pathlib import Path
KIT = Path(__file__).resolve().parent; sys.path.insert(0, str(KIT)); import preflight as pf


def need(ok, what):
    if not ok: raise SystemExit(f'test_preflight: {what}')


def sub(f, a, b):
    t = f.read_text(); need(a in t, f'{f.name} has no "{a}" any more: fix the planted mistake'); return {f: t.replace(a, b)}


def main():
    rec = json.loads((pf.STORE / 'record.json').read_text()); tree, _ = pf.driver(True); scratch = os.environ.get('AMETHYST_SCRATCH')
    live, pub, sw = KIT / 'AmethystGpuLive.cpp', tree / 'NativeAdrenoPublish.cpp', KIT / 'AmethystSwitches.h'; gop = next((pf.DEV / 'drivers/NativeMobileDisplay').rglob('NativeGOPPresenter.cpp'))
    add = lambda f, t: {f: f.read_text() + '\n' + t + '\n'}
    cases = [   # name, the changed files, what must be said
        ('friend line removed', sub(pub, 'friend struct LongWaitHost;', ''), 'NativeAdrenoPublish.cpp does not compile'),
        ('broken header', add(sw, 'int broken('), 'does not compile'),
        ('call to a function nobody has', add(live, 'extern "C" void nobody_has_this(void); extern "C" void planted_a(void); void planted_a(void){nobody_has_this();}'), 'missing symbols in AmethystGpuLive.cpp: _nobody_has_this'),
        ('kernel function that is not in the lists', add(live, 'extern "C" void vnode_rele(void *); extern "C" void planted_b(void); void planted_b(void){vnode_rele(nullptr);}'), 'does not expect in AmethystGpuLive.cpp: _vnode_rele'),
        ('function renamed, still used', sub(pub, 'native_adreno_new_user_client', 'native_adreno_new_user_clienT'), '_native_adreno_new_user_client'),
        ('defined twice', {**add(live, 'extern "C" {int planted_c;}'), **add(pub, 'extern "C" {int planted_c;}')}, 'defined twice: _planted_c'),
        ('static initializer', add(live, 'struct PlantedS{int v;PlantedS():v(3){asm volatile("");}}; PlantedS planted_s;'), 'AmethystGpuLive.cpp: a static initializer'),
        ('display: function nobody has', add(gop, 'extern "C" void nobody_has_that(void); extern "C" void planted_d(void); void planted_d(void){nobody_has_that();}'), 'missing symbols in NativeGOPPresenter: _nobody_has_that')]

    def go(overlay):
        with tempfile.TemporaryDirectory(prefix='preflight-test-', dir=scratch) as d: return pf.check(rec, tree, Path(d), 8, overlay)[0]
    bad = go(None); need(not bad, f'the unchanged tree: {bad[:3]}')
    for name, overlay, want in cases:
        bad = go(overlay); need(any(want in b for b in bad), f'MISSED: {name}: {bad[:3]}')
    with tempfile.TemporaryDirectory(prefix='preflight-test-', dir=scratch) as d:      # run-archive.py: 1 = the builder never runs, 0 and 2 = it runs
        d = Path(d); arc = d / 'a.a'; b = d / 'b.py'; ran = d / 'ran'; okf = Path(f'{arc}.ok'); b.write_text(f'open({str(ran)!r}, "w"); open({str(arc)!r}, "w").write("x")\n')
        for code in (1, 0, 2, 77):
            for f in (ran, arc): f.unlink(missing_ok=True)
            okf.write_text('old'); p = d / 'p.py'; p.write_text(f'raise SystemExit({code})')
            q = subprocess.run([sys.executable, KIT / 'run-archive.py', b, d / 'l'], capture_output=True, text=True, env={**os.environ, 'AMETHYST_ARCHIVE': str(arc), 'AMETHYST_TEST_PREFLIGHT': str(p)})
            if code in (0, 2): need(q.returncode == 0 and ran.exists() and okf.exists(), f'preflight {code}: the build did not run: {q.stderr[-300:]}')
            else: need(q.returncode == 1 and not ran.exists() and not okf.exists() and 'NOT STARTED' in q.stderr, f'preflight {code}: the builder ran all the same')
    print(f'PASS test_preflight: the unchanged tree passes, {len(cases)} of {len(cases)} planted mistakes found, run-archive.py starts nothing after a no')


if __name__ == '__main__': main()
