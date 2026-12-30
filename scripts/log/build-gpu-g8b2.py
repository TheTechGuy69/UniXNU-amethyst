#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""G8b-2 (PLAN-gpu-G8.md §13.8-13.9, owner 2026-12-13): G8b-1 + the KB-1 fix, the freeze probe, the scanout check after the completion and the
per-frame timing in the plugin (patches/plugin/g8b2-plugin.patch on UniXNU bd4766ae's AdrenoMetal 243d63c + GopFramebuffer e47c1b8, and
package/AsteroidsMetalPlugin.mm: one CI run), and in the kernel NativeAdreno 25a3360 (status rows from the first call, last call time,
timeout selector; FAR record FSR/FAR), the probe's text lines, the -816 UI-frozen rule and verdict, the [g8t] timing row. Gate, in order:
 1. check-g8b2-status.c against the pinned NativeAdrenoStatusLog.h, and its mutants;
 2. check-g8b2-watch.c (the -816 rule, the stable text lines), and its mutants;
 3. check-g8b2-timing.c (the timing word, [g8t], the -816 verdict), and its mutants (NativeGOPTiming.h, NativeGOPWire.h, NativeGOPRow.h);
 4. the plugin patch applied to pristine copies of the CI ref's sources (git archive of the pins, scripts/plugin_overlay.py), then
    check-g8b2-waiters.cpp (ThreadSanitizer) against the patched NativeBridgeWaiters.h, and its mutants;
 5. source proofs on the patched plugin sources, the plugin, the kernel and the image script;
 6. build-gpu-g8a.py with AMETHYST_G8B2=1 (G8a's gate; the GPU archive from the 25a3360 tree)."""
import os, re, shutil, subprocess, sys, tempfile
from pathlib import Path
KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
PROJECT = KIT.parents[2]
if __name__ == '__main__':
    sys.path.insert(0, str(KIT)); import diskguard; diskguard.preflight('build-gpu-g8b2'); diskguard.watch_self('build-gpu-g8b2')
sys.path.insert(0, str(DEV / 'scripts'))
import plugin_overlay
NMD = DEV / 'drivers/NativeMobileDisplay'
# G8b-3 (build-gpu-g8b3.py sets AMETHYST_G8B3=1): the same gate on the G8b-3 NativeAdreno tree (its status log adds a busy count only).
REV = (KIT / ('gpu-g9a-pin.txt' if os.environ.get('AMETHYST_G9A') == '1' else 'gpu-gr2f-pin.txt' if os.environ.get('AMETHYST_GR2F') == '1' else 'gpu-gr2c-pin.txt' if os.environ.get('AMETHYST_GR2C') == '1' else 'gpu-gr2b-pin.txt' if os.environ.get('AMETHYST_GR2B') == '1' else 'gpu-gr2-pin.txt' if os.environ.get('AMETHYST_GR2') == '1' else 'gpu-gr1b-pin.txt' if os.environ.get('AMETHYST_GR1B') == '1' else 'gpu-gr1a2-pin.txt' if os.environ.get('AMETHYST_GR1A2') == '1' else 'gpu-gr1a-pin.txt' if os.environ.get('AMETHYST_GR1A') == '1' else 'gpu-g8b5-pin.txt' if os.environ.get('AMETHYST_G8B5') == '1' else 'gpu-g8b4-pin.txt' if os.environ.get('AMETHYST_G8B4') == '1' else 'gpu-g8b3b-pin.txt' if os.environ.get('AMETHYST_G8B3B') == '1' else 'gpu-g8b3-pin.txt' if os.environ.get('AMETHYST_G8B3') == '1'
             else 'gpu-g8b2-pin.txt')).read_text().strip()
TREE = PROJECT / f'.scratch/gpu-src/NativeAdreno-{REV[:7]}'
UNIXNU = PROJECT / 'UniXNU'
CI_REF = 'bd4766ae2cc27035a4c0f96360a5dd74a2e5b858'                     # gpu-addon.yml's unixnu_ref default
PINS = {'AdrenoMetal': '243d63cf43305a85c8119b66b49cb7df4b30b019', 'GopFramebuffer': 'e47c1b8de169cd2bd0b885c7d85e433010e3cdf2'}
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
if len(REV) != 40 or not (TREE / 'NativeAdrenoStatusLog.h').is_file(): raise SystemExit(f'no pinned tree {TREE}')

STATUS_MUTANTS = [
    ('no row from a success', '    struct NativeAdrenoStatusRow *r = nasl_row(l, key, name);\n    if (!r) return;\n    ++r->calls;\n    r->last_call_ms = now_ms;\n    if (!status) return;',
     '    if (!status) return;\n    struct NativeAdrenoStatusRow *r = nasl_row(l, key, name);\n    if (!r) return;\n    ++r->calls;\n    r->last_call_ms = now_ms;'),
    ('last call time not kept', '    r->last_call_ms = now_ms;\n', '\n'),
    ('timeout selector not kept', 'r->last_timeout_ms = now_ms; r->last_timeout_selector = selector; return;}', 'r->last_timeout_ms = now_ms; return;}'),
    ('timeout counted as an error', '    if (status == NASL_TIMEOUT) {++r->timeouts;', '    if (status == NASL_TIMEOUT) {++r->errors;'),
    ('seq moves with every call', '    if (!status) return;\n    ++l->seq;', '    ++l->seq;\n    if (!status) return;'),
    ('first error overwritten', '    if (!r->first_status) {r->first_selector = selector;', '    if (1) {r->first_selector = selector;'),
    ('rows past 32', '    if (l->used >= NASL_ROWS) {++l->overflow; return 0;}', '    if (l->used >= NASL_ROWS + 1) {++l->overflow; return 0;}'),
    ('overflow not counted', '    if (l->used >= NASL_ROWS) {++l->overflow; return 0;}', '    if (l->used >= NASL_ROWS) {return 0;}'),
    ('16 rows', '#define NASL_ROWS 32u', '#define NASL_ROWS 16u'),
    ('key 0 makes a row', '    if (!key) return 0;\n', '\n'),
    ('name not cut', 'i + 1 < sizeof r->name && name[i]', 'i < sizeof r->name && name[i]'),
]
if os.environ.get('AMETHYST_G8B5') == '1':   # G8b-5: the latest call's method sits between the call time and the status check
    STATUS_MUTANTS = [m if m[0] != 'no row from a success' else ('no row from a success',
        '    struct NativeAdrenoStatusRow *r = nasl_row(l, key, name);\n    if (!r) return;\n    ++r->calls;\n    r->last_call_ms = now_ms;\n    r->last_call_selector = selector;\n    if (!status) return;',
        '    if (!status) return;\n    struct NativeAdrenoStatusRow *r = nasl_row(l, key, name);\n    if (!r) return;\n    ++r->calls;\n    r->last_call_ms = now_ms;\n    r->last_call_selector = selector;')
        for m in STATUS_MUTANTS]
WATCH_MUTANTS = [
    ('frozen after 10 s', '#define G8BF_FROZEN_S 20u', '#define G8BF_FROZEN_S 10u'),
    ('one press enough', '#define G8BF_PRESSES 2u', '#define G8BF_PRESSES 1u'),
    ('armed before the first offer', 'return g8bf_step_arm(f, offers > 0, t,', 'return g8bf_step_arm(f, 1, t,'),
    ('GPU submissions do not count as progress', 'if (offers != f->offers || submitted != f->submitted) {', 'if (offers != f->offers) {'),
    ('offers do not count as progress', 'if (offers != f->offers || submitted != f->submitted) {', 'if (submitted != f->submitted) {'),
    ('fires again', '    if (f->fired || t - f->progress_t < G8BF_FROZEN_S) return 0;', '    if (t - f->progress_t < G8BF_FROZEN_S) return 0;'),
    ('presses before the stop count', 'if (f->press_t[i] > f->progress_t) ++n;', 'if (f->press_t[i] >= f->progress_t || 1) ++n;'),
    ('press jump unbounded', '    if (added > G8BF_RING) added = G8BF_RING;\n', '\n'),
    ('text printed unstable', '    const int stable = !strcmp(now, x->seen);', '    const int stable = 1;'),
    ('text printed again', '    if (!stable || !now[0] || !strcmp(now, x->shown)) return 0;', '    if (!stable || !now[0]) return 0;'),
    ('empty text printed', '    if (!stable || !now[0] || !strcmp(now, x->shown)) return 0;', '    if (!stable || !strcmp(now, x->shown)) return 0;'),
]
TIMING_MUTANTS = [  # (header, name, old, new)
    ('NativeGOPWire.h', 'code 0 for a short phase', '    if (us < 12800u) return 1u + (uint32_t)(us / 100u);', '    if (us < 12800u) return (uint32_t)(us / 100u);'),
    ('NativeGOPWire.h', 'second range from 0', '    if (us < 138800u) return 129u + (uint32_t)((us - 12800u) / 1000u);', '    if (us < 138800u) return 129u + (uint32_t)(us / 1000u);'),
    ('NativeGOPWire.h', 'decode off by one step', '    if (code <= 128u) return (uint64_t)(code - 1u) * 100u;', '    if (code <= 128u) return (uint64_t)code * 100u;'),
    ('NativeGOPWire.h', 'phases swapped', 'ngp_time_code(import_us) << 8 | ngp_time_code(encode_us) << 16', 'ngp_time_code(encode_us) << 8 | ngp_time_code(import_us) << 16'),
    ('NativeGOPTiming.h', 'untimed counted as timed', '    if (!timing) {++t->untimed; return;}', '    if (!timing) {++t->untimed;}'),
    ('NativeGOPTiming.h', 'p95 = p50', '        const uint64_t v[3] = {ngt_pct_us(t, p, 50), ngt_pct_us(t, p, 95), ngt_pct_us(t, p, 100)};',
     '        const uint64_t v[3] = {ngt_pct_us(t, p, 50), ngt_pct_us(t, p, 50), ngt_pct_us(t, p, 100)};'),
    ('NativeGOPTiming.h', 'window not restarted', '    __builtin_memset(t, 0, sizeof *t);\n', '\n'),
    ('NativeGOPTiming.h', 'row for an empty window', '    if (!t->timed && !t->untimed) return 0;\n', '\n'),
    ('NativeGOPRow.h', '-816 over an earlier failure', '    if (!frozen_at || j->verdict) return 0;\n    j->verdict = -816;', '    if (!frozen_at) return 0;\n    j->verdict = -816;'),
    ('NativeGOPRow.h', '-816 without a freeze', '    if (!frozen_at || j->verdict) return 0;\n    j->verdict = -816;', '    if ((!frozen_at && 0) || j->verdict) return 0;\n    j->verdict = -816;'),
    ('NativeGOPRow.h', '-816 reason missing', 'return code == -816 ? NGJ_FROZEN_TEXT : ', 'return '),
]
WAITER_MUTANTS = [
    ('entry never published', '        s.state.store(kLive, std::memory_order_release);', '        s.state.store(kWriting, std::memory_order_release);'),
    ('leave keeps the slot', '    s.state.store(kFree, std::memory_order_release);\n}', '}'),
    ('overflow not counted', '    t.overflow.fetch_add(1, std::memory_order_relaxed);\n', '\n'),
    ('not oldest first', '        while (at && out[at - 1].since > e.since) {out[at] = out[at - 1]; --at;}\n', '\n'),
    ('time 0 kept as 0', '        s.since.store(now ? now : 1, std::memory_order_relaxed);', '        s.since.store(now, std::memory_order_relaxed);'),
    ('max ignored', '    for (unsigned i = 0; i < kSlots && n < max; ++i) {', '    for (unsigned i = 0; i < kSlots && n < max + kSlots; ++i) {'),
    ('frozen at 1 s', 'constexpr uint64_t kStillUs = 3000000, kWaitUs = 2000000;', 'constexpr uint64_t kStillUs = 1000000, kWaitUs = 2000000;'),
    ('idle counts as frozen', '    return waiting || encodeQueued > encodeDone;', '    return waiting || encodeQueued > encodeDone || now;'),
    ('encoding backlog ignored', '    return waiting || encodeQueued > encodeDone;', '    return waiting || (encodeQueued > encodeDone && 0);'),
    ('a commit does not restart', '    if (!w.armed || commits != w.commits) {', '    if (!w.armed) {'),
]


def run_mutants(label, src_dir, mutants, build_run):
    """mutants: (header, name, old, new). src_dir's headers are copied for each mutant; build_run(dir) -> pass/fail/compile."""
    r = build_run(src_dir)
    if r != 'pass': raise SystemExit(f'{label}: {r} on the real source')
    caught = 0
    with tempfile.TemporaryDirectory() as tmp:
        for header, name, old, new in mutants:
            text = (src_dir / header).read_text()
            if text.count(old) != 1: raise SystemExit(f'{label} mutant "{name}": anchor not unique in {header} ({text.count(old)})')
            m = Path(tmp) / 'm'
            shutil.rmtree(m, ignore_errors=True); m.mkdir()
            for f in src_dir.glob('*.h'): shutil.copy(f, m / f.name)
            (m / header).write_text(text.replace(old, new))
            got = build_run(m)
            if got == 'pass': raise SystemExit(f'{label} mutant "{name}" SURVIVED')
            if got == 'compile': raise SystemExit(f'{label} mutant "{name}" only fails to compile: rewrite it')
            caught += 1
    print(f'PASS {label}: real source passes; mutants {caught}/{len(mutants)} caught', flush=True)


def c_run(test, marker, compiler, std, extra=()):
    def run(hdr):
        with tempfile.TemporaryDirectory() as t:
            x = Path(t) / 'x'
            src = Path(t) / test.name   # a copy: a quoted include must not find the real header beside the test
            shutil.copy(test, src)
            cmd = [*compiler, *std, '-Wall', '-Wextra', '-Werror', *extra, '-I', str(hdr), str(src), '-o', str(x)]
            if subprocess.run(cmd, capture_output=True).returncode: return 'compile'
            try:
                r = subprocess.run([str(x)], capture_output=True, text=True, timeout=120)
            except subprocess.TimeoutExpired:
                return 'fail'
            return 'pass' if r.returncode == 0 and marker in r.stdout else 'fail'
    return run


# 1-3: kernel-side headers
run_mutants('check-g8b2-status (status rows, ASan/UBSan)', TREE, [('NativeAdrenoStatusLog.h', *m) for m in STATUS_MUTANTS],
            c_run(KIT / 'check-g8b2-status.c', 'PASS check-g8b2-status', ['cc'], [], SAN))
run_mutants('check-g8b2-watch (-816 rule, text lines, ASan/UBSan)', KIT, [('AmethystG8bWatch.h', *m) for m in WATCH_MUTANTS],
            c_run(KIT / 'check-g8b2-watch.c', 'PASS check-g8b2-watch', ['cc'], [], SAN))
run_mutants('check-g8b2-timing (timing word, [g8t], -816 verdict, ASan/UBSan)', NMD, TIMING_MUTANTS,
            c_run(KIT / 'check-g8b2-timing.c', 'PASS check-g8b2-timing', ['c++', '-x', 'c++'], ['-std=c++17'], SAN))
gop = subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', str(NMD), str(NMD / 'Test/check-gop-swap.c'), '-o', '/dev/null'], capture_output=True)
if gop.returncode: raise SystemExit('check-gop-swap no longer compiles with the -816 additions')

# 4: the plugin patch on pristine copies of the CI ref's sources
for name, pin in PINS.items():
    got = subprocess.run(['git', '-C', UNIXNU, 'ls-tree', CI_REF, f'drivers/{name}'], capture_output=True, text=True, check=True).stdout.split()
    if len(got) < 3 or got[2] != pin: raise SystemExit(f'UniXNU {CI_REF[:8]} pins drivers/{name} at {got[2:3]}, not {pin[:7]}')
work = Path(tempfile.mkdtemp(prefix='g8b2-plugin-'))
try:
    fake = work / 'unixnu'
    for name, pin in PINS.items():
        (fake / 'drivers' / name).mkdir(parents=True)
        tar = work / f'{name}.tar'
        subprocess.run(['git', '-C', UNIXNU / 'drivers' / name, 'archive', '-o', tar, pin], check=True)
        subprocess.run(['tar', '-xf', tar, '-C', fake / 'drivers' / name], check=True)
    metal = plugin_overlay.overlay(fake, work / 'overlay')
    gopfb = metal.parent / 'GopFramebuffer'
    run_mutants('check-g8b2-waiters (registry + freeze rule, ThreadSanitizer)', metal, [('NativeBridgeWaiters.h', *m) for m in WAITER_MUTANTS],
                c_run(KIT / 'check-g8b2-waiters.cpp', 'PASS check-g8b2-waiters', ['c++'], ['-std=c++17', '-O1'], ['-Wno-tsan', '-fsanitize=thread', '-lpthread']))
    # 5: source proofs
    fe = (metal / 'NativeBridgeMetalFrontend.mm').read_text()
    client = (metal / 'GpuScanoutClient.h').read_text()
    presenter_src = (metal / 'GpuScanoutPresenter.h').read_text()
    wire_ci = (gopfb / 'NativeGOPWire.h').read_text()
    wire_dev = (NMD / 'NativeGOPWire.h').read_text()
    block = wire_dev[wire_dev.index('// G8b-2 (UniXNU-amethyst PLAN-gpu-G8.md §13.8): NGPComplete.reserved'):]
    plugin = (DEV / 'package/AsteroidsMetalPlugin.mm').read_text()
    build_plugin = (DEV / 'scripts/build-asteroids-metal-plugin.py').read_text()
    workflow = (DEV / '.github/workflows/gpu-addon.yml').read_text()
    serve = client.split('bool serveOne(uint64_t timeoutMs) {', 1)[1].split('\n    }\n', 1)[0]
    rend = fe.split('- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)d {', 1)[1].split('\n}\n', 1)[0]
    make = fe.split('- (id)encoder:(NBEncoder *)encoder make:(NmbEncoder *(^)(void))make what:(NSString *)what {', 1)[1].split('\n}\n', 1)[0]
    completed = fe.split('- (void)waitUntilCompleted {', 1)[1].split('\n}\n', 1)[0]
    scheduled = fe.split('- (void)waitUntilScheduled {', 1)[1].split('\n}\n', 1)[0]
    pub = (TREE / 'NativeAdrenoPublish.cpp').read_text()
    sub = (TREE / 'NativeAdrenoSubmit.cpp').read_text()
    live = (KIT / 'AmethystGpuLive.cpp').read_text()
    g8b = live.split('extern "C" void amethyst_g8b_status(unsigned t) {', 1)[1].split('\n}\n', 1)[0]
    pres = (NMD / 'NativeGOPPresenter.cpp').read_text()
    complete_fn = pres.split('IOReturn NativeGOPPresenter::completeSwap(uint64_t sequence,int status,uint32_t timing) {', 1)[1].split('\n}\n', 1)[0]
    touch = (KIT / 'AmethystTouchEvents.cpp').read_text()
    script = (Path.home() / 'unixnu/verify-g8b2/build-g8b2.sh').read_text()
    base = [l for l in script.splitlines() if l.startswith('BASE="')]
    if len(base) != 1: raise SystemExit('build-g8b2.sh: not exactly one BASE= line')
    base = ' ' + base[0][6:-1] + ' '
    for what, ok in [
        ('wire block identical in the device and CI headers', wire_ci.endswith(block) and wire_ci.count('ngp_time_code(uint64_t us)') == 1),
        ('KB-1: no nil from a refusal in renderCommandEncoderWithDescriptor:', 'return nil' not in rend and rend.count('refusedEncoder:[NBRenderEncoder new] because:') == 3),
        ('KB-1: no nil after commit', 'return nil' not in make and 'if(self.committed)return [self refusedEncoder:encoder because:' in make),
        ('KB-1: concurrent compute served serially', 'concurrent compute dispatch' not in fe),
        ('KB-1: descriptor encoder forms present', '- (id<MTLComputeCommandEncoder>)computeCommandEncoderWithDescriptor:(MTLComputePassDescriptor *)d {' in fe
                                                    and '- (id<MTLBlitCommandEncoder>)blitCommandEncoderWithDescriptor:(MTLBlitPassDescriptor *)d {' in fe),
        ('waits registered: completion, handlers, scheduling, its handlers', 'NBWAIT(nbwait::kCompleted,' in completed and 'NBWAIT(nbwait::kHandlers,' in completed
                                                                            and 'NBWAIT(nbwait::kScheduled,' in scheduled and 'NBWAIT(nbwait::kScheduledHandlers,' in scheduled),
        ('waits registered: drain, resource, in-flight, event, encode batch', all(f'NBWAIT(nbwait::{k},' in fe for k in ('kDrain', 'kResource', 'kInFlight', 'kEvent', 'kEncodeBatch'))),
        ('progress export never blocks', 'std::unique_lock<std::mutex> lock(t->lock,std::try_to_lock);' in fe),
        ('verify after the completion, first frame only, rows hashed before', serve.index('if (check) hashSurface(swap);') < serve.index('NGP_METHOD_COMPLETE_SWAP')
                                                                              < serve.index('if (check) verify(swap);') and '&& !stats_->verified;' in serve
                                                                              and 'verify(swap)' not in serve.split('NGP_METHOD_COMPLETE_SWAP', 1)[0]),
        ('timing word in the completion', 'ngp_timing(inflightUs, presenter_->importUs, presenter_->encodeUs, presenter_->gpuUs)};' in serve),
        ('stale completion keeps serving', 'if ((unsigned)completed == NGP_STALE) {++stats_->stale; return true;}' in serve),
        ('presenter times all three commits', presenter_src.count('gpuUs = nowUs() - at;') == 3 and presenter_src.count('importUs = nowUs() - at; at = nowUs();') == 2),
        ('watchdog thread started, monitor quiet during a round', 'pthread_create(&freeze, &attributes, freezeWatch, gpu);' in plugin and 'if (!gFreezeStreaming) streamText(*g, text);' in plugin),
        ('watchdog lines fit the stream (63) and are held 2.1 s', 'usleep(2100000);' in plugin and '"FB%u%u %.57s"' in plugin),
        ('plugin build uses the overlay', 'if plugin_overlay.patches():\n    METAL = plugin_overlay.overlay(ROOT)' in build_plugin),
        ('CI records each plugin patch hash', 'echo "plugin-patch $(shasum -a 256 "$p" | cut -d\' \' -f1) $(basename "$p")"' in workflow),
        ('status noted on both externalMethod paths (unchanged)', 'noteStatus(header[1],tunneled);' in pub and 'noteStatus(selector,result);' in pub),
        ('FAR record carries FSR/FAR', 'f[11]=fault[0];f[12]=fault[1];f[13]=fault[2];' in sub),
        ('far row only on a real fault', ('if (f[11]) {' in g8b or 'if (g8b_far_fault(f[11])) {' in g8b) and g8b.index('farShown') < g8b.index('if (t % 5u) return;')),
        ('text lines and -816 rule every second (before the 5 s gate)', g8b.index('g8bt_step(&report2') < g8b.index('if (t % 5u) return;')
                                                                         and g8b.index('g8bf_pair(&freeze' if os.environ.get('AMETHYST_GR2') == '1' else 'g8bf_step(&freeze') < g8b.index('if (t % 5u) return;')),
        ('-816 rows: the rule line then each connection', 'g8b fail -816 at %u s: UI frozen' in g8b and 'g8b frozen conn %u' in g8b),
        ('timing fed under the gate for accepted completions', 'const int rc=ngs_complete_at(&st,sequence,status,ngsNowMs(),&a);\n    if(rc==NGS_OK)ngt_add(&this->timing,timing);' in complete_fn),
        ('both completion paths pass the timing word', pres.count('completeSwap(q.sequence,(int)q.status,q.reserved)') == 2),
        ('[g8t] built under the gate, logged after', ('const int tok=ngt_row(trow,sizeof trow,seconds,&timing);   // G8b-2\n    IOLockUnlock(gate);' in pres
                                                    or 'const int tok=ngt_row(trow,sizeof trow,seconds,&timing);   // G8b-2\n    uint64_t periods=0;\n'
                                                       '    const int smooth=ngj_smooth(&smoothDone,seconds,&interval,&periods);   // G8b-3 (-812, its own line)\n'
                                                       '    const uint64_t skippedTotal=interval.total_skipped;\n    IOLockUnlock(gate);' in pres
                                                    or 'const int tok=ngt_row(trow,sizeof trow,seconds,&timing);   // G8b-2\n    uint64_t periods=0;\n'   # G8c: + the window close, still under the gate
                                                       '    const int smooth=ngj_smooth(&smoothDone,seconds,&interval,&periods);   // G8b-3 (-812, its own line)\n'
                                                       '    const uint64_t skippedTotal=interval.total_skipped;\n#if AMETHYST_G8C\n    char srow[220];int sok=0;\n'
                                                       '    if(ngw_close(&g8cWindow,ngsNowUs()))sok=ngw_row(srow,sizeof srow,&g8cWindow);\n    const NgwWindow window=g8cWindow;\n#endif\n'
                                                       '    IOLockUnlock(gate);' in pres
                                                    or 'const int tok=ngt_row(trow,sizeof trow,seconds,&timing);   // G8b-2\n    uint64_t periods=0;\n'   # G8d: + the [g8y] row, still under the gate
                                                       '    const int smooth=ngj_smooth(&smoothDone,seconds,&interval,&periods);   // G8b-3 (-812, its own line)\n'
                                                       '    const uint64_t skippedTotal=interval.total_skipped;\n#if AMETHYST_G8D\n'
                                                       '    char yrow[400];const int yok=ngd_row(yrow,sizeof yrow,seconds,&g8dDamage);\n#endif\n#if AMETHYST_G8C\n    char srow[220];int sok=0;\n'
                                                       '    if(ngw_close(&g8cWindow,ngsNowUs()))sok=ngw_row(srow,sizeof srow,&g8cWindow);\n    const NgwWindow window=g8cWindow;\n#endif\n'
                                                       '    IOLockUnlock(gate);' in pres)),
        ('-816 judged after the others', 'if(!failed)failed=ngj_frozen(&judge,seconds,&amethyst_g8b_frozen?amethyst_g8b_frozen:0u);' in pres),
        ('frames seen read under the gate', 'uint64_t NativeGOPPresenter::framesSeen() {\n    if(!gate)return 0;\n    IOLockLock(gate);' in pres),
        ('touch presses published', 'amethyst_touch_presses=diff.presses;' in touch),
        ('sheng-vsync=60 kept (measured only)', ' sheng-vsync=60 ' in base and base.count('sheng-vsync') == 1),
        ('stage screen g8b2', ' amethyst-stage=g8b2 ' in base),
        ('touch phase log stays on (=2)', ' amethyst-touch-pos=2 ' in base),
    ]:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print('PASS G8b-2 source proofs (30)', flush=True)
finally:
    shutil.rmtree(work, ignore_errors=True)

rc = subprocess.run([sys.executable, KIT / 'build-gpu-g8a.py'], env=dict(os.environ, AMETHYST_G8B2='1')).returncode
if rc: raise SystemExit(f'build-gpu-g8a.py (AMETHYST_G8B2=1) failed: {rc}')
print('PASS G8b-2 gate', flush=True)
