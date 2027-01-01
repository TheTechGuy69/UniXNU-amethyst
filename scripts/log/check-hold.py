#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9a-nm-fix-1, the flicker lock: once the presenter is off the picture changes at most once more, to the newest finished one, and stands still until the restart;
before that the screen only goes forward; the status text does not blink; the buttons and the display's power do not depend on it; without bit 42 the display is the code
before, same trace. PC only. usage: check-hold.py"""
import importlib.util, re, shutil, subprocess, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent
_s = importlib.util.spec_from_file_location('b1', KIT / 'check-boot1.py'); b1 = importlib.util.module_from_spec(_s); _s.loader.exec_module(b1)
NMD, REPO = b1.NMD, b1.REPO; BASE = 'f8edf85'   # the last commit before it, g9a-wait's
D, S, P = (f'drivers/NativeMobileDisplay/{f}' for f in ('NativeLegacyDisplay.cpp', 'NativeGOPSwap.h', 'NativeGOPPresenter.cpp'))
MUTS = [(D, 'the CPU goes on copying', '        native_legacy_hold=2;native_legacy_hold_counts[2]=how;', '        native_legacy_hold_counts[2]=how;'), (D, 'black is still drawn', '        if(!surface && holdsBack(nullptr)) {', '        if(0) {'),
        (D, 'black after the off', 'if(h==2 || (h && !surface))', 'if(h==2)'), (D, 'newer frames are drawn while an old copy can land', '        if(!gpuBypass && holdsBack(surface)) {', '        if(0) {'), (D, 'the repaint is not the last change', '            if(holdPicture())holdDone(HOLD_COPIED);\n        }', '        }'),
        (D, "the failed frame's copy is not the last change", '        if(gpuBypass)outShown=true;\n        if(holdPicture())holdDone(HOLD_COPIED);\n', '        if(gpuBypass)outShown=true;\n'), (D, 'a repaint after a landing that was seen', 'if(h && !outShown) {', 'if(0) {'),
        (D, 'a good copy on its way at the off is not the last change', '            if(holdPicture()==1)holdDone(HOLD_LANDED);', '            '),
        (D, 'the landing forgotten', '        outShown=false;\n        if(holdPicture()==2)', '        if(holdPicture()==2)'), (D, 'the freeze loses the newest', 'stalePending=true;if(fenceTimer)', 'if(fenceTimer)'), (D, 'a delayed older frame after a waiting one', 'keepShown(surface);++copiesDone;return true;', 'keepShown(surface);return true;'),
        (D, 'a delayed frame is drawn when still', 'if(step==NATIVE_LEGACY_LATE_PRESENT && holdsBack(', 'if(0 && holdsBack('), (D, 'the surface is kept', 'native_legacy_hold_counts[2]=how;dropShown();', 'native_legacy_hold_counts[2]=how;'), (D, 'the switch ignored', '(wide&NATIVE_LEGACY_HOLD_NEEDS)==NATIVE_LEGACY_HOLD_NEEDS?1:0', '1?1:0'),
        (S, 'the tries after a calm time go on', 'if (s->hold) return 0;', ''), (S, 'the recovery switches it on again', 'if (s->swap.switched_off && !s->hold)', 'if (s->swap.switched_off)'),
        (P, 'the off is not published', 'native_gop_held=st.hold && st.disabled?1:0;', 'native_gop_held=0;'), (P, 'the old copy is not published', 'native_gop_copy_out=st.swap.offered && st.swap.expired?1:0;', 'native_gop_copy_out=0;')]
def need(ok, what):
    if not ok: raise SystemExit(f'check-hold: FAIL {what}')
def old(f): return subprocess.run(['git', 'show', f'{BASE}:{f}'], cwd=REPO, capture_output=True, text=True, check=True).stdout
def build(tmp, tag, t):
    d = tmp / tag; d.mkdir(); new = 'native_legacy_hold' in t[D]
    for h in NMD.glob('*.h'): shutil.copy(h, d / h.name)
    (d / 'NativeGOPSwap.h').write_text(t[S]); src = b1.f0_source(t[D]); src = src[:src.index('// CUT')]; late = b1.method(t[D], '    void lateTick() {')
    def sub(a, b):
        nonlocal src; need(src.count(a) == 1, f'{tag}: the test head has changed: {a}'); src = src.replace(a, b)
    sub('#include <cstdlib>\n', '#include <cstdlib>\n#include <string>\n'); sub('static int gShown;', 'void screenWrite(int,int);static struct Screen {int v;operator int() const {return v;}Screen &operator=(int n) {const int o=v;v=n;screenWrite(o,n);return *this;}} gShown;')
    sub('    void lateTick() {}', late + '    native_legacy_lat latency={};void publishLatency() {}\n'); sub('struct {const void *surface;uint32_t target,copies_at,submitted_at;uint64_t since_us;} late={};', 'native_legacy_late late={};')
    sub('void dropLate(unsigned) {late={};}', 'void dropLate(unsigned) {if(late.surface)const_cast<OSObject *>(static_cast<const OSObject *>(late.surface))->release();late={};}')
    tail = (KIT / 'check-hold.cpp').read_text(); pub = next(l for l in t[P].splitlines() if l.startswith('    native_gop_copy_out=')) if new else ''
    tail = tail.replace('{PUBLISH}', '{' + re.sub(r'\bst\.', 'P.st.', pub) + '}').replace('    HOLDCLEAR\n', '    native_legacy_hold=0;for(auto &v:native_legacy_hold_counts)v=0;\n' if new else '').replace('P.st.hold=gLock;', 'P.st.hold=gLock;' if new else '')
    if not new: tail = tail.replace('native_legacy_hold', 'native_gop_held')
    (d / 't.cpp').write_text(src + tail); p = subprocess.run(['c++', '-std=c++17', '-O1', '-w', *b1.SAN, '-I', d, d / 't.cpp', '-o', d / 't'], capture_output=True, text=True)
    need(not p.returncode, f'{tag} does not compile: {p.stderr[:2500]}'); return d / 't'
def run(exe, lock, seeds):
    try: q = subprocess.run([exe, str(lock), str(seeds)], capture_output=True, text=True, timeout=100)
    except subprocess.TimeoutExpired: return False, 'it never ended'
    return q.returncode == 0, (q.stdout + q.stderr[-1200:]).strip()
TEXT = r'''#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <vector>
#include "AmethystGpuG5dScreen.h"
int main() {
    const unsigned w = 1220, h = 600; const char *l[][2] = {{"GPU STOPPED -841", "RESTARTING IN 60"}, {"PICTURE HELD CODE -891", "HOLD POWER TO RESTART"}, {"G8D2 P=ON V=1 T=120", "NM CPU=5 50.3 51.5 HOT"}, {"", ""}, {"ABCDEFGHIJKLMNOPQRSTUVWXYZ", "0123456789012345678901234567"}};
    for (auto &x : l) {std::vector<uint32_t> a(w * h, 0x123456u), b(w * h, 0x123456u); ag5s_draw(a.data(), w * 4, w, x[0], x[1]); ag5s_draw_steady(b.data(), w * 4, w, x[0], x[1]); if (a != b) {printf("another picture: %s\n", x[0]); return 1;}}
    return 0;
}
'''
def text(tmp):
    d = tmp / 'text'; d.mkdir(); (d / 't.cpp').write_text(TEXT); p = subprocess.run(['c++', '-std=c++17', '-w', *b1.SAN, '-I', KIT, d / 't.cpp', '-o', d / 't'], capture_output=True, text=True); need(not p.returncode, 'text: ' + p.stderr[-1500:])
    q = subprocess.run([d / 't'], capture_output=True, text=True); need(not q.returncode, 'text: ' + q.stdout + q.stderr[-800:])
    h = (KIT / 'AmethystGpuG5dScreen.h').read_text(); body = h[h.index('static inline void ag5s_draw_steady'):]; need(len(re.findall(r'\bfb\[[^;]*\] = ', body)) == 1, 'the steady text writes each pixel once')
    return 'PASS text: the same letters, each pixel written once with its last value, never cleared first'
def sources():
    x, p, d, b = (KIT / 'AmethystGpuCxProbe.cpp').read_text(), (REPO / P).read_text(), (REPO / D).read_text(), (KIT / 'AmethystButtons.cpp').read_text()
    need(re.search(r'void g5dShow\(const char \*line1, const char \*line2\) \{\n    if \(!gFb \|\| pictureHeld\(\)\) return;\n    if \(holdOn\(\)\) ag5s_draw_steady', x), 'no status text on a held picture')
    need(x.count('ag5s_draw(') == 1 and x.count('amethyst_hold_text') == 1, 'the texts all go through g5dShow'); need('lit && !pictureHeld()' in x and 'if (!pictureHeld()) adg_restore(' in x, 'the digit guide leaves a held picture alone')
    pub = p[p.index('void NativeGOPPresenter::publish() {'):]; need('native_gop_held=' in pub[:pub.index('\n}\n')], 'published with the counters')
    for m in re.finditer(r'(?<![.\w>])act\((?!const)', p): need('publish();' in p[max(0, m.start() - 700):m.start()], 'the display is told after the state is published')
    for w in ('native_legacy', 'native_gop', 'pictureHeld', 'GPU-CX'): need(w not in b, 'the buttons know nothing of the display')
    pw = d[d.index('IOReturn requestPowerChange('):]; need('hold' not in pw[:pw.index('\n    }\n')], "the display's power does not ask the lock")
    need('thread_start' in b, 'the buttons have their own thread'); return 'PASS sources: no text and no digit guide on a held picture, the buttons and the display power do not ask the lock'
if __name__ == '__main__':
    now = {f: (REPO / f).read_text() for f in (D, S, P)}; jobs = [('new', now), ('old', {f: old(f) for f in (D, S, P)})]
    for i, (f, what, a, b) in enumerate(MUTS): need(now[f].count(a) == 1, f'planted bug "{what}": text occurs {now[f].count(a)} times'); jobs.append((f'm{i}', dict(now, **{f: now[f].replace(a, b)})))
    with tempfile.TemporaryDirectory(prefix='hold-') as t, ThreadPoolExecutor(4) as pool:
        t = Path(t); print(sources()); print(text(t)); exes = list(pool.map(lambda j: build(t, *j), jobs))
        on, off, was = pool.map(lambda a: run(*a), [(exes[0], 1, 3000), (exes[0], 0, 1500), (exes[1], 0, 1500)])
        need(on[0], on[1]); print('PASS lock on: ' + on[1].splitlines()[0]); need(off[1] == was[1] and 'TRACE' in off[1], f'switch off is not the code before: {off[1]} / {was[1]}')
        n = int(re.search(r'order: (\d+)', was[1])[1]); need(n > 60, f'the old code must show the flicker in g9a-wait\'s order: {n}'); print(f'PASS lock off: the same trace as {BASE} ({off[1].split()[-1]}); there the screen changes {n} times after the off')
        res = list(pool.map(lambda e: run(e, 1, 300) if e is not exes[2 + next(i for i, m in enumerate(MUTS) if m[1] == 'the switch ignored')] else run(e, 0, 300), exes[2:])); ref = run(exes[0], 0, 300)
        alive = [m[1] for m, r in zip(MUTS, res) if r[0] and not (m[1] == 'the switch ignored' and r[1] != ref[1])]; need(not alive, f'planted bugs not caught: {alive}')
        print(f'PASS check-hold: planted bugs {len(MUTS)}/{len(MUTS)} caught')
