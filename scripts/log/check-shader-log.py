#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9a (PLAN-gpu-G9.md 15): the log of shaders compiled on the phone. PC only, no image, no phone.
 ring     the driver's test_shader_log.cpp on the real header (one thread, and six writers against the reader under the thread sanitizer), and planted bugs
 board    AmethystGpuShaderLog.h: switch, rows, the minute, a storm; and planted bugs
 sources  the call takes no lock and comes before everything that does; bit 40; without the switch nothing answers
usage: check-shader-log.py [--driver FOLDER]"""
import re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent; D = KIT.parents[1] / 'drivers/Adreno740'
if '--driver' in sys.argv: D = Path(sys.argv[sys.argv.index('--driver') + 1])
H = 'NativeAdrenoShaderLog.h'; B = 'AmethystGpuShaderLog.h'
def need(ok, what):
    if not ok: raise SystemExit(f'check-shader-log: {what}')
RING = [('off is ignored', '    if(!__atomic_load_n(&l->on,__ATOMIC_ACQUIRE))return NSL_OFF;\n', ''), ('any size', 'if(!input || size!=sizeof q)', 'if(!input || size<sizeof q)'), ('any kind', 'if(q.kind<NSL_MISS || q.kind>NSL_TEXTURE)return NSL_ARGUMENT;', ''), ('refused counts as compiled', 'const bool refused=q.kind!=NSL_MISS;', 'const bool refused=false;'),
    ('a compiled one can look refused', 'q.status&~NSL_REFUSED', 'q.status'), ('pipeline and texture mixed', 'NSL_REFUSED|q.kind', 'NSL_REFUSED|NSL_PIPELINE'), ('refused is not counted', 'if(refused)__atomic_fetch_add(&l->refused,1u,__ATOMIC_RELAXED);', 'if(refused){}'),
    ('hits make a row', 'if(q.kind==NSL_HITS)return NSL_OK;', ''), ('hits only from hit notes', '__atomic_fetch_add(&l->hits,q.hits,__ATOMIC_RELAXED);\n    if(q.kind==NSL_HITS)', 'if(q.kind==NSL_HITS)__atomic_fetch_add(&l->hits,q.hits,__ATOMIC_RELAXED);\n    if(q.kind==NSL_HITS)'),
    ('the name has no end', 'sizeof r.name-1', 'sizeof r.name'), ('a taken place is written', '(was&1) || ', ''), ('an old row over a new one', 'was>busy || ', ''), ('this second counts already', 'limit=l->ready;', 'limit=head;'),
    ('overwritten rows are not counted', 'l->lost+=head-NSL_ROWS-l->next;', ''), ('rows in work are shown', 'before!=want || __atomic_load_n(&at.stamp,__ATOMIC_RELAXED)!=want', 'before==0'), ('given up rows are not counted', '{++l->lost;continue;}', '{continue;}'),
    ('one place too many', 'l->row[n%NSL_ROWS]', 'l->row[n%(NSL_ROWS+1)]')]
BOARD = [('bit 38', 'AMS_SHADERS)', 'AMS_NATIVE)'), ('32 bits read', 'uint64_t wide = 0;', 'uint32_t wide = 0;'), ('a missing driver is hidden', 'want && !gAslOn ? ', 'false ? '), ('off is ignored', '    if (!gAslOn) return;\n', ''),
    ('never switched on', '    if (gAslOn) native_adreno_shader_log_setup();\n', ''), ('processes mixed', ' && !strncmp(r[i].name, r[first].name, sizeof r[i].name)', ''), ('the line is cut', ' && at < sizeof line - 48', ' && at < sizeof line'), ('six are too many', 'i < first + 6', 'i < first + 60'),
    ('a failed one looks good', 'r[i].status ? snprintf', 'false ? snprintf'), ('a row every minute', '(now.misses != last.misses || now.hits != last.hits || now.lost != last.lost || now.refused != last.refused || t == 600)', 'true'), ('refused looks compiled', 'if (r[i].status & NSL_REFUSED) {asl_refused(t, r[i++]); continue;}', ''),
    ('refused hides in a row', ' && !(r[i].status & NSL_REFUSED) &&', ' &&'), ('a texture looks like a pipeline', 'r.status == (NSL_REFUSED | NSL_PIPELINE)', 'r.status'), ('number and place swapped', 'not known", r.bytes, r.hash); break;\n        case 2', 'not known", r.hash, r.bytes); break;\n        case 2'), ('refused alone gives no minute', ' || now.refused != last.refused', ''), ('the minute is the total', '        last = now;\n', '')]
def variants(text, muts):
    yield 'real', text
    for n, a, b in muts:
        need(text.count(a) == 1, f'{n}: text occurs {text.count(a)} times'); yield n, text.replace(a, b)
def judge(res, muts, what, same=()):
    need(not res[0][1], f'{what}: {res[0][1]}')
    for n, bad in res[1:]: need(bad or n in same, f'{what}: planted bug not caught: {n}')
    print(f'PASS {what}; mutants {len(muts) - len(same)}/{len(muts) - len(same)} caught', flush=True)
def build(d, src, inc, name, san='address,undefined', more=(), exe='t'):
    c = subprocess.run(['clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Wno-unused', '-Werror', f'-fsanitize={san}', *more, *[f'-I{i}' for i in inc], str(src), '-o', exe], cwd=d, capture_output=True, text=True)
    need(not c.returncode, f'{name}: does not compile: {c.stderr[-700:]}')
def go(d, exe, *a):
    try: r = subprocess.run([d / exe, *a], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired: return 'no end after 60 s'
    return (r.stdout + r.stderr)[-300:] or f'exit {r.returncode}' if r.returncode else ''
def ring(x):
    d, name, text = x; (d / 'tests').mkdir(parents=True); (d / H).write_text(text); (d / 'tests/t.cpp').write_text((D / 'tests/test_shader_log.cpp').read_text())
    build(d, d / 'tests/t.cpp', [], name); bad = go(d, 't')
    if not bad and name == 'real': build(d, d / 'tests/t.cpp', [], name, 'thread', exe='th'); bad = go(d, 'th', 'threads')
    return name, bad
def board(x):
    d, name, text = x; d.mkdir(); (d / B).write_text(text); (d / 'm.cpp').write_text((KIT / 'check-shader-log-board.cpp').read_text())
    build(d, d / 'm.cpp', [KIT, D], name); build(d, d / 'm.cpp', [KIT, D], name, more=['-DMISSING'], exe='m')
    for exe, c in (('t', 'off'), ('t', 'on'), ('m', 'missing')):
        bad = go(d, exe, c)
        if bad: return name, c + ': ' + bad
    return name, ''
def sources():
    p = (D / 'NativeAdrenoPublish.cpp').read_text(); x = (KIT / 'AmethystGpuCxProbe.cpp').read_text(); h = re.sub(r'/\*.*?\*/', '', (D / H).read_text(), flags=re.S)
    e = p[p.index('IOReturn AGXDeviceUserClient::externalMethod('):]; e = e[:e.index('\n}\n')]
    at = e.index('if(header[1]==NativeAdrenoMethodShaderNote)')
    need(at < e.index('=run(header[1]') < e.index('noteStatus(') and p.count('NativeAdrenoMethodShaderNote') == 1, 'the call comes before run and noteStatus')
    need('IOLockLock' not in e[:at] and not re.search(r'IOLock|IOMalloc|\bnew\b|IOSleep|while\s*\(', e[at:e.index('tunnel_calls=', at)] + h), 'no lock, no allocation, no waiting on the way of a note')
    need(p.count('nsl_setup(') == 1 and x.count('asl_setup();') == 1 and x.index('asl_setup();') < x.index('context = new NativeAdrenoGpuContext;') and x.count('asl_second(s.seconds);') == 1, 'switched on once, before anything is published; read once a second')
    need('#define AMS_SHADERS (1ull << 40)' in (KIT / 'AmethystSwitches.h').read_text() and 489619716087 + (1 << 40) == 1589131343863, 'bit 40')
    print('PASS sources: before every lock, no allocation, bit 40', flush=True)
if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='shader-log-') as t, ThreadPoolExecutor(6) as pool:
        t = Path(t); sources()
        r = pool.map(ring, [(t / f'r{i}', n, s) for i, (n, s) in enumerate(variants((D / H).read_text(), RING))])
        b = pool.map(board, [(t / f'b{i}', n, s) for i, (n, s) in enumerate(variants((KIT / B).read_text(), BOARD))])
        judge(list(r), RING, 'ring: order, overwritten and given up rows counted, six writers at once, off = refused')
        judge(list(b), BOARD, 'board: rows, minute, storm, bit off = no row')
