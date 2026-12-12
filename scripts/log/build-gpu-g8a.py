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
    ('offers floor ignored', 'else if (seconds >= NGJ_VERDICT_S && (c->offers < NGJ_OFFERS_MIN || !ngj_coverage_ok(c))) code = -807;', ''),
    ('offers judged early', 'else if (seconds >= NGJ_VERDICT_S && (c->offers < NGJ_OFFERS_MIN', 'else if ((c->offers < NGJ_OFFERS_MIN'),
    # G8a boot 3: the -807 coverage rule
    ('offers floor 1000 again', '#define NGJ_OFFERS_MIN 300u', '#define NGJ_OFFERS_MIN 1000u'),
    ('coverage not judged', ' || !ngj_coverage_ok(c))) code = -807;', ')) code = -807;'),
    ('coverage 3%', '#define NGJ_CPU_PCT 2u', '#define NGJ_CPU_PCT 3u'),
    ('warm expiries not excused', 'return cpu > c->warm ? cpu - c->warm : 0;', 'return cpu;'),
    ('refused frames not counted as frames', 'return c->offers + c->refused + c->refused_off;', 'return c->offers;'),
    ('coverage strict at the edge', '* 100u <= ngj_frames(c) * NGJ_CPU_PCT;', '* 100u < ngj_frames(c) * NGJ_CPU_PCT;'),
    ('later failure replaces the first', 'if (code && !j->verdict) {', 'if (code) {'),
    ('reason table shifted', 'ngj_text[-801 - code]', 'ngj_text[-800 - code]'),
    # G8a boot 2: the [g8w] row
    ('warm row: deliver-complete from offer', '(long long)(w->completed_ms - w->delivered_ms) : -1;', '(long long)(w->completed_ms - w->offered_ms) : -1;'),
    ('warm row: expired not shown', 'sequence, od, dc, w->expired, (unsigned)w->status);', 'sequence, od, dc, 0, (unsigned)w->status);'),
]
# G8a boot 2 (owner 2026-12-11): the warm-up covers swaps 1..4 only; an expiry after it, a GPU error or a client death always count.
SWAP_MUTANTS = [
    ('warm-up 5 swaps', '#define NGS_WARMUP_SWAPS 4u', '#define NGS_WARMUP_SWAPS 5u'),
    ('warm-up 3 swaps', '#define NGS_WARMUP_SWAPS 4u', '#define NGS_WARMUP_SWAPS 3u'),
    ('every expiry warm', 'if (s->swap.sequence <= s->warmup_swaps) ++s->warm; else ngs_fail(s, a);', '++s->warm;'),
    ('warm expiry is also a failure', 'if (s->swap.sequence <= s->warmup_swaps) ++s->warm; else ngs_fail(s, a);', 'if (s->swap.sequence <= s->warmup_swaps) ++s->warm; ngs_fail(s, a);'),
    ('warm-up without the presenter setting', 'sequence >= 1 && sequence <= s->warmup_swaps && sequence <= NGS_WARMUP_SWAPS', 'sequence >= 1 && sequence <= NGS_WARMUP_SWAPS'),
    ('warm row twice', '    if (!w || w->completed) return 0;', '    if (!w) return 0;'),
    ('warm offer time not kept', '{NgsWarmFrame *w = ngs_warm_frame(s, n.sequence); if (w) w->offered_ms = now_ms;}', ''),
    ('warm expiry not marked', '{NgsWarmFrame *w = ngs_warm_frame(s, s->swap.sequence); if (w) w->expired = 1;}', ''),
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
    caught = 0
    for header, mutants in (('NativeGOPRow.h', JUDGE_MUTANTS), ('NativeGOPSwap.h', SWAP_MUTANTS)):
        text = (NMD / header).read_text()
        for name, old, new in mutants:
            if text.count(old) != 1:
                raise SystemExit(f'mutant "{name}": anchor not unique in {header} ({text.count(old)})')
            m = tmp / 'm'
            shutil.rmtree(m, ignore_errors=True)
            m.mkdir()
            for f in NMD.glob('*.h'):
                shutil.copy(f, m / f.name)
            (m / header).write_text(text.replace(old, new))
            got = gop_swap(m, tmp / 'mut')
            if got == 'pass':
                raise SystemExit(f'mutant "{name}" ({header}) SURVIVED')
            caught += 1
    print(f'PASS judge + warm-up mutants: {caught}/{len(JUDGE_MUTANTS) + len(SWAP_MUTANTS)} caught')
    # G8a boot 2: the on-screen stage status (AmethystStageScreen.h)
    r = subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', str(KIT), str(KIT / 'check-stage-screen.c'), '-o', str(tmp / 'stage')],
                       capture_output=True, text=True)
    r = r if r.returncode else subprocess.run([str(tmp / 'stage')], capture_output=True, text=True)
    if r.returncode or 'PASS check-stage-screen' not in r.stdout:
        raise SystemExit(f'check-stage-screen FAILED\n{r.stdout[-2000:]}{r.stderr[-2000:]}')
    print(r.stdout.strip().splitlines()[-1])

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
    # G8a boot 2
    ('presenter sets the warm-up (swaps 1..4)', 'st.warmup_swaps=NGS_WARMUP_SWAPS;' in pres),
    ('delivery time kept for warm-up swaps', 'ngs_deliver(&st,&sequence)!=NGS_OK) {IOLockUnlock(gate);return kIOReturnNotReady;}\n    ngs_warm_delivered(&st,sequence,ngsNowMs());' in pres),
    ('[g8w] row after a valid completion only', 'const int warmRow=rc==NGS_OK && ngs_warm_completed(&st,sequence,status,ngsNowMs(),&warm);' in pres
                                                and 'if(warmRow){char line[128];if(ngr_warm_row(line,sizeof line,(unsigned)sequence,&warm)>0)IOLog("AMETHYST G8: %s\\n",line);}' in pres),
    ('stage status hook defined', 'extern "C" int amethyst_stage_status(int *on,int *verdict,uint64_t *cpu)' in pres),
    ('the judge changes no presenter state', 'judge.' not in pres.split('void NativeGOPPresenter::logRow')[0].split('NgrJudge judge={};')[1]),
]:
    if not ok:
        raise SystemExit(f'source proof failed: {what}')
print('PASS G8a source proofs (12)')

rc = subprocess.run([sys.executable, KIT / 'build-gpu-w4.py']).returncode
if rc:
    raise SystemExit(f'build-gpu-w4.py failed: {rc}')
print('PASS G8a gate: G8 host checks + judge mutants + W4 gate (GPU archive gpu-w3-build)')
