#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9a-nm-fix-1: a GPU wait lasts as long as its caller asked, never holds the driver's lock, and ends at once when the GPU is reset, the process dies or the phone
shuts down; the hang check does not depend on it; without bit 41 the old loop runs. PC only. The driver's and the board's code are the real ones, threads and time too.
usage: check-long-wait.py [--driver FOLDER]"""
import importlib.util, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent
_s = importlib.util.spec_from_file_location('b1', KIT / 'check-boot1.py'); b1 = importlib.util.module_from_spec(_s); _s.loader.exec_module(b1)
if '--driver' in sys.argv: b1.ADRENO = Path(sys.argv[sys.argv.index('--driver') + 1])
D = b1.ADRENO
CASES = ['job 20', 'job 95', 'job 379', 'job 2000', 'time', 'reset', 'failedreset', 'dies', 'shutdown', 'closed', 'gx', 'service', 'hang', 'clock', 'off']
L, W, B, S = 'NativeAdrenoLongWait.h', 'wait.inc', 'AmethystGpuLongWait.h', 'NativeAdrenoSubmit.cpp'
MUTS = [('the 50 ms end is back', B, '    return NAW_GO_ON;\n}\nstatic uint32_t alw_awake', '    return waited_us > 50000 ? NAW_STOPPED : NAW_GO_ON;\n}\nstatic uint32_t alw_awake', 'job 95'), ('the lock held over the pause', L, '            h.unlock();\n', '            h.pause(waited);h.unlock();\n', 'job 379'),
        ('a reset is not noticed', S, 'native_adreno_resets_begun=native_adreno_resets_begun+1;', '', 'reset'), ('a busy lock is waited for', L, 'else if(h.tryLock())', 'else if(h.lock())', 'dies'),
        ('the power looked at without the lock', B, '    if (gG7fClosed) return NAW_STOPPED;\n    if (current', '    (void)g5dGate(nullptr);\n    if (gG7fClosed) return NAW_STOPPED;\n    if (current', 'reset'),
        ('a dying process waits on', B, 'if (current_thread_aborted()) return NAW_KILLED;', '', 'dies'), ('a shutdown waits', B, 'if (get_system_inshutdown()) return NAW_SHUTDOWN;', '', 'shutdown'),
        ('a closed connection waits on', L, 'else if(!h.live())end=NAW_CLOSED;', '', 'closed'), ('lost power is not noticed', B, 'if (g5dGate(nullptr)) {', 'if (0) {', 'gx'), ('time up is never said', L, 'waited>=limit_us)end=NAW_TIME', 'waited>=limit_us*100)end=NAW_TIME', 'time'),
        ('time up too early', L, 'waited>=limit_us)end=NAW_TIME', 'waited>=limit_us/2)end=NAW_TIME', 'time'), ('a clock that stands still', L, '++still>=NAW_STILL', '++still>=0xffffffffu', 'clock'), ('the over-100 count', L, 'waited>100000', 'waited>1000000', 'job 379'),
        ('the longest wait', L, 'while(waited>most', 'while(waited<most', 'job 95'), ('the switch ignored', B, 'gAlwOn = want && have;', 'gAlwOn = have;', 'off'), ('a reset answered as done', W, 'default:return kIOReturnAborted;', 'default:return kIOReturnSuccess;', 'reset')]
def need(ok, what):
    if not ok: raise SystemExit(f'check-long-wait: FAIL {what}')
def cut(t, a, z, what): need(t.count(a) == 1 and z in t[t.index(a):], f'{what} is not where it was'); return t[t.index(a):t.index(z, t.index(a))]
def files():
    p, x = (D / 'NativeAdrenoPublish.cpp').read_text(), (KIT / 'AmethystGpuCxProbe.cpp').read_text()
    loop = cut(p, '    if(method==NativeAdrenoMethodWaitFence && connection->live_ && input', '    } else if(method==NativeAdrenoMethodBoMap', "runCore's wait")
    wait = ('#include "NativeAdrenoLongWait.h"\nextern "C" {volatile uint64_t native_adreno_wait_outer[4];}\n' + cut(p, 'extern "C" {const struct NativeAdrenoWaitBoard', '/* LONG WAIT END */', 'the long wait') +
            'IOReturn waitCall(AGXDeviceUserClient *connection,uint32_t method,const void *input,size_t input_size,void *output,size_t output_size) {\n    IOReturn status=kIOReturnNotReady;\n' + loop + '    }\n    return status;\n}\n')
    friends = '\n'.join(l for l in cut(p, 'class AGXDeviceUserClient : public IOUserClient {', '\n};', 'the class').splitlines() if l.strip().startswith('friend struct')) + '\n'
    return {'friends.inc': friends, W: wait, 'idle.inc': cut(x, 'int g7fIdle(void *) {', 'const NativeAdrenoRingClock gClock7f', 'g7fIdle'), B: (KIT / B).read_text(), L: (D / L).read_text()}
def build(tmp, objs, have, tag, mut):
    w = tmp / tag; (w / 'tests').mkdir(parents=True)
    for f in D.iterdir():
        if f.suffix in ('.h', '.cpp'): (w / f.name).write_text(b1.host(f.read_text()))
    for f in (D / 'tests').iterdir():
        if f.is_file(): (w / 'tests' / f.name).write_bytes(f.read_bytes())
    for f, t in have.items(): (w / f).write_text(t)
    (w / 'tests/t.cpp').write_text((KIT / 'check-long-wait.cpp').read_text())
    if mut: t = (w / mut[1]).read_text(); need(t.count(mut[2]) == 1, f'{mut[0]}: text occurs {t.count(mut[2])} times'); (w / mut[1]).write_text(t.replace(mut[2], mut[3]))
    if mut and 'h.lock()' in mut[3]: t = (w / W).read_text(); (w / W).write_text(t.replace('    void unlock()', '    bool lock() {IOLockLock(g.lock);return true;}\n    void unlock()'))
    (w / 'tests/hang_stubs.cpp').write_text('\n'.join(l for l in (w / 'tests/sink_stubs.cpp').read_text().splitlines() if 'proc_selfname' not in l) + '\n')
    for h in ('IOKit/IOTypes.h', 'IOKit/IOLib.h', 'IOKit/IOBufferMemoryDescriptor.h', 'IOKit/IODeviceMemory.h', 'kern/task.h'): (w / 'stub' / h).parent.mkdir(parents=True, exist_ok=True); (w / 'stub' / h).write_text('#pragma once\n')
    cc = ['c++', '-std=c++17', *b1.SAN, '-w', '-pthread', '-include', 'tests/XnuMemoryFixture.h', '-include', 'tests/sink_host.h', '-I', 'stub', '-I', '.', '-I', 'tests', '-I', b1.SMMU4K, '-I', b1.PM4, '-I', KIT]
    def sh(c): p = subprocess.run(c, cwd=w, capture_output=True, text=True); need(not p.returncode, f'{tag} does not compile: {p.stderr[:3000]}')
    own = [f for f in (*b1.DRIVER_SRCS, 'tests/hang_stubs.cpp') if tag == 'real' or (mut and mut[1] == f)]   # the driver's files are compiled once; a planted bug compiles the file it is in
    with ThreadPoolExecutor(4) as pool: list(pool.map(lambda f: sh([*cc, '-c', f, '-o', Path(f).stem + '.o']), own))
    o = [(w if f in own else tmp / 'real') / (Path(f).stem + '.o') for f in (*b1.DRIVER_SRCS, 'tests/hang_stubs.cpp')]
    sh([*cc, 'tests/t.cpp', *o, *objs, '-o', 't']); return w
def run(w, case, limit=25):
    import os
    try: r = subprocess.run(['./t', *case.split()], cwd=w, capture_output=True, text=True, timeout=limit, env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
    except subprocess.TimeoutExpired: return False, 'it never ended'
    return r.returncode == 0, (r.stdout + r.stderr).strip()[-900:]
def sources():
    p, x, c = (D / 'NativeAdrenoPublish.cpp').read_text(), (KIT / 'AmethystGpuCxProbe.cpp').read_text(), (D / S).read_text()
    need(p.count('IOSleep(500);\n        IOLockLock(g.lock);\n        bool hung=false;') == 1, 'the hang check looks every 500 ms from its own thread')
    need('native_adreno_wait' not in c and 'long_wait' not in c, 'the hang check and the reset know nothing of the waits')
    rec = c[c.index('IOReturn NativeAdrenoSubmit::recover('):]; need(rec.index('native_adreno_resets_begun=') < rec.index('return poison();') < rec.index('restart(cookie'), 'the waits are told before the reset touches the GPU')
    need(x.count('alw_setup();') == 1 and x.count('alw_second(s.seconds);') == 1 and x.index('void g7iForward()') < x.index('alw_setup();') < x.index('g7f1 forwarding backboardd'), 'switched on with the live service only')
    need('return 1;   // each wait: 2500 polls or 50 ms' in x, "the probe's own start-up waits keep their 50 ms")
    imp = (KIT / 'build-gpu-g7d3.py').read_text(); need("'_current_thread_aborted', '_get_system_inshutdown'" in imp, 'the two kernel functions are on the reviewed list')
    return 'PASS sources: the hang check has its own thread and time, a reset is announced before it touches the GPU, start-up waits keep their 50 ms'
if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='long-wait-') as t:
        t = Path(t); objs, have = b1.driver_objs(t), files(); print(sources())
        real = build(t, objs, have, 'real', None)
        if '--only' in sys.argv: print(run(real, sys.argv[sys.argv.index('--only') + 1])); sys.exit()
        with ThreadPoolExecutor(3) as pool: res = list(pool.map(lambda c: run(real, c), CASES))   # they mostly sleep
        for c, (ok, out) in zip(CASES, res): need(ok, f'{c}: {out}'); print(f'PASS {c}: {out}')
        def bad(m): i, m = m; return m[0], m[4], build(t, objs, have, f'm{i}', m)
        with ThreadPoolExecutor(3) as pool:
            built = list(pool.map(bad, enumerate(MUTS)))
            for (name, case, w), (ok, _) in zip(built, pool.map(lambda x: run(x[2], x[1], 8), built)): need(not ok, f'planted bug not caught: {name}')
        print(f'PASS check-long-wait: {len(CASES)} runs with real threads; planted bugs {len(MUTS)}/{len(MUTS)} caught')
