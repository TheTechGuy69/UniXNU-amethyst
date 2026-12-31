#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9a: the five ways NativeMetal can fail to start, each must end with Turnip drawing, its code in the log and on the screen (TP-88x). PC only.
The driver's own code (cut out of NativeAdrenoPublish.cpp) and the board's run; launchd, the two processes and Metal's loader are played, no pixel is drawn.
What a process does without a usable plugin is not known for sure (it may live on without a device or end), so both are played.
usage: check-g9a-fallback.py [--driver FOLDER]"""
import subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent; D = KIT.parents[1] / 'drivers/Adreno740'
if '--driver' in sys.argv: D = Path(sys.argv[sys.argv.index('--driver') + 1])
CASES = [('1 plugin missing, both live on without a device', 'stays 0 stays 0 -889'), ('1 plugin missing, backboardd ends', 'dies 1000 stays 0 -887'), ('1 plugin missing, SpringBoard ends', 'runs 0 dies 1000 -887'),
         ('2 wrong signature, loading is refused', 'stays 0 stays 0 -889'), ('2 wrong signature, iOS ends both', 'dies 400 dies 400 -887'),
         ('3 crash at load, backboardd', 'dies 200 runs 0 -887'), ('3 crash at load, SpringBoard', 'runs 0 dies 200 -887'), ('3 crash at load, both', 'dies 200 dies 200 -887'),
         ('4 no frame in 90 s', 'noframe 0 runs 0 -886'), ('4 no frame, SpringBoard ends once too', 'noframe 0 dies 85000 -886'), ('4 no frame, SpringBoard ends every 45 s: its rule is first', 'noframe 0 dies 45000 -887'),
         ('5 two exits in 120 s, backboardd', 'dies 40000 runs 0 -887'), ('5 two exits in 120 s, SpringBoard', 'runs 0 dies 55000 -887'),
         ('control: all well', 'runs 0 runs 0 0'), ('control: an exit every 200 s is not the rule', 'runs 0 dies 200000 0')]
H, B, P = 'NativeAdrenoPluginChoice.h', 'AmethystGpuPlugin.h', 'driver.inc'
MUTS = [('nobody is ended', B, 'if (same) proc_signal(pid[i], 9);', ''), ('NativeMetal again', H, 'p.native=!c->trip;', 'p.native=true;'), ('others stay locked out', H, 'if(c->trip)return true;', ''),
        ('no 60 s rule', H, 'npc_trip(c,NPC_NO_OPEN,now);', '{}'), ('no 90 s rule', H, 'npc_trip(c,NPC_NO_FRAME,now);', '{}'), ('exits not counted', H, 'starts>=3', 'starts>=99'),
        ('the driver never answers', P, 'if(!native)return nullptr;', 'return nullptr;'), ('the lock is kept', P, 'const bool yes=npc_open(&gPlugin,name,pid,now,frames);\n    IOLockUnlock(lock);', 'const bool yes=npc_open(&gPlugin,name,pid,now,frames);')]
def need(ok, what):
    if not ok: raise SystemExit(f'check-g9a-fallback: FAIL {what}')
def run(x):
    d, name, mut = x; d.mkdir(); p = (D / 'NativeAdrenoPublish.cpp').read_text(); a, z = 'static NativeAdrenoPluginChoice gPlugin;', '/* g9a: the shaders NativeMetal compiled itself'
    need(p.count(a) == p.count(z) == 1, 'the driver code is not where it was')
    files = {P: p[p.index(a):p.index(z)], H: (D / H).read_text(), B: (KIT / B).read_text(), 'm.cpp': (KIT / 'check-g9a-fallback.cpp').read_text()}
    if mut: need(files[mut[0]].count(mut[1]) == 1, f'{name}: text not found once'); files[mut[0]] = files[mut[0]].replace(mut[1], mut[2])
    for f, t in files.items(): (d / f).write_text(t)
    c = subprocess.run(['clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Wno-unused', '-Wno-unused-parameter', '-Werror', '-fsanitize=address,undefined', f'-I{KIT}', 'm.cpp', '-o', 't'], cwd=d, capture_output=True, text=True)
    need(not c.returncode, f'{name}: does not compile: {c.stderr[-900:]}')
    res = []
    for n, args in CASES:
        r = subprocess.run(['./t', *args.split()], cwd=d, capture_output=True, text=True, timeout=60); res.append((n, r.returncode, (r.stdout + r.stderr).strip()))
    return name, res
if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='g9a-fallback-') as t, ThreadPoolExecutor(6) as pool:
        t = Path(t); (_, real), *bad = pool.map(run, [(t / 'real', 'real', None)] + [(t / f'm{i}', n, (f, a, b)) for i, (n, f, a, b) in enumerate(MUTS)])
        for n, rc, o in real: need(not rc, f'{n}: {o[-900:]}'); print(f'PASS {n}: {o}')
        for n, res in bad: need(any(rc for _, rc, _ in res), f'planted bug not caught: {n}')
        print(f'PASS check-g9a-fallback: {len(CASES)} runs, five cases, all end with Turnip; planted bugs {len(MUTS)}/{len(MUTS)} caught')
