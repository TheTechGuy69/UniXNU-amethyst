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
    ('pending swap ignored', 'else if (g->pending_ms > NGJ_PENDING_MS || c->overdue) code = -803;', ''),
    # G8a boot 4: -803 also for an overdue swap; -808 any presenter failure at 600 s; the [g8x] row
    ('overdue not judged', 'else if (g->pending_ms > NGJ_PENDING_MS || c->overdue) code = -803;', 'else if (g->pending_ms > NGJ_PENDING_MS) code = -803;'),
    ('failures not judged', 'else if (seconds >= NGJ_VERDICT_S && c->presenter_failures) code = -808;', ''),
    ('failures judged early', 'else if (seconds >= NGJ_VERDICT_S && c->presenter_failures) code = -808;', 'else if (c->presenter_failures) code = -808;'),
    ('-808 reason missing', 'code <= -801 && code >= -808 ?', 'code <= -801 && code >= -807 ?'),
    ('row: late not shown', '(unsigned long long)c->warm, (unsigned long long)c->late,', '(unsigned long long)c->warm, (unsigned long long)0,'),
    ('row: failures not shown', '(unsigned long long)c->dead, (unsigned long long)c->presenter_failures,', '(unsigned long long)c->dead, (unsigned long long)0,'),
    ('x row: deliver-done from offer', 'x->outcome != NGS_X_OVERDUE ? (long long)(x->done_ms - x->delivered_ms) : -1;', 'x->outcome != NGS_X_OVERDUE ? (long long)(x->done_ms - x->offered_ms) : -1;'),
    ('x row: depth not shown', '(unsigned long long)(x->done_ms - x->offered_ms), (int)x->depth,', '(unsigned long long)(x->done_ms - x->offered_ms), 0,'),
    ('x row: outcome names shifted', 'what[x->outcome >= 1 && x->outcome <= 4 ? x->outcome : 0]', 'what[x->outcome >= 1 && x->outcome <= 3 ? x->outcome + 1 : 0]'),
    ('pending limit 2000 ms', '#define NGJ_PENDING_MS 1000u', '#define NGJ_PENDING_MS 2000u'),
    ('GPU fault ignored', 'else if (g->gpu_faults) code = -804;', ''),
    ('stuck job ignored', 'else if (g->gpu_stuck) code = -805;', ''),
    ('slow window ignored', 'else if (j->window_p95 > NGJ_SLOW_MS) code = -806;', ''),
    ('slow at 100 ms', 'else if (j->window_p95 > NGJ_SLOW_MS)', 'else if (j->window_p95 >= NGJ_SLOW_MS)'),
    ('window = totals', 'w[b] = c->lat[b] - j->prev[b];', 'w[b] = c->lat[b];'),
    ('window minimum 1', '#define NGJ_WINDOW_MIN 10u', '#define NGJ_WINDOW_MIN 1u'),
    # G8b-1: the [g8i] interval window (NativeGOPRow.h)
    ('g8i idle gaps counted as intervals', '    if (d >= NGI_IDLE_US) {++v->idle; return;}\n', '    if (d >= NGI_IDLE_US) {++v->idle; ++v->n; return;}\n'),
    ('g8i skips from 1 period', '    if (periods > 1u) {v->skipped += periods - 1u;', '    if (periods > 0u) {v->skipped += periods;'),   # G8b-3 anchor (total_skipped beside it)
    ('g8i skips truncated', 'const uint64_t periods = (d + NGI_PERIOD_US / 2u) / NGI_PERIOD_US;', 'const uint64_t periods = d / NGI_PERIOD_US;'),
    ('g8i window never resets', '    for (uint32_t b = 0; b < NGI_BINS; ++b) v->hist[b] = 0;\n    v->n = 0; v->idle = 0; v->max_us = 0; v->skipped = 0; v->last_us = keep; v->cpu_base = cpu;', '    v->last_us = keep;'),
    ('g8i first offer an interval', '    if (!last || now_us <= last) return;', '    if (now_us <= last) return;'),
    ('g8i dropped = totals', 'const uint64_t dropped = cpu >= v->cpu_base ? cpu - v->cpu_base : 0;', 'const uint64_t dropped = cpu;'),
    ('g8i p95 = p50', 'const uint32_t p50 = ngi_pct(v, 50), p95 = ngi_pct(v, 95);', 'const uint32_t p50 = ngi_pct(v, 50), p95 = ngi_pct(v, 50);'),
    ('g8i bin 0.5 ms', '#define NGI_BIN_US 250u', '#define NGI_BIN_US 500u'),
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
    ('every expiry warm', 'if (ngs_warmup(s, s->swap.sequence)) ++s->warm;   // G8a boot 4', '++s->warm;   // G8a boot 4'),
    ('every expiry a failure again (boot 3)', 'if (ngs_warmup(s, s->swap.sequence)) ++s->warm;   // G8a boot 4', 'if (ngs_warmup(s, s->swap.sequence)) ++s->warm; else ngs_fail(s, a);   // G8a boot 4'),
    ('warm-up without the presenter setting', 'sequence >= 1 && sequence <= s->warmup_swaps && sequence <= NGS_WARMUP_SWAPS', 'sequence >= 1 && sequence <= NGS_WARMUP_SWAPS'),
    ('warm row twice', '    if (!w || w->completed) return 0;', '    if (!w) return 0;'),
    ('warm offer time not kept', '{NgsWarmFrame *w = ngs_warm_frame(s, n.sequence); if (w) w->offered_ms = now_ms;}', ''),
    ('warm expiry not marked', '{NgsWarmFrame *w = ngs_warm_frame(s, s->swap.sequence); if (w) w->expired = 1;}', ''),
    # G8a boot 4 (owner 2026-12-12): late is not a failure; late-bad, dead and overdue are (once each swap); [g8x] rows
    ('late completion counted as a failure', 'else if (!ngs_warmup(s, done.sequence) && !done.overdue) ++s->late;', 'else if (!ngs_warmup(s, done.sequence) && !done.overdue) {++s->late; ngs_fail(s, a);}'),
    ('late not counted', 'else if (!ngs_warmup(s, done.sequence) && !done.overdue) ++s->late;', 'else if (0) ++s->late;'),
    ('late error not a failure', 'if (status) {++s->late_bad; if (!done.overdue) ngs_fail(s, a);}', 'if (status) {++s->late_bad;}'),
    ('late error after overdue counted twice', 'if (status) {++s->late_bad; if (!done.overdue) ngs_fail(s, a);}', 'if (status) {++s->late_bad; ngs_fail(s, a);}'),
    ('dead not a failure', '        if (!done.overdue) {ngs_fail(s, a); ngs_x(s, &done, NGS_X_DEAD, NGS_STATUS_ABORTED, now_ms, a);}', '        if (!done.overdue) {ngs_x(s, &done, NGS_X_DEAD, NGS_STATUS_ABORTED, now_ms, a);}'),
    ('overdue at 2000 ms', '#define NGS_OVERDUE_MS 1000u', '#define NGS_OVERDUE_MS 2000u'),
    ('overdue not a failure', '    ++s->overdue;\n    ngs_fail(s, a);\n', '    ++s->overdue;\n'),
    ('overdue twice', 'if (!s->swap.offered || !s->swap.expired || s->swap.overdue ||', 'if (!s->swap.offered || !s->swap.expired ||'),
    ('overdue before the expiry', 'if (!s->swap.offered || !s->swap.expired || s->swap.overdue ||', 'if (!s->swap.offered || s->swap.overdue ||'),
    ('overdue warm-up swaps fail', '    s->swap.overdue = 1;\n    if (ngs_warmup(s, sequence)) return NGS_OK;\n', '    s->swap.overdue = 1;\n'),
    ('x rows unlimited', 'if (ngs_warmup(s, w->sequence) || s->x_rows >= NGS_X_ROWS) return;', 'if (ngs_warmup(s, w->sequence)) return;'),
    ('x rows for warm-up swaps', 'if (ngs_warmup(s, w->sequence) || s->x_rows >= NGS_X_ROWS) return;', 'if (s->x_rows >= NGS_X_ROWS) return;'),
    ('x row depth not kept', 'a->x.delivered = w->delivered; a->x.outcome = outcome; a->x.status = status; a->x.depth = w->depth;', 'a->x.delivered = w->delivered; a->x.outcome = outcome; a->x.status = status; a->x.depth = -1;'),
    # GR-1b (owner 2026-12-24): the hang window and the finished-frame number
    ('hang window: failures count at once', '    if (s->window) {++s->window_failures; return;}\n', ''),
    ('hang window: never counted', '    for (unsigned i = 0; i < failures; ++i) ngs_fail(s, a);\n', ''),
    ('hang window: overdue stays', 's->forgiven += failures; s->overdue = s->window_overdue; return;', 's->forgiven += failures; return;'),
    ('an error counts as a finished frame', '    if (!status) s->last_done = done.sequence;', '    s->last_done = done.sequence;'),
    ('delivery time not kept', '    if (rc == NGS_OK) s->swap.delivered_at_ms = now_ms;\n', '\n'),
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
    print('PASS check-gop-swap (ASan/UBSan): swap state machine, hand-off gate, [g8] row, G8a judge -801..-808, boot 4 late/overdue/dead + [g8x]')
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
    ('presenter runs the judge at each row', 'int failed=ngj_step(&judge,seconds,&c,&g);' in pres),   # G8b-2: not const (-816 after it)
    ('presenter logs the fail line once per code', 'IOLog("AMETHYST G8: g8a fail %d at %u s: %s' in pres),
    ('presenter logs the verdict once at 600 s', 'if(seconds>=NGJ_VERDICT_S && !judge.final) {' in pres and 'AMETHYST G8: g8a verdict=%d at %u s' in pres),
    ('pending age for any live swap, expired too (boot 4)', 'const bool undecided=ngs_undecided(&st,ngsNowMs());   // gr2b\n    if(st.swap.offered && !st.window && !undecided){const uint64_t now=ngsNowMs();g.pending_ms=' in pres
        and 'return s->rule && !s->window && s->swap.offered && s->swap.overdue && ' in (NMD / 'NativeGOPSwap.h').read_text()),
    ('watcher passes fault and stuck flags', 'amethyst_gpu_g8_row(s.seconds, l.faults + (l.closed == AG7I_CLOSED_FAULT ? 1u : 0u), l.stuck);' in probe),
    ('weak declaration matches', 'extern "C" void amethyst_gpu_g8_row(unsigned, uint32_t, uint32_t) __attribute__((weak));' in probe),
    ('presenter definition matches', 'extern "C" void amethyst_gpu_g8_row(unsigned seconds,uint32_t gpuFaults,uint32_t gpuStuck)' in pres),
    # G8a boot 2
    ('presenter sets the warm-up (swaps 1..4)', 'st.warmup_swaps=NGS_WARMUP_SWAPS;' in pres),
    ('delivery time kept for warm-up swaps', 'ngs_deliver_at(&st,&sequence,ngsNowMs())!=NGS_OK) {IOLockUnlock(gate);return kIOReturnNotReady;}\n    ngs_warm_delivered(&st,sequence,ngsNowMs());' in pres),
    # G8a boot 4
    ('expiry re-arms the timer for the overdue check, under gate', ('if(ngs_expire(&p->st,seq,ngsNowMs(),&a)==NGS_OK) {\n        uint64_t later;clock_interval_to_deadline(NGS_OVERDUE_MS-NGS_DEADLINE_MS,kMillisecondScale,&later);\n        thread_call_enter1_delayed(p->expiry,sequence,later);\n    } else ngs_overdue(&p->st,seq,ngsNowMs(),&a);\n    p->publish();\n    IOLockUnlock(p->gate);' in pres
        or 'if(ngs_expire(&p->st,seq,ngsNowMs(),&a)==NGS_OK) {\n        uint64_t later;clock_interval_to_deadline(NGS_OVERDUE_MS-NGS_DEADLINE_MS,kMillisecondScale,&later);\n        thread_call_enter1_delayed(p->expiry,sequence,later);\n    } else overdue=ngs_overdue(&p->st,seq,ngsNowMs(),&a)==NGS_OK && a.x_row;\n    p->publish();\n    IOLockUnlock(p->gate);' in pres
        or 'if(ngs_expire(&p->st,seq,ngsNowMs(),&a)==NGS_OK) {\n        uint64_t later;clock_interval_to_deadline(NGS_OVERDUE_MS-NGS_DEADLINE_MS,kMillisecondScale,&later);\n        thread_call_enter1_delayed(p->expiry,sequence,later);\n    } else overdue=ngs_overdue(&p->st,seq,ngsNowMs(),&a)==NGS_OK && !ngs_warmup(&p->st,seq) && ngpOverdueRows<NGP_OVERDUE_ROWS;\n    if(overdue)++ngpOverdueRows;\n    p->publish();\n    IOLockUnlock(p->gate);' in pres
        # kb13: a frame let go at the deadline has no second look; every other one keeps the timer exactly as before
        or 'if(ngs_expire(&p->st,seq,ngsNowMs(),&a)==NGS_OK) {\n#if AMETHYST_G8D\n        if(a.evicted)ngd_done(&g8dDamage,0,1,0,0,0,0,0);   // kb13: not copied: the next one is whole\n#endif\n        if(a.evicted) {}   // kb13: gone, no second look; the next offer arms the timer for itself\n        else {uint64_t later;clock_interval_to_deadline(NGS_OVERDUE_MS-NGS_DEADLINE_MS,kMillisecondScale,&later);\n        thread_call_enter1_delayed(p->expiry,sequence,later);}\n    } else overdue=ngs_overdue(&p->st,seq,ngsNowMs(),&a)==NGS_OK && !ngs_warmup(&p->st,seq) && ngpOverdueRows<NGP_OVERDUE_ROWS;\n    if(overdue)++ngpOverdueRows;\n    p->publish();\n    IOLockUnlock(p->gate);' in pres)),   # G8b-3b keeps the overdue result for its busy row; G8b-4: its own row budget
    ('completion and abandon pass the clock', 'ngs_complete_at(&st,sequence,status,ngsNowMs(),&a);' in pres and 'ngs_abandon_at(&st,ngsNowMs(),&a);' in pres),
    ('[g8x] rows logged from the action', 'if(a.x_row){char line[200];if(ngr_x_row(line,sizeof line,&a.x)>0)IOLog("AMETHYST G8: %s\\n",line);}' in pres),
    ('offer keeps the backlog', 'st.swap.depth=native_legacy_backlog;' in pres),
    ('row counters copied', 'c.late=st.late;c.late_bad=st.late_bad;c.overdue=st.window?st.window_overdue:st.overdue-(undecided?1:0);c.dead=st.dead;c.presenter_failures=st.failures-(undecided && st.failures?1:0);' in pres),
    ('row buffer 448', 'char row[448];' in pres),
    ('display publishes the backlog per swap', 'if(newSwap)native_legacy_backlog=known?(int32_t)(submitted-retired):-1;' in (NMD / 'NativeLegacyDisplay.cpp').read_text()),
    ('touch =2 turns the phase rows on (=1 unchanged)', 'touchPos.on=hidEnabled && PE_parse_boot_argn("amethyst-touch-pos",&pos,sizeof pos) && (pos==1 || pos==2);touchPos.phase=touchPos.on && pos==2;'
                                                        in (KIT / 'AmethystTouchEvents.cpp').read_text()),
    ('[g8w] row after a valid completion only', 'const int warmRow=rc==NGS_OK && ngs_warm_completed(&st,sequence,status,ngsNowMs(),&warm);' in pres
                                                and 'if(warmRow){char line[128];if(ngr_warm_row(line,sizeof line,(unsigned)sequence,&warm)>0)IOLog("AMETHYST G8: %s\\n",line);}' in pres),
    ('stage status hook defined', 'extern "C" int amethyst_stage_status(int *on,int *verdict,uint64_t *cpu)' in pres),
    ('the judge changes no presenter state', 'judge.' not in pres.split('void NativeGOPPresenter::logRow')[0].split('NgrJudge judge={};')[1]),
]:
    if not ok:
        raise SystemExit(f'source proof failed: {what}')
print('PASS G8a source proofs (20)')

rc = subprocess.run([sys.executable, KIT / 'build-gpu-w4.py']).returncode
if rc:
    raise SystemExit(f'build-gpu-w4.py failed: {rc}')
print('PASS G8a gate: G8 host checks + judge mutants + W4 gate (GPU archive gpu-w3-build)')
