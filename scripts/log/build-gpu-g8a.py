#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""G8a boot 1 (PLAN-gpu-G8.md §13, owner 2026-12-11): the W4b image (W4 Wi-Fi, amethyst-touch-pos=1) plus the G8 display archive
(XNU_G8_PRESENTER=1: the hand-off presenter, created only with sheng-fb-gpu=1) and the G8a judge (-801..-807, NativeGOPRow.h).
Gate, in order:
 1. check-gop-swap.c (swap state machine, hand-off gate, row, judge; ASan/UBSan) and the judge's mutants (each must make it FAIL);
 2. check-g8-wire.py on M1's plugin (the one the W4 add-on carries) and check-g8-binding.py (report only, nothing bound);
 3. source proofs: the presenter logs the judge's fail/verdict lines; the GPU watcher passes its fault and stuck flags;
 4. W4's gate (build-gpu-w4.py: Wi-Fi host tests, W3's gate, the GPU archive gpu-w3-build)."""
import os, shutil, subprocess, sys, tempfile
from pathlib import Path
KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
if __name__ == '__main__':   # disk guard (2026-12-11): refuse under 1 GiB free, warn under 5 GiB, stop the build tree under 1 GiB
    sys.path.insert(0, str(KIT)); import diskguard; diskguard.preflight('build-gpu-g8a'); diskguard.watch_self('build-gpu-g8a')
NMD = DEV / 'drivers/NativeMobileDisplay'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
JUDGE_MUTANTS = [
    ('attach deadline 240 s', '#define NGJ_ATTACH_S 180u', '#define NGJ_ATTACH_S 240u'),
    ('attach judged before 180 s', 'if (seconds >= NGJ_ATTACH_S && !c->completions)', 'if (!c->completions)'),
    ('presenter off ignored', 'else if (c->off) code = -802;', ''),
    ('pending swap ignored', 'else if (g->pending_ms > NGJ_PENDING_MS) code = -803;', ''),
    ('pending limit 2000 ms', '#define NGJ_PENDING_MS 1000u', '#define NGJ_PENDING_MS 2000u'),
    ('GPU fault ignored', 'else if (g->gpu_faults) code = -804;', ''),
    ('stuck job ignored', 'else if (g->gpu_stuck) code = -805;', ''),
    ('slow window ignored', 'else if (j->window_p95 > NGJ_SLOW_MS) code = -806;', ''),
    ('slow at 100 ms', 'else if (j->window_p95 > NGJ_SLOW_MS)', 'else if (j->window_p95 >= NGJ_SLOW_MS)'),
    ('window = totals', 'w[b] = c->lat[b] - j->prev[b];', 'w[b] = c->lat[b];'),
    ('window minimum 1', '#define NGJ_WINDOW_MIN 10u', '#define NGJ_WINDOW_MIN 1u'),
    ('offers floor ignored', 'else if (seconds >= NGJ_VERDICT_S && c->offers < NGJ_OFFERS_MIN) code = -807;', ''),
    ('offers judged early', 'else if (seconds >= NGJ_VERDICT_S && c->offers < NGJ_OFFERS_MIN)', 'else if (c->offers < NGJ_OFFERS_MIN)'),
    ('later failure replaces the first', 'if (code && !j->verdict) {', 'if (code) {'),
    ('reason table shifted', 'ngj_text[-801 - code]', 'ngj_text[-800 - code]'),
]


def gop_swap(hdr_dir, out):
    cmd = ['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', str(hdr_dir), str(NMD / 'Test/check-gop-swap.c'), '-o', str(out)]
    if subprocess.run(cmd, capture_output=True, text=True).returncode:
        return 'compile'
    r = subprocess.run([str(out)], capture_output=True, text=True, timeout=60)
    return 'pass' if r.returncode == 0 and 'PASS check-gop-swap' in r.stdout else 'fail'


with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    r = gop_swap(NMD, tmp / 'gop')
    if r != 'pass':
        raise SystemExit(f'check-gop-swap: {r}')
    print('PASS check-gop-swap (ASan/UBSan): swap state machine, hand-off gate, [g8] row, G8a judge -801..-807')
    row = (NMD / 'NativeGOPRow.h').read_text()
    caught = 0
    for name, old, new in JUDGE_MUTANTS:
        if row.count(old) != 1:
            raise SystemExit(f'judge mutant "{name}": anchor not unique ({row.count(old)})')
        m = tmp / 'm'
        shutil.rmtree(m, ignore_errors=True)
        m.mkdir()
        for f in NMD.glob('*.h'):
            shutil.copy(f, m / f.name)
        (m / 'NativeGOPRow.h').write_text(row.replace(old, new))
        got = gop_swap(m, tmp / 'mut')
        if got == 'pass':
            raise SystemExit(f'judge mutant "{name}" SURVIVED')
        caught += 1
    print(f'PASS judge mutants: {caught}/{len(JUDGE_MUTANTS)} caught')

for script in ('check-g8-wire.py', 'check-g8-binding.py'):
    r = subprocess.run([sys.executable, '-I', KIT / script], capture_output=True, text=True)
    last = (r.stdout.strip().splitlines() or [''])[-1]
    if r.returncode or not last.startswith('PASS'):
        raise SystemExit(f'{script} failed:\n{r.stdout[-2000:]}{r.stderr[-2000:]}')
    print(last[:200])

pres = (NMD / 'NativeGOPPresenter.cpp').read_text()
probe = (KIT / 'AmethystGpuCxProbe.cpp').read_text()
for what, ok in [
    ('presenter runs the judge at each row', 'const int failed=ngj_step(&judge,seconds,&c,&g);' in pres),
    ('presenter logs the fail line once per code', 'IOLog("AMETHYST G8: g8a fail %d at %u s: %s' in pres),
    ('presenter logs the verdict once at 600 s', 'if(seconds>=NGJ_VERDICT_S && !judge.final) {' in pres and 'AMETHYST G8: g8a verdict=%d at %u s' in pres),
    ('pending age only for a live, not expired swap', 'if(st.swap.offered && !st.swap.expired)' in pres),
    ('watcher passes fault and stuck flags', 'amethyst_gpu_g8_row(s.seconds, l.faults + (l.closed == AG7I_CLOSED_FAULT ? 1u : 0u), l.stuck);' in probe),
    ('weak declaration matches', 'extern "C" void amethyst_gpu_g8_row(unsigned, uint32_t, uint32_t) __attribute__((weak));' in probe),
    ('presenter definition matches', 'extern "C" void amethyst_gpu_g8_row(unsigned seconds,uint32_t gpuFaults,uint32_t gpuStuck)' in pres),
    ('the judge changes no presenter state', 'judge.' not in pres.split('void NativeGOPPresenter::logRow')[0].split('NgrJudge judge={};')[1]),
]:
    if not ok:
        raise SystemExit(f'source proof failed: {what}')
print('PASS G8a source proofs (8)')

rc = subprocess.run([sys.executable, KIT / 'build-gpu-w4.py']).returncode
if rc:
    raise SystemExit(f'build-gpu-w4.py failed: {rc}')
print('PASS G8a gate: G8 host checks + judge mutants + W4 gate (GPU archive gpu-w3-build)')
