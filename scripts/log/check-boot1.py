#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Boot 1 (PLAN-min-boots.md) host tests, no image and no phone: f0, the retirement fix, f0-816, their switches, and that f0 and f0-816 share no
state; gr2: the board part (check-gpu-gr2.cpp with the probe's real g7iTrack) and the driver part (its tests/test_capture.cpp). The old code (git
BASE, driver OLD_DRIVER) must fail where the change repairs something. driver-old: the driver's earlier tests on the changed driver.
gr2b: present (the presenter rule), split (the time split), names (the sample's app and the closing app's time). The start-up test of the buffer reader and the 8 channels: check-gpu-chain.py 22 live-gr2b / live-gr2b4.
usage: check-boot1.py [f0|816|switches|board|gr2|present|split|names|reset|screen|kb13|sp1|driver-old ...]   (nothing: all)"""
import os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent
REPO = KIT.parents[1]
NMD = REPO / 'drivers/NativeMobileDisplay'
BASE = '2454d08'
ADRENO = REPO / 'drivers/Adreno740'
OLD_DRIVER = '0e9fadc'
KB13_BASE = 'bdcbdeb'   # the last commit before kb13
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
F0, B816, KILLED, CAPTURE, RETIRE, SHADOW, TILE8, PRESENT, RESET = (1 << n for n in range(23, 32))

PICTURES = [16982294132727, 34574480177143, 52166666221559, 87351038310391, 228088526665719, 298457270843383]   # rows; + A; + B; + C for 0 to 255; + C for 16 to 235; + D
def need(ok, why):
    if not ok: raise SystemExit('check-boot1: ' + why)
def old(path): return subprocess.run(['git', 'show', f'{BASE}:{path}'], cwd=REPO, capture_output=True, text=True, check=True).stdout
def defines(text): return {m[1]: int(m[2]) for m in re.finditer(r'#define (\w+) (\d+)u\b', text)}

# ---- f0: the display's own methods, cut out of the source ----
def method(text, head):
    at = text.index(head); return text[at:text.index('\n    }\n', at) + 7]
def f0_source(text):
    tick = next(l for l in text.splitlines() if l.startswith('    void fenceTick() {')) + '\n'
    body = '    bool kicking=false,rekick=false;\n' + tick + ''.join(method(text, h) for h in ('    void kickSwapQueue() override {', '    void kickOnce() {',
                                                      '    void finishGpuSwap(int status) {', '    void finishTransfer('))
    new = 'native_legacy_f0' in text
    glob = ''
    if new:
        at = text.index('extern "C" {volatile uint32_t native_legacy_f0['); end = text.index('static void nativeLegacyF0(', at)
        glob = text[at:text.index('\n', end) + 1]
    if 'static bool nativeLegacyHoldOn()' in text:   # g9a-nm-fix-1: the flicker lock
        at = text.index('extern "C" {volatile uint32_t native_legacy_hold,'); glob += text[at:text.index('\n}\n', at) + 3]
    early = ''
    if 'static NgeCount native_legacy_early;' in text:   # sp1
        at = text.index('extern "C" {extern volatile uint64_t native_adreno_recent'); glob_early = text[at:text.index('\n}\n', at) + 3]
        at = text.index('    bool gpuEarly=false;'); early = text[at:text.index("    // sp1's row:", at)]
    else: glob_early = ''
    shown = '    void dropLateShown() {}'
    if 'void gpuStale()' in text:   # kb13: the newest frame shown again after a late GPU copy
        at = text.index('extern "C" {volatile uint32_t native_legacy_repaints;}'); glob += text[at:text.index('\n}\n', at) + 3]
        at = text.index('    OSObject *shown=nullptr;'); shown = '    void dropLateShown() {dropShown();}'
        body = method(text, '    bool lateCopy(OSObject *surface) {') + text[at:text.index('    void lateTick() {', at)].replace('protected:\n', 'public:\n') + body
    body = early + body; glob += glob_early
    body = re.sub(r'__asm__ volatile\("isb[^;]*\((\w+)\)\);', r'\1=0;', body); body = re.sub(r'__asm__ volatile\([^;]*\);', ';', body)
    t = (KIT / 'check-f0-display.cpp').read_text()
    return t.replace('\nGLOBALS\n', '\n' + glob + '\n').replace('\nMETHODS\n', '\n' + body).replace('\nSHOWN\n', '\n' + shown + '\n').replace('CLEAR}', ('for(auto &v:native_legacy_f0)v=0;' if new else '') + '}')
def f0_build(tmp, name, text):
    d = tmp / name; d.mkdir(); (d / 't.cpp').write_text(f0_source(text))
    p = subprocess.run(['c++', '-std=c++17', '-w', *SAN, '-I', NMD, d / 't.cpp', '-o', d / 't'], capture_output=True, text=True)
    return (None, p.stderr[-2500:]) if p.returncode else (d / 't', '')
def f0_run(exe, mask):
    q = subprocess.run([exe, str(mask)], capture_output=True, text=True, timeout=60)
    need('Sanitizer' not in q.stderr and 'runtime error' not in q.stderr, 'f0 sanitizer: ' + q.stderr[-1500:])
    return [l.strip()[7:] for l in q.stdout.splitlines() if 'FAULT' in l]
F0_MUTANTS = [
    ('guard without the latch', '{transferred=true;return;}\n        }\n        const OriginalLegacySwapRequest *request=pendingSwapRequest();', '{}\n        }\n        const OriginalLegacySwapRequest *request=pendingSwapRequest();'),
    ('guard only for the same frame', '        if(gpuRequest) {   // f0', '        if(gpuRequest && gpuRequest!=pendingSwapRequest()) {   // f0'),
    ('guard on the wrong bit', 'if(nativeLegacySwitch(NATIVE_LEGACY_BIT_F0))', 'if(nativeLegacySwitch(NATIVE_LEGACY_BIT_RETIRE))'),
    ('refused retirement keeps the latch', '                removeValidated(request);\n                transferred=false;\n', '                removeValidated(request);\n'),
    ('refused retirement starts nothing', '                if(head && head!=request)kickSwapQueue();\n', ''),
    ('GPU end keeps the frame', '        gpuRequest=nullptr;\n        if(status==0) {', '        if(status==0) {'),
]
def f0(tmp):
    src = (NMD / 'NativeLegacyDisplay.cpp').read_text()
    jobs = [('new', src), ('old', old('drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp'))]
    for i, (what, a, b) in enumerate(F0_MUTANTS):
        need(src.count(a) == 1, f'f0 mutant "{what}": text occurs {src.count(a)} times'); jobs.append((f'm{i}', src.replace(a, b)))
    with ThreadPoolExecutor(6) as pool: built = list(pool.map(lambda j: f0_build(tmp, 'f0-' + j[0], j[1]), jobs))
    for j, (exe, why) in zip(jobs, built): need(exe, f'f0 {j[0]} does not compile: {why}')
    new, was = built[0][0], built[1][0]
    before, off, on, race, retire = f0_run(was, 0), f0_run(new, 0), f0_run(new, F0 | RETIRE), f0_run(new, F0), f0_run(new, RETIRE)
    need(before and any('CPU does not copy' in x for x in before) and any('RETIRE' in x for x in before), f'the old display code must fail the race and the retirement: {before}')
    need(off == before, f'switches off must behave like the old code: {off} / {before}')
    need(not on, f'both switches on: {on}')
    need(len(race) == 1 and 'RETIRE' in race[0], f'f0 alone must leave only the retirement: {race}')
    need(not any('RETIRE' in x for x in retire) and any('CPU does not copy' in x for x in retire), f'the retirement fix alone must leave the race: {retire}')
    alive = [m[0] for m, (exe, _) in zip(F0_MUTANTS, built[2:]) if not f0_run(exe, F0 | RETIRE) and f0_run(exe, F0) == race and f0_run(exe, RETIRE) == retire]
    need(not alive, f'f0 mutants survived: {alive}')
    return (f'PASS f0 + retirement fix: the old code fails {len(before)} checks (CPU copies a frame the GPU is copying; queue stops after a refused retirement), switches off = the old '
            f'code, on = 0 faults, each switch alone fixes only its own; mutants {len(F0_MUTANTS)}/{len(F0_MUTANTS)} caught')

# ---- f0-816 ----
M816 = [('arms on offers', 'g8bf_step_arm(&p->new_rule, finished > 0,', 'g8bf_step_arm(&p->new_rule, finished + offers > 0,'),
        ('never arms', 'g8bf_step_arm(&p->new_rule, finished > 0,', 'g8bf_step_arm(&p->new_rule, finished > 0 && !t,'),
        ('switch ignored', 'const int counts = use_new ? w : o,', 'const int counts = use_new && 0 ? w : o,'),
        ('other rule silent', '    return counts ? 1 : 2;', '    return counts;'),
        ('rest forgets what fired', '{   // the display is off: both start over (what fired stays known)\n', '{\n    p->old_at = p->new_at = 0;\n'),
        ('rest keeps the new rule', ' memset(&p->new_rule, 0, sizeof p->new_rule);', '')]
def b816(tmp):
    h = (KIT / 'AmethystG8bWatch.h').read_text()
    def one(name, text, test='check-f0-816.c'):
        d = tmp / ('w-' + name); d.mkdir(exist_ok=True); (d / 'AmethystG8bWatch.h').write_text(text); (d / test).write_text((KIT / test).read_text())
        p = subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', d, d / test, '-o', d / 'x'], capture_output=True, text=True)
        need(not p.returncode, f'816 {name}: {p.stderr[-1500:]}')
        q = subprocess.run([d / 'x'], capture_output=True, text=True, timeout=60); return q.returncode == 0, q.stdout
    ok, out = one('new', h); need(ok, '816: ' + out)
    ok2, out2 = one('g8b2', h, 'check-g8b2-watch.c'); need(ok2, 'the old rule changed: ' + out2)
    # the old rule alone (what earlier images ran) must fail the start-up case
    shim = old('scripts/log/AmethystG8bWatch.h').replace('struct G8bText {', '''struct G8bFreezePair {struct G8bFreeze old_rule, new_rule; unsigned old_at, new_at;};
static inline int g8bf_pair(struct G8bFreezePair *p, int use_new, unsigned t, uint64_t finished, uint64_t offers, uint32_t submitted, uint32_t presses, unsigned *i, unsigned *n) {
    (void)use_new; (void)finished; return g8bf_step(&p->old_rule, t, offers, submitted, presses, i, n) ? (p->old_at = p->new_at = t, 1) : 0;}
static inline void g8bf_pair_rest(struct G8bFreezePair *p) {memset(&p->old_rule, 0, sizeof p->old_rule);}
struct G8bText {''', 1)
    was, wout = one('old', shim); need(not was and 'start-up' in wout, 'the old -816 rule must fail the start-up case: ' + wout)
    alive = []
    for i, (what, a, b) in enumerate(M816):
        need(h.count(a) == 1, f'816 mutant "{what}": text occurs {h.count(a)} times')
        if one(f'm{i}', h.replace(a, b))[0]: alive.append(what)
    need(not alive, f'816 mutants survived: {alive}')
    return out.strip() + f'; the old rule fails it; check-g8b2-watch still passes; mutants {len(M816)}/{len(M816)} caught'

# ---- kb13: one late or lost frame never blocks the later ones (the display's real methods + the presenter's real state machine) ----
KB13_M = [('S', 'an expired frame nobody took stays', '{ngs_evict(s, NGS_EV_UNSEEN, a); s->gpu_client = 0;}', '{}'), ('S', 'a busy client costs every frame the deadline', 'ngs_evict(s, NGS_EV_UNSEEN, a); s->gpu_client = 0;', 'ngs_evict(s, NGS_EV_UNSEEN, a);'),
    ('S', 'a frame the client holds is let go at the deadline', 'if (s->evict && !s->swap.delivered) {', 'if (s->evict) {'), ('S', 'a dead process\' frame stays', ' || s->swap.owner == client || closing) return NGS_NONE;', ' || 1) return NGS_NONE;'),
    ('S', 'the living client\'s own WAIT lets it go', ' || s->swap.owner == client || closing)', ' || closing)'), ('S', 'let go while the driver still ends the dead process\' work', 's->swap.owner == client || closing)', 's->swap.owner == client)'),
    ('S', 'the owner not noted', ' s->swap.owner = s->client;', ''), ('S', 'a frame that was not mapped stays', '    ngs_evict(s, NGS_EV_NOMAP, a);\n', ''), ('S', 'the display not told of a failed mapping', '    if (!expired) {a->notify = 1; a->display = display; a->status = NGS_STATUS_ABORTED; ++s->failed; ngs_fail(s, a);}\n', ''),
    ('S', 'a mapped frame let go as not mapped', '    if (!s->evict || !s->swap.offered || !s->swap.delivered || s->swap.map || s->swap.sequence != sequence) return NGS_NONE;', '    if (!s->evict || !s->swap.offered) return NGS_NONE;'), ('S', 'resources not returned', '    a->release = 1; a->memory = s->swap.memory; a->map = s->swap.map;\n    a->evicted', '    a->evicted'),
    ('S', 'no repaint after a late copy', '        if (s->evict) {a->repaint = 1; a->display = done.display;}\n', ''), ('S', 'no repaint after a death', 'a->evicted_frame = frame; a->repaint = 1;', 'a->evicted_frame = frame;'), ('S', 'the fallback\'s start not said', '++f->rows; f->say = 1;', '++f->rows;'),
    ('S', 'the fallback\'s end not said', '++f->rows; f->say = 2;', '++f->rows;'), ('S', 'the wrong reason', 's->swap.offered ? NGS_WHY_BUSY : NGS_WHY_CLIENT', 'NGS_WHY_BUSY'),
    ('D', 'the CPU\'s frame not kept', '        if(!gpuBypass)keepShown(surface);', '        if(0)keepShown(surface);'), ('D', 'the late frame itself kept as the newest', 'if(!gpuBypass)keepShown(surface);', 'keepShown(surface);if(gpuBypass)shown->id=0;'), ('D', 'black not kept', 'G8D_WHOLE();keepShown(nullptr);', 'G8D_WHOLE();'),
    ('D', 'an older frame shown again after a GPU frame', 'gpuLength=length;transferred=true;dropShown();if(', 'gpuLength=length;transferred=true;if('),
    ('D', 'a delayed older frame kept beside a newer GPU frame', 'dropShown();if(nativeLegacyEvict())dropLate(12);\n', 'dropShown();\n'), ('D', 'a CPU frame not counted', '++copiesDone;G8D_WHOLE();native_legacy_cpu_shown=native_legacy_cpu_shown+1;\n        if(!gpuBypass)', '++copiesDone;G8D_WHOLE();\n        if(!gpuBypass)'), ('S', 'the GPU frames of the row not counted', 'n->d_gpu = gpu - n->gpu;', 'n->d_gpu = 0;'),
    ('D', 'a repaint counted as a new frame', 'native_legacy_repaints=native_legacy_repaints+1;G8D_WHOLE();', 'native_legacy_repaints=native_legacy_repaints+1;++copiesDone;G8D_WHOLE();'), ('D', 'a surface kept for ever', 'if(shown)shown->release();shown=nullptr;', 'shown=nullptr;')]
def kb13(tmp):
    disp, swap = 'drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp', 'drivers/NativeMobileDisplay/NativeGOPSwap.h'
    now, tail = {'D': (REPO / disp).read_text(), 'S': (REPO / swap).read_text()}, (KIT / 'check-kb13.cpp').read_text()
    was = {k: subprocess.run(['git', 'show', f'{KB13_BASE}:{f}'], cwd=REPO, capture_output=True, text=True, check=True).stdout for k, f in (('D', disp), ('S', swap))}
    def build(tag, t):
        d = tmp / ('kb13-' + tag); d.mkdir()
        for h in NMD.glob('*.h'): shutil.copy(h, d / h.name)
        (d / 'NativeGOPSwap.h').write_text(t['S']); src = f0_source(t['D']); (d / 't.cpp').write_text(src[:src.index('// CUT')] + tail)
        p = subprocess.run(['c++', '-std=c++17', '-w', *SAN, '-I', d, d / 't.cpp', '-o', d / 't'], capture_output=True, text=True); need(not p.returncode, f'kb13 {tag} does not compile: {p.stderr[-2000:]}')
        return d / 't'
    def run(exe, on, seeds=1500):
        q = subprocess.run([exe, str(on), str(seeds)], capture_output=True, text=True, timeout=120)
        return q.returncode == 0, [l for l in q.stdout.splitlines() if 'FAULT' in l], q.stdout.strip().splitlines()[-1:], q.stderr[-1500:]
    jobs = [('new', now), ('old', was)]
    for i, (f, what, a, b) in enumerate(KB13_M):
        need(now[f].count(a) == 1, f'kb13 mutant "{what}": text occurs {now[f].count(a)} times'); jobs.append((f'm{i}', dict(now, **{f: now[f].replace(a, b)})))
    with ThreadPoolExecutor(6) as pool: exes = list(pool.map(lambda j: build(*j), jobs))
    on, off, before = run(exes[0], 1, 6000), run(exes[0], 0), run(exes[1], 0)
    need(on[0], f'kb13: {on[1:]}')
    for t in ('gr2c 12705: BLOCKED', 'gr2d 4296: BLOCKED', 'slow mapping: BLOCKED', 'late copy', 'black stays black'): need(any(t in l for l in before[1]), f'kb13: the old code must fail "{t}": {before[1]}')
    need(not before[3] and off[1:] == before[1:], f'kb13: switch off must be the old code: {off[1:]} / {before[1:]}')
    with ThreadPoolExecutor(6) as pool: res = list(pool.map(lambda e: run(e, 1, 400), exes[2:]))
    alive = [m[1] for m, r in zip(KB13_M, res) if r[0]]; need(not alive, f'kb13 mutants survived: {alive}')
    pres, drv = (NMD / 'NativeGOPPresenter.cpp').read_text(), (KIT / 'AmethystGpuLive.cpp').read_text()
    order = [pres.index(x) for x in ('ngs_client(&st,self,', 'while(online && !ngs_ready(&st))', 'ngs_deliver_at(&st,&sequence')]
    for what, ok in (('a WAIT asks first whether the earlier process is gone', order == sorted(order)), ('the driver\'s open teardowns hold the frame', '&native_adreno_teardown?native_adreno_teardown[4]:0u' in pres and 'l->pending = native_adreno_teardown[4];' in drv),
                     ('no second timer for a frame that is gone', 'if(a.evicted) {}' in pres), ('the repaint comes last', pres.index('if(a.notify)native_legacy_gpu_complete') < pres.index('if(a.repaint)native_legacy_gpu_stale')),
                     ('a failed mapping is acted on after the client\'s map is gone', 'OSSafeReleaseNULL(map);__atomic_fetch_add(&native_gop_gpu_failures,1,__ATOMIC_RELAXED);\n        if(letGo)act(lost);' in pres)): need(ok, 'kb13: not true any more: ' + what)
    return (f'PASS kb13: the old code stays blocked in gr2c\'s and gr2d\'s frame order and with a slow mapping, and leaves an old frame on the screen; new: later frames go to the GPU, the newest frame is shown, a frame the living client '
            f'holds is never let go, 6000 random orders; switch off = the old code, same trace; mutants {len(KB13_M)}/{len(KB13_M)} caught')

# ---- sp1: a frame goes to the GPU copy while its drawing still runs, only when that is safe ----
SP1_M = [('D', 'the switch ignored', 'if(!nativeLegacyEarly() || ', 'if('), ('D', 'early after a broken order', ' || native_legacy_early.broken || ', ' || '), ('D', 'early although a newer frame waits', 'if(newer || !nge_paced(', 'if(!nge_paced('),
    ('D', 'the pacing ignored', 'if(newer || !nge_paced(&presentQueue,nowUs()))', 'if(newer)'), ('D', 'the presenter not asked', ' && native_legacy_gpu_ready();', ';'), ('D', 'the CPU copies an unfinished frame after a refusal', '        if(early) {   // refused after all', '        if(0) {   // refused after all'),
    ('D', 'a refusal keeps the pacing time', 'refused;presentQueue=before;', 'refused;'), ('D', 'the CPU copy after a lost copy does not wait', 'if(early)wrote=1;', 'if(early || gpuEarly)wrote=1;'), ('D', 'the poll goes on', 'fenceState.request=nullptr;fenceTimer->cancelTimeout();', 'fenceState.request=nullptr;'),
    ('D', 'a broken order not seen', '(int32_t)(retired-gpuEarlyTarget)<0', '0'), ('D', 'a lost early copy not counted', 'if(gpuEarly)++native_legacy_early.unfinished;', ''), ('D', 'an early mark kept', 'gpuEarly=early;', 'gpuEarly|=early;'), ('P', 'another app\'s job is fine', ' && job[i][1] == tag', ''),
    ('P', 'only the first job looked at', 'for (uint32_t k = 1; k <= open; ++k)', 'for (uint32_t k = 1; k <= 1; ++k)'), ('P', 'nothing unfinished is early', 'if (!open || open > NGE_JOBS)', 'if (open > NGE_JOBS)'), ('P', 'no limit', ' || open > NGE_JOBS', ''), ('P', 'no code', 'c->broken ? -881 :', '')]
def sp1(tmp):
    now, tail = {'D': (NMD / 'NativeLegacyDisplay.cpp').read_text(), 'P': (NMD / 'NativeGOPPresent.h').read_text()}, (KIT / 'check-sp1.cpp').read_text()
    def build(tag, t):
        d = tmp / ('sp1-' + tag); d.mkdir()
        for h in NMD.glob('*.h'): shutil.copy(h, d / h.name)
        (d / 'NativeGOPPresent.h').write_text(t['P']); src = f0_source(t['D']); (d / 't.cpp').write_text(src[:src.index('// CUT')] + tail)
        p = subprocess.run(['c++', '-std=c++17', '-w', *SAN, '-I', d, d / 't.cpp', '-o', d / 't'], capture_output=True, text=True); need(not p.returncode, f'sp1 {tag} does not compile: {p.stderr[-2000:]}')
        return d / 't'
    def run(exe, on): q = subprocess.run([exe, str(on)], capture_output=True, text=True, timeout=60); return q.returncode == 0, q.stdout.strip() + q.stderr[-1200:]
    jobs = [('new', now)]
    for i, (f, what, a, b) in enumerate(SP1_M):
        need(now[f].count(a) == 1, f'sp1 mutant "{what}": text occurs {now[f].count(a)} times'); jobs.append((f'm{i}', dict(now, **{f: now[f].replace(a, b)})))
    with ThreadPoolExecutor(6) as pool: exes = list(pool.map(lambda j: build(*j), jobs))
    for on in (1, 0): ok, out = run(exes[0], on); need(ok, f'sp1 switch {on}: {out}')
    alive = [m[1] for m, e in zip(SP1_M, exes[1:]) if run(e, 1)[0] and run(e, 0)[0]]; need(not alive, f'sp1 mutants survived: {alive}')
    return (f'PASS sp1: only the render server\'s own unfinished jobs let a frame go early; another app\'s job, a newer frame, the pacing or a busy presenter keep the wait; the CPU never copies an unfinished frame; '
            f'a copy that ends before its drawing gives -881 and stops it; switch off = always the wait; mutants {len(SP1_M)}/{len(SP1_M)} caught')

# ---- the switches, and that f0 and f0-816 share nothing ----
def readers(repo):
    # gr2c: bit 31 is set for the first time. PE_parse_boot_argn reads the number into 64 bits and copies the low 4 bytes: every place that asks for it must use an unsigned 32-bit word.
    n = 0; wide = []
    for f in [p for d in ('scripts/log', 'drivers', 'package', 'kits') if (repo / d).is_dir() for p in (repo / d).rglob('*') if p.suffix in ('.cpp', '.c', '.h', '.mm') and p.is_file()]:
        text = f.read_text(errors='replace')
        for m in re.finditer(r'PE_parse_boot_argn\("amethyst-webkit-lc", *&(\w+), *sizeof\(? ?(\w+)', text):
            if f.name.startswith('check-'): continue
            n += 1; kinds = re.findall(r'([\w ]+?)\b' + m[1] + r'\s*(?:=[^=;]*)?;', text[:m.start()])
            if m[1] == m[2] == 'wide':   # kb13: bit 32 needs all 64 bits, and nothing else may be read that way
                bit = re.match(r'\)* && \(wide&NATIVE_LEGACY_BIT_(EVICT|EARLY|FAULT)\)|^\)* && \(wide&NATIVE_LEGACY_HOLD_NEEDS\)==NATIVE_LEGACY_HOLD_NEEDS', text[m.end():]) or re.match(r'\)* && \(wide & AMS_(TREE|FAULT|NATIVE|SHADERS|LONGWAIT|MAKER)\)|^\)* && \(wide & \(AMS_HOLD \| AMS_NATIVE\)\) == \(AMS_HOLD \| AMS_NATIVE\)|^\) \? static_cast<uint32_t>\(wide >> AMS_(PICTURE)_SHIFT\) & 63u : 0u;', text[m.end():])
                need(kinds[-1].split()[-1:] == ['uint64_t'] and bit, f'{f.name}: the 64-bit read asks for more than bits 32, 33, 36 to 38, 40 to 49'); wide.append((next((x for x in bit.groups() if x), 'HOLD'), f.name)); continue
            need(m[1] == m[2] and kinds and kinds[-1].split()[-1:] in (['uint32_t'], ['unsigned']), f'{f.name}: the switch number is read into {kinds[-1:]}')
    need(n >= 3, f'only {n} readers of the switch number found')
    need(sorted(wide) == [('EARLY', 'NativeLegacyDisplay.cpp'), ('EVICT', 'NativeGOPPresenter.cpp'), ('EVICT', 'NativeLegacyDisplay.cpp'), ('FAULT', 'AmethystGpuCxProbe.cpp'), ('FAULT', 'NativeGOPPresenter.cpp'), ('HOLD', 'AmethystGpuCxProbe.cpp'), ('HOLD', 'NativeGOPPresenter.cpp'), ('HOLD', 'NativeLegacyDisplay.cpp'), ('LONGWAIT', 'AmethystGpuLongWait.h'), ('MAKER', 'AmethystSurfaceMaker.h'), ('NATIVE', 'AmethystGpuPlugin.h'), ('PICTURE', 'AmethystGpuPicture.h'), ('SHADERS', 'AmethystGpuShaderLog.h'), ('TREE', 'AmethystGpuCxProbe.cpp')], f'bits 32, 33 and 36 to 38 are read in {wide}')
    need('#define AMS_TREE (1ull << 36)' in (KIT / 'AmethystSwitches.h').read_text() and 17173313527 + (1 << 36) == 85892790263, 'gr2f is not bit 36')
    need('#define AMS_FAULT (1ull << 37)' in (KIT / 'AmethystSwitches.h').read_text() and '#define NATIVE_LEGACY_BIT_FAULT (1ull<<37)' in (NMD / 'NativeLegacyRequest.h').read_text() and 85892790263 + (1 << 37) == 223331743735, 'gr2f-log is not bit 37')
    need('#define AMS_NATIVE (1ull << 38)' in (KIT / 'AmethystSwitches.h').read_text() and 223331743735 + (1 << 38) - (1 << 33) == 489619716087, 'g9a is not gr2f-log + bit 38 without sp1 (bit 33)')
    need('#define AMS_SHADERS (1ull << 40)' in (KIT / 'AmethystSwitches.h').read_text() and 489619716087 + (1 << 40) == 1589131343863, 'the shader log is not bit 40')
    need('#define AMS_LONGWAIT (1ull << 41)' in (KIT / 'AmethystSwitches.h').read_text() and '#define AMS_HOLD (1ull << 42)' in (KIT / 'AmethystSwitches.h').read_text() and '#define NATIVE_LEGACY_BIT_HOLD (1ull<<42)' in (NMD / 'NativeLegacyRequest.h').read_text()
         and 1589131343863 + (1 << 41) + (1 << 42) == 8186201110519, 'g9a-nm-fix-1 is not bits 41 and 42')
    need('#define AMS_PICTURE_SHIFT 43 ' in (KIT / 'AmethystSwitches.h').read_text() and [8186201110519 + (b << 43) for b in (1, 3, 5, 9, 25, 33)] == PICTURES, 'g9a-nm-fix-2 to -6 are not bits 43 to 48')
    need('#define AMS_MAKER (1ull << 49)' in (KIT / 'AmethystSwitches.h').read_text() and '(wide & (1ull << 49))' in (REPO / 'patches/xnu/amethyst-surface-maker.patch').read_text() and PICTURES[0] + (1 << 49) == 579932247554039, 'the maker rows are not bit 49')
    need('#define NATIVE_LEGACY_BIT_EARLY (1ull<<33)' in (NMD / 'NativeLegacyRequest.h').read_text() and 8583378935 + (1 << 33) == 17173313527, 'sp1 is not bit 33')
    need('#define NATIVE_LEGACY_BIT_EVICT (1ull<<32)' in (NMD / 'NativeLegacyRequest.h').read_text(), 'kb13 is not bit 32')
def switches(_):
    a, d = defines((KIT / 'AmethystSwitches.h').read_text()), defines((NMD / 'NativeLegacyRequest.h').read_text())
    need(a == dict(AMS_F0=F0, AMS_816=B816, AMS_KILLED=KILLED, AMS_CAPTURE=CAPTURE, AMS_RETIRE=RETIRE, AMS_SHADOW=SHADOW, AMS_TILE8=TILE8, AMS_PRESENT=PRESENT, AMS_RESET=RESET), f'AmethystSwitches.h: {a}')
    need(d.get('NATIVE_LEGACY_BIT_F0') == F0 and d.get('NATIVE_LEGACY_BIT_RETIRE') == RETIRE and d.get('NATIVE_LEGACY_BIT_PRESENT') == PRESENT, 'the display has other bits')
    total = sum(a.values()); need(total == 4286578688 and not total & 8388607 and 1832951 + total == 4288411639 < 2**32 and 4288411639 - RESET == 2140927991, f'bits {total}')
    readers(REPO)
    disp, req = (NMD / 'NativeLegacyDisplay.cpp').read_text(), (NMD / 'NativeLegacyRequest.h').read_text()
    live, watch = (KIT / 'AmethystGpuLive.cpp').read_text(), (KIT / 'AmethystG8bWatch.h').read_text()
    pair = watch[watch.index('struct G8bFreezePair'):watch.index('struct G8bText {')]
    block = live[live.index('        static G8bFreezePair freeze;'):live.index('// G8b-4: the GPU\'s turns at the freeze')]
    for name in ('native_legacy_f0', 'gpuRequest', 'transferred', 'kickSwapQueue', 'finishTransfer', 'native_legacy_gpu_offer'):
        need(name not in pair and name not in block, f'f0-816 touches f0\'s {name}')
    for name in ('G8bFreeze', 'amethyst_g8b_frozen', 'amethyst_g8_offers', 'native_gop_gpu_completions'): need(name not in disp and name not in req, f'f0 touches f0-816\'s {name}')
    # everything f0-816 writes: its own struct, its locals, and the verdict word
    writes = set(re.findall(r'(?<![=!<>\w.>])((?:amethyst|native)_\w+)\s*(?:=(?!=)|\+\+|\+=)', block)); need(writes == {'amethyst_g8b_frozen'}, f'f0-816 writes {writes}')
    return 'PASS switches: nine bits (all 32 of the number are taken), the display\'s copy equal, 1832951 + 4286578688 = 4288411639, only the reset off = 2140927991; every reader of the number uses 32 unsigned bits, bit 32 (kb13) is read with 64 in the display and the presenter only; f0 and f0-816 name none of each other\'s state, f0-816 writes only the -816 word'

# ---- gr2, the board: lists, verdicts, rows, and the real g7iTrack ----
def track_inc(text, new):
    at = text.index('void g7iTrack() {'); body = text[at:text.index('\n}\n', at) + 3]
    if new: at2 = text.index('uint32_t gG2Lc;'); pre = text[at2:text.index('\n}\n', at2) + 3] + '#define TRACK_LC gG2Lc\n'
    else: pre = 'static uint32_t old_lc;\n#define TRACK_LC old_lc\n'
    return pre + 'uint32_t gG7iLastCompleted;\n' + body
def board_build(tmp, name, edit=None, inc=None):
    d = tmp / name; d.mkdir()
    files = {'AmethystGpuCapture.h': (KIT / 'AmethystGpuCapture.h').read_text(), 'track.inc': inc or track_inc((KIT / 'AmethystGpuCxProbe.cpp').read_text(), True)}
    if edit:
        f, a, b = edit; need(files[f].count(a) == 1, f'board {name}: mutant text occurs {files[f].count(a)} times: {a}'); files[f] = files[f].replace(a, b)
    files['t.cpp'] = (KIT / 'check-gpu-gr2.cpp').read_text()   # beside the copies: a quoted include looks in its own folder first
    for f, x in files.items(): (d / f).write_text(x)
    p = subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', *SAN, '-I', d, '-I', KIT, '-I', ADRENO, d / 't.cpp', '-o', d / 't'],
                       capture_output=True, text=True)
    need(not p.returncode, f'board {name}: {p.stderr[-2500:]}'); return d / 't'
def ran(exe, *args): return subprocess.run([exe, *args], capture_output=True, text=True, env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
BOARD_MUTANTS = [('AmethystGpuCapture.h', 'if (!g->open) return false;', ''), ('AmethystGpuCapture.h', 'if (!g->aperture_have || !(', 'if (!('), ('AmethystGpuCapture.h', '        g->dbg_have = 0; ', '        '), ('AmethystGpuCapture.h', '!done && t >= AGC2_SAMPLE_AT', '!done && t'), ('AmethystGpuCapture.h', ' && sample_over && look_fence', ' && (sample_over || look_fence) && look_fence'), ('AmethystGpuCapture.h', 'return t >= AGC2_SAMPLE_AT && (', 'return (t || !t) && ('), ('AmethystGpuCapture.h', '(v >= NAC_DBG_FIRST && v <= NAC_DBG_LAST)', 'v <= NAC_DBG_LAST'), ('AmethystGpuCapture.h', '&& !g->aperture_have) {', ') {'),
    ('AmethystGpuCapture.h', 'if (reg == nac_pipe_regs[i]) return true;', 'if (reg <= nac_pipe_regs[i]) return true;'), ('AmethystGpuCapture.h', 'if (hangs > captures) return -874;', 'if (hangs > captures + 99) return -874;'),
    ('AmethystGpuCapture.h', 'if (s->done == 2) return -875;', ''), ('AmethystGpuCapture.h', 'if (unread) return -880;', 'if (unread && 0) return -880;'), ('AmethystGpuCapture.h', 'w->unread ? "a', 'w->unread && 0 ? "a'), ('AmethystGpuCapture.h', 's->name[0] ? s->name : "?", s->pid', '"?", s->pid'), ('AmethystGpuCapture.h', 'c[1] + c[2] + c[3]', 'c[1] + c[3]'), ('AmethystGpuCapture.h', 'w->wrong ? -878 : ', ''),
    ('AmethystGpuCapture.h', '*shown != n; ++*shown', '*shown != n; *shown = n'), ('AmethystGpuCapture.h', '|| reg == NAC_INT0);}', ');}'),
    ('track.inc', 'l.completed = g2Ended(st);', 'l.completed = st.completed;'), ('track.inc', 'agc2_ended(gG2Lc,', 'agc2_ended(AMS_KILLED,')]
def board(tmp):
    exe = board_build(tmp, 'new'); r = ran(exe); need(not r.returncode, 'board: ' + r.stdout + r.stderr[-1500:])
    q = ran(exe, 'track-new'); need(not q.returncode, 'board: the stuck test after a killed job: ' + q.stdout)
    o = board_build(tmp, 'old', inc=track_inc(old('scripts/log/AmethystGpuCxProbe.cpp'), False)); need(ran(o, 'track-old').returncode == 1, 'board: the old g7iTrack must call an idle GPU stuck after a killed job')
    def go(x): e = board_build(tmp, f'bm{x[0]}', x[1]); return ran(e).returncode == 0 and ran(e, 'track-new').returncode == 0
    with ThreadPoolExecutor(6) as pool: alive = [m[1][:60] for m, a in zip(BOARD_MUTANTS, pool.map(go, enumerate(BOARD_MUTANTS))) if a]
    need(not alive, 'board mutants survived: ' + '; '.join(alive))
    return r.stdout.strip() + f"; the old stuck test calls an idle GPU stuck after a killed job; mutants {len(BOARD_MUTANTS)}/{len(BOARD_MUTANTS)} caught"

# ---- gr2, the driver: tests/<test>.cpp over the real sources, as build-gpu-gr1a.py builds them ----
SMMU4K, PM4 = REPO.parent / '.scratch/gpu-src/ArmSmmu4K', REPO.parent / 'UniXNU/kits/AdrenoPM4'
DRIVER_SRCS = ['NativeAdrenoUserClient.cpp', 'NativeAdrenoSubmit.cpp', 'NativeAdrenoRing.cpp', 'NativeAdrenoVm.cpp', 'NativeAdrenoMemory.cpp', 'NativeAdrenoSmmuMemory.cpp', 'NativeAdrenoTimer.cpp',
               'NativeAdrenoProfile.cpp']
def host(text): return re.sub(r'__asm__ volatile\("d[ms]b [a-z]*" *::: *"memory"\)', '__atomic_thread_fence(__ATOMIC_SEQ_CST)', text)
def driver_objs(tmp):
    objs = []
    for c in [*sorted(SMMU4K.glob('ArmSmmu4K*.c')), PM4 / 'AdrenoPM4.c']:
        if c.name == 'ArmSmmu4KMmio.c': continue
        o = tmp / (c.stem + '.o'); objs.append(o)
        if not o.exists(): subprocess.run(['cc', '-c', '-g', '-w', '-I', SMMU4K, '-I', PM4, c, '-o', o], check=True)
    return objs
def driver_run(tmp, name, test, objs, edit=None, rev=None, extra=None, inc=None):
    """(ran and passed, output); None = did not compile"""
    w = tmp / ('d-' + name); (w / 'tests').mkdir(parents=True)
    if rev:
        tar = subprocess.run(['git', 'archive', rev], cwd=ADRENO, capture_output=True, check=True).stdout; src = tmp / ('src-' + name); src.mkdir(); subprocess.run(['tar', 'x', '-C', src], input=tar, check=True)
    else: src = ADRENO
    for f in src.iterdir():
        if f.suffix in ('.h', '.cpp'): (w / f.name).write_text(host(f.read_text()))
    for f in (src / 'tests').iterdir():
        if f.is_file(): shutil.copy(f, w / 'tests' / f.name)
    if extra: (w / 'tests' / (test + '.cpp')).write_text(extra)
    if edit:
        f, a, b = edit; x = (w / f).read_text(); need(x.count(a) == 1, f'driver {name}: mutant text occurs {x.count(a)} times: {a}'); (w / f).write_text(x.replace(a, b))
    (w / 'tests/hang_stubs.cpp').write_text('\n'.join(l for l in (w / 'tests/sink_stubs.cpp').read_text().splitlines() if 'proc_selfname' not in l) + '\n')
    for h in ('IOKit/IOTypes.h', 'IOKit/IOLib.h', 'IOKit/IOBufferMemoryDescriptor.h', 'IOKit/IODeviceMemory.h', 'kern/task.h'):
        (w / 'stub' / h).parent.mkdir(parents=True, exist_ok=True); (w / 'stub' / h).write_text('#pragma once\n')
    stubs = 'sink_stubs.cpp' if test == 'test_sink' else 'hang_stubs.cpp' if test in ('test_hang', 'test_capture', 'test_killed', 'test_names', 'test_reset', 'test_fault') else 'weak_stubs.cpp'
    (w / 'tests/weak_stubs.cpp').write_text(re.sub(r'(?m)^(extern "C" )?(IOReturn|bool|void|unsigned int|int) ', lambda m: (m[1] or '') + '__attribute__((weak)) ' + m[2] + ' ',
                                                   (w / 'tests/sink_stubs.cpp').read_text()))   # the test's own stand-ins win
    p = subprocess.run(['c++', '-std=c++17', *SAN, '-w', '-include', 'tests/XnuMemoryFixture.h', '-include', 'tests/sink_host.h', '-I', 'stub', '-I', '.', '-I', 'tests', '-I', SMMU4K, '-I', PM4, *(['-I', inc, '-I', KIT] if inc else []),
                        f'tests/{test}.cpp', f'tests/{stubs}', *DRIVER_SRCS, *objs, '-o', 't'], cwd=w, capture_output=True, text=True)
    if p.returncode: return None, p.stderr[-2500:]
    try: r = subprocess.run(['./t'], cwd=w, capture_output=True, text=True, timeout=120, env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
    except subprocess.TimeoutExpired: return False, 'timeout'
    shutil.rmtree(w, ignore_errors=True); return r.returncode == 0, (r.stdout + r.stderr)[-1500:].strip()
KILLED_TEST = """#define main hang_main
#include "test_hang.cpp"
#undef main
int main() {   // one hang, one recovery, then idle: is every job sent accounted for?
    uint32_t f=0;NativeAdrenoRecovery out{};Rig *r=rig(1,0);cp.hangs={r->web.iova};
    CHECK(!send(r,r->bb,&f) && !send(r,r->web,&f));ticks(r);CHECK(!r->submit.recover(reset,nullptr,&ringclock,&out));(void)r->submit.retireCompleted();
    const NativeAdrenoSubmitStats s=r->submit.stats();
    CHECK(!r->submit.outstanding());return s.submissions==s.completed+KILLED?0:7;
}
"""
S, H, C = 'NativeAdrenoSubmit.cpp', 'NativeAdrenoCapture.h', 'NativeAdrenoUserClient.cpp'
DRIVER_MUTANTS = [(S, '        ++stats_.killed;\n', ''), (S, '    if(!(native_adreno_watch&NAC_WATCH_SHADOW))return;\n', ''), (S, '    native_adreno_watched.look_fence=nac_slow_wants(&slow_);\n}\n', '    native_adreno_watched.look_fence=nac_slow_wants(&slow_);(void)slowLook();\n}\n'), (S, 'done==before || done>=last', 'done>=last'), (S, ' || native_adreno_watched.sample.done || ', ' || '), (H, '    if(touched) {', '    if(0) {'),
    (H, 'io->write(NAC_DBG_ADDR,old)', 'io->write(NAC_DBG_ADDR,0x7005)'), (H, 'io->write(NAC_APERTURE,r->aperture_old)', 'io->write(NAC_APERTURE,0x1000)'), (H, ' || r->aperture_back!=r->aperture_old', ''), (H, 'if(!debug || bad)continue;', 'if(bad)continue;'), (H, 's->checks>=NAC_LOOK_CHECKS && ', ''), (H, ' || old==NAC_ASLEEP', ''), (H, ' || r->aperture_old==NAC_ASLEEP', ''), (H, 'left<=o.size?o.size-left:0', 'left'), (H, 'if(i+1+p.count>pos)', 'if(i+p.count>pos)'),
    (H, 'still_running?2u:3u', '2u'), (H, '!r->ok?3u:', ''), (H, '!s->int_base && (int0', '(int0'), (H, 'else {if(s->have_pos)++s->row.moved;s->still=1;}', 'else {if(s->have_pos)++s->row.moved;}'),
    (H, '&& (int32_t)(e->done-j->fence)<0 && e->handle<j->vm_next', '&& e->handle<j->vm_next'), (H, 'if(u->page && u->page==e->page', 'if(0 && u->page==e->page'), (H, 'v->complete=!first ||', 'v->complete=1 ||'),
    (S, '!own->sampleWord(wait.at,&f.cpu,&f.ram)', '!own->sampleWord(wait.at,&f.cpu,&f.cpu)'), (S, 'if(row.end==1 && row.new_ms)', 'if(row.new_ms)'), (S, 'nac_slow_end(&slow_,native_adreno_vm_now_us?native_adreno_vm_now_us():0,2,&row)', 'nac_slow_end(&slow_,native_adreno_vm_now_us?native_adreno_vm_now_us():0,1,&row)'),
    (S, '{w.unread=1;continue;}', 'continue;'), (H, '#define NAC_LIFE 4096 ', '#define NAC_LIFE 512 '), (H, 'shown<NAC_LIFE_EACH && ', ''), (H, 'if(u->ms+2000<j->sent_ms)break;', 'if(u->ms+500<j->sent_ms)break;'), (H, '        if(!*steps)break;\n        --*steps;\n', ''), (H, 'v->cut=!steps;', 'v->cut=0;'),
    (H, 's->int_base=int0&NAC_INT0_HANG&(s->seen_ok?s->seen:~0u);', 's->int_base=int0&NAC_INT0_HANG;'), (H, 's->seen_ok=ok || end==2;s->seen=end==2?0:seen;', 's->seen_ok=ok;s->seen=seen;'), (H, 's->int_base=int0&NAC_INT0_HANG&(s->seen_ok?s->seen:~0u);', 's->int_base=s->seen;'),
    (H, 'q->set=!(w[k]&(1u<<17)) && ', 'q->set='), (H, 'if(w[k]&(1u<<18)) {memset(g,0,sizeof *g*NAC_GROUPS);continue;}', ''), (H, 'if(i<n && !nac_packet(w[i],&p))continue;', ''),
    (S, 'for(unsigned level=3;r.ok && level && !o->lead_at;--level)', 'for(unsigned level=1;r.ok && level && !o->lead_at;--level)'), (S, 'o->lead_at=at.base+4ull*(at.reached-n);', 'o->lead_at=at.base;'),
    (C, '        noteLife(*entry,NAC_FREE_ASKED);\n', ''), (C, '            noteLife(entry,NAC_UNMAPPED);\n', ''), (C, '    noteLife(*entry,NAC_MAPPED);\n', ''), (C, 'if(!(native_adreno_watch&NAC_WATCH_CAPTURE))return;', '')]
def gr2(tmp):
    objs = driver_objs(tmp)
    ok, out = driver_run(tmp, 'real', 'test_capture', objs); need(ok, 'gr2: ' + out)
    new, why = driver_run(tmp, 'killed', 'test_killed', objs, extra=KILLED_TEST.replace('KILLED', 's.killed')); need(new, 'gr2: the killed job is not counted: ' + why)
    was, why = driver_run(tmp, 'killed-old', 'test_killed', objs, rev=OLD_DRIVER, extra=KILLED_TEST.replace('KILLED', '0')); need(was is False and not why, 'gr2: the old driver must lose the killed job: ' + why)
    with ThreadPoolExecutor(6) as pool: res = list(pool.map(lambda x: driver_run(tmp, f'm{x[0]}', 'test_capture', objs, edit=x[1]), enumerate(DRIVER_MUTANTS)))
    for m, r in zip(DRIVER_MUTANTS, res): need(r[0] is not None, f'gr2 mutant does not compile: {m[1][:60]}: {r[1]}')
    alive = [m[1].strip()[:70] for m, r in zip(DRIVER_MUTANTS, res) if r[0]]; need(not alive, 'gr2 mutants survived: ' + '; '.join(alive))
    return out + f'; the old driver loses the killed job; mutants {len(DRIVER_MUTANTS)}/{len(DRIVER_MUTANTS)} caught'
# ---- gr2b, the names: the driver's own functions cut out of NativeAdrenoPublish.cpp, and the probe's closing-app row ----
P = 'NativeAdrenoPublish.cpp'
def cut(text, start, end):
    need(text.count(start) == 1, f'names: "{start}" occurs {text.count(start)} times'); at = text.index(start); return text[at:text.index(end, at) + len(end)] + '\n'
NAMES_M = [('the exited app\'s name for a returning address', 'for(i=gVmNamesUsed;i-->0;)if(gVmNames[i].vm==vm)break;', 'return;'), ('jobs and process id of the one before', '    gVmNames[i].pid=gVmNames[i].jobs=0;\n', ''),
    ('the oldest entry wins', 'for(uint32_t i=gVmNamesUsed;i-->0;)if(gVmNames[i].vm==vm)return gVmNames[i].name;', 'for(uint32_t i=0;i<gVmNamesUsed;++i)if(gVmNames[i].vm==vm)return gVmNames[i].name;'),
    ('no zero at the end', 'gVmNames[i].name[sizeof gVmNames[0].name-1]=0;', ''), ('the sample names nobody', 'strlcpy(s.name,vm?native_adreno_vm_owner(vm):"?",sizeof s.name);', ''),
    ('the sample has no process id', 'if(gVmNames[i].vm==vm) {s.pid=gVmNames[i].pid;break;}', ';'), ('the look never lets go', '        if(looked)return true;\n        IOSleep(1);\n', '        if(looked)return true;\n'),
    ('the time counts the wait for the lock', 'const uint64_t held=g.clock.now_us?g.clock.now_us(g.clock.cookie):0;', 'const uint64_t held=1;'), ('microseconds as ms', '(uint32_t)((now-held)/1000)', '(uint32_t)(now-held)'),
    ('the longest forgotten', 'if(ms>native_adreno_close_ms[3])', ''), ('no clock is a time', '    if(held) {\n', '    {\n')]
def names_run(tmp, tag, objs, pub, probe):
    q = tmp / ('inc-' + tag); q.mkdir()
    (q / 'names.inc').write_text(cut(pub, 'struct NativeAdrenoVmName {', 'gVmNamesUsed;') + 'extern "C" ' + cut(pub, 'const char *native_adreno_vm_owner(const void *vm)\n{', '\n}\n') + cut(pub, 'static void noteVmName(', '\n}\n')
        + cut(pub, 'extern "C" void native_adreno_note_job(', '\n}\n') + cut(pub, 'extern "C" bool native_adreno_healthy_look(', '\n}\n'))
    (q / 'close.inc').write_text(cut(pub, 'extern "C" {volatile uint32_t native_adreno_close_ms[4];}', '}') + cut(pub, 'static constexpr unsigned PendingMax', 'gPendingSince[PendingMax];') + cut(pub, 'IOReturn AGXDeviceUserClient::clientClose()', '\n}\n'))
    (q / 'late.inc').write_text(cut(probe, '    if (&native_adreno_close_ms && native_adreno_close_ms[0])\n', ';'))
    return driver_run(tmp, 'n-' + tag, 'test_names', objs, extra=(KIT / 'check-gpu-names.cpp').read_text(), inc=q)
R = 'NativeAdrenoRing.cpp'
RESET_M = [('never', '(framed && native_adreno_reset_every)', '(framed && 0)'), ('always, whatever the switch', '(framed && native_adreno_reset_every)', 'framed'), ('a table switch at every reset', 'table=changed && table_pending_;', 'table=reset;'),
    ('no wait for the job before', '        if(n)n=packet(words,n,RingWaitTimestamp,wait,4);\n', '        (void)wait;for(unsigned k=0;k<5 && n;++k)n=packet(words,n,0x10,nullptr,0);\n'),
    ('waits for its own fence', '(uint32_t)(at4>>32),seqno_},all', '(uint32_t)(at4>>32),seqno_+1},all'), ('the room for it is not counted', '(reset?resetWords():0)+(table?RingTableWords:0)+RingFramedFenceWords', '(changed?resetWords():0)+(table?RingTableWords:0)+RingFramedFenceWords-(reset&&!changed?500:0)'),
    ('the added ones miscounted', 'if(reset && !changed)', 'if(reset)'), ('a change of client forgotten', '    if(reset)reset_pending_=false;', '    (void)reset;')]
def reset(tmp):
    objs = driver_objs(tmp); ok, out = driver_run(tmp, 'reset', 'test_reset', objs); need(ok, 'reset: ' + str(out))
    with ThreadPoolExecutor(6) as pool: res = list(pool.map(lambda x: driver_run(tmp, f'r{x[0]}', 'test_reset', objs, edit=(R, *x[1][1:])), enumerate(RESET_M)))
    for m, r in zip(RESET_M, res): need(r[0] is not None, f'reset mutant does not compile: {m[0]}: {r[1]}')
    alive = [m[0] for m, r in zip(RESET_M, res) if r[0]]; need(not alive, f'reset mutants survived: {alive}')
    return out + f'; mutants {len(RESET_M)}/{len(RESET_M)} caught'
def names(tmp):
    objs = driver_objs(tmp); pub = (ADRENO / P).read_text(); probe = (KIT / 'AmethystGpuCxProbe.cpp').read_text()
    ok, out = names_run(tmp, 'real', objs, pub, probe); need(ok, f'names: {out}')
    for what, a, _ in NAMES_M: need(pub.count(a) == 1, f'names mutant "{what}": text occurs {pub.count(a)} times')
    with ThreadPoolExecutor(6) as pool: res = list(pool.map(lambda x: names_run(tmp, f'm{x[0]}', objs, pub.replace(x[1][1], x[1][2]), probe), enumerate(NAMES_M)))
    for m, r in zip(NAMES_M, res): need(r[0] is not None, f'names mutant does not compile: {m[0]}: {r[1]}')
    alive = [m[0] for m, r in zip(NAMES_M, res) if r[0]]; need(not alive, f'names mutants survived: {alive}')
    return out + f'; mutants {len(NAMES_M)}/{len(NAMES_M)} caught'
def driver_old(tmp):
    objs = driver_objs(tmp); tests = ['test_hang', 'test_sink', 'test_submit', 'test_userclient', 'test_bo_live', 'test_vm']
    with ThreadPoolExecutor(6) as pool: res = list(pool.map(lambda x: driver_run(tmp, 'o-' + x, x, objs), tests))
    for n, r in zip(tests, res): need(r[0], f'{n}: {r[1]}')
    return '\n'.join(r[1] for r in res)

# ---- gr2b: the presenter rule (NativeGOPSwap.h) and the time split (AmethystGpuSplit.h) ----
SWAP_NEW = [('late frame behind a hang counts', '            s->held = 1; --s->failures; --s->window_overdue;\n', ''), ('dropped although it was the display\'s own', 'if (held && other) ++s->forgiven;', 'if (held && !failed) ++s->forgiven;'),
    ('stays off although it did not count', '{s->swap.switched_off = 0; s->disabled = 0; ++s->ons;}', '{}'), ('no failed-recovery stop', 'if (failed && s->rule) s->no_retry = 1;', ''),
    ('no limit on retries', ' || s->retries >= NGS_RETRIES) return 0;', ') return 0;'), ('calm time never grows', '(uint64_t)NGS_CALM_MS << s->retries', '(uint64_t)NGS_CALM_MS'), ('no calm time', '    if (now_ms - s->off_seen_ms < ((uint64_t)NGS_CALM_MS << s->retries)) return 0;\n', ''),
    ('three more failures after a try', 's->failures = NGS_FAILURE_LIMIT - 1u;', 's->failures = 0;'), ('a hang does not restart the calm time', 's->window = 1; s->off_seen_ms = 0;', 's->window = 1;'),
    ('no client does not restart it', '{s->off_seen_ms = 0; return 0;}\n    if (!s->off', '{return 0;}\n    if (!s->off'), ('the rule ignores its switch: retry', 'if (!s->rule || s->no_retry', 'if (s->no_retry'), ('the rule ignores its switch: window', 'if (!s->window && s->rule && s->swap.offered', 'if (!s->window && s->swap.offered'),
    ('undecided for ever', ' && now_ms - s->swap.offered_at_ms < NGS_UNDECIDED_MS;', ';'), ('a warm-up frame taken back', 's->swap.overdue && s->swap.sequence > s->warmup_swaps && s->failures', 's->swap.overdue && s->failures'), ('the switch-off frame not marked', '    s->swap.switched_off = a->switched_off;\n', '')]
SPLIT_M = [('a finished job waits', ' && (int32_t)(k->job[i].fence - k->retired) > 0) return AGW_WAIT;', ') return AGW_WAIT;'), ('the turn not seen', 'if (k->waiter[i] == web) return AGW_WAIT;', 'if (0) return AGW_WAIT;'),
    ('a held lock is idle', 'if (!k->known) return AGW_UNKNOWN;', 'if (!k->known) return AGW_CPU;'), ('jobs in the wrong run', 's->run[(s->runs - 1u) % AGW_RUNS].jobs += ended;', '(void)ended;'), ('cut not said', '*cut = 1; break;', 'break;'), ('no 2 s limit', 'r->from_ms > back ? r->from_ms : back', 'r->from_ms')]
def headers_test(tmp, tag, test, header, text, folder):
    d = tmp / tag; d.mkdir()
    for f in folder.glob('*.h'): shutil.copy(f, d / f.name)
    (d / header).write_text(text); shutil.copy(test, d / 't.c')
    p = subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Wno-unused', '-Werror', *SAN, '-I', d, d / 't.c', '-o', d / 't'], capture_output=True, text=True); need(not p.returncode, f'{tag}: {p.stderr[-2000:]}')
    r = subprocess.run([d / 't'], capture_output=True, text=True, timeout=60); return r.returncode == 0, r.stdout.strip() + r.stderr[-800:]
def with_mutants(tmp, name, test, folder, header, mutants):
    h = (folder / header).read_text(); ok, out = headers_test(tmp, name, test, header, h, folder); need(ok, f'{name}: {out}')
    for what, a, _ in mutants: need(h.count(a) == 1, f'{name} mutant "{what}": text occurs {h.count(a)} times')
    with ThreadPoolExecutor(6) as pool: res = list(pool.map(lambda x: headers_test(tmp, f'{name}-m{x[0]}', test, header, h.replace(x[1][1], x[1][2]), folder)[0], enumerate(mutants)))
    alive = [m[0] for m, r in zip(mutants, res) if r]; need(not alive, f'{name} mutants survived: {alive}')
    return out + f'; mutants {len(mutants)}/{len(mutants)} caught'
def present(tmp): return with_mutants(tmp, 'present', NMD / 'Test/check-gop-swap.c', NMD, 'NativeGOPSwap.h', SWAP_NEW) + '\nPASS gr2b presenter rule: gr2\'s frame 9067 no longer counts, rule off = the old behaviour; 3 tries after 60, 120, 240 s'
def split(tmp): return with_mutants(tmp, 'split', KIT / 'check-gpu-split.c', KIT, 'AmethystGpuSplit.h', SPLIT_M)

# ---- gr2c: -803 on the screen, the 65 C rows ----
NOTES_M = [('NativeGOPRow.h', 'now_ms - l->at_ms < NGR_LATE_SHOWN_MS', '1'), ('NativeGOPRow.h', 'if (counted > l->counted) l->at_ms', 'if (counted != l->counted) l->at_ms'), ('NativeGOPRow.h', ' : rest ? rest : 1;', ' : 1;'),
    ('NativeGOPRow.h', '    if (off) return -802;\n    return ngr_late_fresh', '    return ngr_late_fresh'), ('NativeGOPRow.h', '    c.overdue = 0;\n    return c;', '    return c;'), ('NativeGOPRow.h', 'if (verdict != -803) return verdict ? verdict :', 'if (verdict != -803) return'),
    ('AmethystGpuThermal.h', 'if (hottest_deci >= AGT_WARN_OVER_DECI) return 0;', 'if (hottest_deci >= AGT_WARN_DECI) return 0;'), ('AmethystGpuThermal.h', 'w->on = 1; ++w->count;', '++w->count;'), ('AmethystGpuThermal.h', 'if (hottest_deci > w->highest) w->highest = hottest_deci;\n', '')]
def screen(tmp):
    texts = {'NativeGOPRow.h': (NMD / 'NativeGOPRow.h').read_text(), 'AmethystGpuThermal.h': (KIT / 'AmethystGpuThermal.h').read_text(), 'AmethystStageScreen.h': (KIT / 'AmethystStageScreen.h').read_text()}
    def one(name, edit=None, test='check-gr2c-notes.c'):
        d = tmp / ('s-' + name); d.mkdir()
        for h in NMD.glob('*.h'): shutil.copy(h, d / h.name)
        for f, x in texts.items(): (d / f).write_text(x.replace(edit[1], edit[2]) if edit and edit[0] == f else x)
        shutil.copy(KIT / test, d / 't.c')
        p = subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Wno-unused', '-Werror', *SAN, '-I', d, d / 't.c', '-o', d / 't'], capture_output=True, text=True); need(not p.returncode, f'screen {name}: {p.stderr[-2000:]}')
        q = subprocess.run([d / 't'], capture_output=True, text=True, timeout=60); return q.returncode == 0, q.stdout.strip() + q.stderr[-600:]
    ok, out = one('real'); need(ok, 'screen: ' + out); ok, two = one('stage', test='check-stage-screen.c'); need(ok, 'screen: ' + two)
    for f, a, _ in NOTES_M: need(texts[f].count(a) == 1, f'screen mutant text occurs {texts[f].count(a)} times: {a[:70]}')
    alive = [m[1][:60] for i, m in enumerate(NOTES_M) if one(f'm{i}', m)[0]]; need(not alive, f'screen mutants survived: {alive}')
    pres, probe = (NMD / 'NativeGOPPresenter.cpp').read_text(), (KIT / 'AmethystGpuCxProbe.cpp').read_text()
    for what, ok in (('the logged verdict is still the full judge', 'int failed=ngj_step(&judge,seconds,&c,&g);' in pres and 'g8a verdict=%d' in pres), ('the screen asks the new rule', '*verdict=ngr_fault_screen(ngr_screen_verdict(&seen,now,judge.verdict,rest.verdict,off),faultFirst,' in pres),
                     ('a reset row and switch in the probe', probe.count('native_adreno_reset_every = lc & AMS_RESET ? 1u : 0u;') == 1), ('the 65 C row votes nothing', 'agt_warn_step(&warn, hottest, s.seconds)' in probe)): need(ok, 'screen: not true any more: ' + what)
    return out + f'; mutants {len(NOTES_M)}/{len(NOTES_M)} caught\n' + two
def main():
    todo = {'f0': f0, '816': b816, 'switches': switches, 'board': board, 'gr2': gr2, 'present': present, 'split': split, 'names': names, 'reset': reset, 'screen': screen, 'kb13': kb13, 'sp1': sp1, 'driver-old': driver_old}
    want = sys.argv[1:] or list(todo)
    with tempfile.TemporaryDirectory(prefix='boot1-') as t:
        for w in want: need(w in todo, f'unknown part {w}'); print(todo[w](Path(t)), flush=True)
if __name__ == '__main__': main()
