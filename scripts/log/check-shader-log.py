#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9a (PLAN-gpu-G9.md 15): the log of shaders compiled on the phone. PC only, no image, no phone.
 ring     the driver's test_shader_log.cpp on the real header (one thread, and six writers against the reader under the thread sanitizer), and planted bugs
 board    AmethystGpuShaderLog.h: switch, rows, the minute, a storm; and planted bugs
 pictures AmethystGpuPicture.h (g9a-nm-fix-2 to -6, bits 43 to 48): every switch alone and together, rows, numbers, verdict; and planted bugs
 sources  the call takes no lock and comes before everything that does; bit 40; without the switch nothing answers
usage: check-shader-log.py [--driver FOLDER]"""
import re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent; D = KIT.parents[1] / 'drivers/Adreno740'
if '--driver' in sys.argv: D = Path(sys.argv[sys.argv.index('--driver') + 1])
H = 'NativeAdrenoShaderLog.h'; B = 'AmethystGpuShaderLog.h'; P = 'AmethystGpuPicture.h'
def need(ok, what):
    if not ok: raise SystemExit(f'check-shader-log: {what}')
RING = [('off is ignored', '    if(!(told?pictures:on))return NSL_OFF;\n', ''), ('any size', 'if(!input || size!=sizeof q)', 'if(!input || size<sizeof q)'), ('a question is always yes', 'q.hash<32 && (pictures>>q.hash&1)', 'q.hash<32'), ('a question without end', 'q.hash<32 && ', ''), ('a video row without its switch', 'if(!(told?pictures:on))', 'if(!on)'),
    ('shader rows with the video switch', 'if(!(told?pictures:on))return NSL_OFF;', 'if(told && !pictures)return NSL_OFF;'), ('a video row counts hits', 'if(!told)__atomic', '__atomic'), ('a video row counts as refused', 'if(refused && !told)', 'if(refused)'),
    ('a video row counts as a shader', 'else if(!told) {', 'else {'), ('a video row looks like a shader', 'told?NSL_PICTURE|', 'told?0u|'), ('the video mark is overwritten', '(q.status&0xffffffu)', 'q.status'), ('any kind', 'if(!told && (q.kind<NSL_MISS || q.kind>NSL_TEXTURE))return NSL_ARGUMENT;\n', ''), ('refused counts as compiled', 'const bool refused=q.kind!=NSL_MISS;', 'const bool refused=false;'),
    ('a compiled one can look refused', 'q.status&~NSL_REFUSED', 'q.status'), ('pipeline and texture mixed', 'NSL_REFUSED|q.kind', 'NSL_REFUSED|NSL_PIPELINE'), ('refused is not counted', 'if(refused && !told)__atomic_fetch_add(&l->refused,1u,__ATOMIC_RELAXED);', 'if(refused && !told){}'),
    ('hits make a row', 'if(q.kind==NSL_HITS)return NSL_OK;', ''), ('hits only from hit notes', '__atomic_fetch_add(&l->hits,q.hits,__ATOMIC_RELAXED);\n    if(q.kind==NSL_HITS)', 'if(q.kind==NSL_HITS)__atomic_fetch_add(&l->hits,q.hits,__ATOMIC_RELAXED);\n    if(q.kind==NSL_HITS)'),
    ('the name has no end', 'sizeof r.name-1', 'sizeof r.name'), ('a taken place is written', '(was&1) || ', ''), ('an old row over a new one', 'was>busy || ', ''), ('this second counts already', 'limit=l->ready;', 'limit=head;'),
    ('overwritten rows are not counted', 'l->lost+=head-NSL_ROWS-l->next;', ''), ('rows in work are shown', 'before!=want || __atomic_load_n(&at.stamp,__ATOMIC_RELAXED)!=want', 'before==0'), ('given up rows are not counted', '{++l->lost;continue;}', '{continue;}'),
    ('another thread\'s time', ' || whose!=thread', ''), ('a time half written', '!before || (before&1) ||', '!before ||'), ('a time before the start', ' || now_us<end', ''), ('the hand-over counts as the job', 'now_us-end>0xffffffffu?0xffffffffu:uint32_t(now_us-end)', 'now_us-begin>0xffffffffu?0xffffffffu:uint32_t(now_us-begin)'), ('a time for a copy that failed', ' || (q.hash&0xffu))return', ')return'), ('a time for any row', '(q.status&0xffu)!=NSL_CONVERTED', 'false'), ('a time without its number', '(q.status&0xffff00u)|NSL_CONVERT_TIME', 'NSL_CONVERT_TIME'),
    ('one place too many', 'l->row[n%NSL_ROWS]', 'l->row[n%(NSL_ROWS+1)]')]
BOARD = [('bit 38', 'AMS_SHADERS)', 'AMS_NATIVE)'), ('32 bits read', 'uint64_t wide = 0;', 'uint32_t wide = 0;'), ('a missing driver is hidden', 'want && !gAslOn ? ', 'false ? '), ('off is ignored', '    if (gAslOn && !(t % 60u) && (', '    if (!(t % 60u) && ('), ('the video switch alone does nothing', 'if (!gAslOn && !gAgpOn) {', 'if (!gAslOn) {'), ('a video row in a shader row', ' && !nsl_picture(r[i]) && at', ' && at'), ('video rows look like shaders', 'if (nsl_picture(r[i])) {agp_row(t, r[i++]); continue;}', ''),
    ('never switched on', '    if (gAslOn) native_adreno_shader_log_setup();\n', ''), ('processes mixed', ' && !strncmp(r[i].name, r[first].name, sizeof r[i].name)', ''), ('the line is cut', ' && at < sizeof line - 48', ' && at < sizeof line'), ('six are too many', 'i < first + 6', 'i < first + 60'),
    ('a failed one looks good', 'r[i].status ? snprintf', 'false ? snprintf'), ('a row every minute', '(now.misses != last.misses || now.hits != last.hits || now.lost != last.lost || now.refused != last.refused || t == 600)', 'true'), ('refused looks compiled', 'if (r[i].status & NSL_REFUSED) {asl_refused(t, r[i++]); continue;}', ''),
    ('refused hides in a row', ' && !(r[i].status & NSL_REFUSED) &&', ' &&'), ('a texture looks like a pipeline', 'r.status == (NSL_REFUSED | NSL_PIPELINE)', 'r.status'), ('number and place swapped', 'not known", r.bytes, r.hash); break;\n        case 2', 'not known", r.hash, r.bytes); break;\n        case 2'), ('refused alone gives no minute', ' || now.refused != last.refused', ''), ('the minute is the total', '        last = now;\n', '')]
PICTURE = [('bit 42', '(wide >> AMS_PICTURE_SHIFT)', '(wide >> 42)'), ('an eighth bit', '& 63u : 0u', '& 255u : 0u'), ('D is not heard', '& 63u : 0u', '& 31u : 0u'), ('D without a copy is fine', 'gAgp.made && !gAgp.unmade ? 1', 'true ? 1'), ('D with a failed copy is fine', 'gAgp.made && !gAgp.unmade ? 1', 'gAgp.made ? 1'), ('a failed RGB copy counts', 'if (how) ++gAgp.unmade; else', 'if (false) ++gAgp.unmade; else'), ('the matrix is the result', 'm = r.hash >> 8 & 255u', 'm = r.hash & 255u'), ('a missing number is shown', 'if (r.hash >> 17 & 1u)', 'if (true)'), ('now and most swapped', 'r.bytes & 0xfffu, r.bytes >> 12 & 0xfffu', 'r.bytes >> 12 & 0xfffu, r.bytes & 0xfffu'), ('an unknown time looks real', 'if (r.bytes) snprintf', 'if (true) snprintf'), ('job and hand-over swapped', 'hand-over itself %u us", r.us, r.hash', 'hand-over itself %u us", r.hash, r.us'), ('the range backwards', 'r.hash >> 16 & 1u ? "0 to 255"', '!(r.hash >> 16 & 1u) ? "0 to 255"'), ('32 bits read', '(wide >> AMS', '((wide & 0xffffffffu) >> AMS'), ('A and B together', 'gAgpWant &= ~AGP_FRESH;', 'gAgpWant |= 0u;'), ('the driver is not told', '    if (gAgpOn) native_adreno_picture_setup(gAgpOn);\n', ''),
    ('a missing driver is hidden', 'gAgpWant && !gAgpOn ? ', 'false ? '), ('a missing driver has no verdict', 'if (!gAgpWant || t', 'if (!gAgpOn || t'), ('no rounding', ' + (1u << 23)', ''), ('numbers doubled', '(e - 1u)', 'e'), ('a zero is not zero', 'if (!e) return 0;', 'if (!e) return 1;'), ('the sign is lost', 'return h & 0x8000u ? -v : v;', 'return v;'),
    ('infinite looks real', 'if (e == 31u)', 'if (false)'), ('everything is BT.709', 'static_cast<uint32_t>(v[i]) - static_cast<uint32_t>(k.v[i]) + 12u <= 24u', 'v[i] != 123456789'), ('only too much counts', ' + 12u <= 24u', ' <= 24u'), ('only the first eight', 'i < 9; ++i) same', 'i < 8; ++i) same'), ('BT.601 is called BT.709', '{"BT.601, 0 to 255"', '{"BT.709, 0 to 255"'),
    ('high and low swapped', 'static_cast<unsigned long long>(r.us) << 32 | r.hash', 'static_cast<unsigned long long>(r.hash) << 32 | r.us'), ('halves swapped', 'i % 2 * 16', '16 - i % 2 * 16'), ('first and last six swapped', 'memcpy(v + 6, v, 6 * sizeof v[0]); memcpy(v, gAgp.first', 'memcpy(v + 6, gAgp.first'), ('halves of two draws', 'gAgp.number == n && ', ''),
    ('halves of two processes', ' && !strncmp(gAgp.name, r.name, sizeof gAgp.name)', ''), ('a missing attribute is a number', '(r.bytes & 255u) == 1', 'true'), ('the format backwards', '24 - 8 * i', '8 * i'), ('plane and planes swapped', 'r.us >> 16 & 255u, planes, format', 'planes, r.us >> 16 & 255u, format'), ('format 500 is no video', 'format >= 500', 'format > 500'), ('format 549 is no video', 'format <= 549', 'format < 549'), ('format 550 is video', 'format <= 549', 'format <= 550'), ('a large picture counts as video', 'else if (video) ++', 'else if (true) ++'),
    ('width and height swapped', 'r.hash & 0xffffu, r.hash >> 16, r.us == 1', 'r.hash >> 16, r.hash & 0xffffu, r.us == 1'), ('the ranges swapped', 'r.us == 1 ? "16 to 235" : r.us == 2', 'r.us == 2 ? "16 to 235" : r.us == 1'), ('an unsaid range is called full', ': "not said"', ': "0 to 255"'), ('one texture is not counted', 'if (single) ++gAgp.single; else', 'if (single) ; else'), ('the route is off by one', 'route[way]', 'route[way ? way - 1 : 0]'),
    ('a failed copy counts', 'if (at) ++gAgp.copies; else', 'if (true) ++gAgp.copies; else'), ('a failed shader counts', 'if (r.us) ++gAgp.unbuilt; else', 'if (false) ++gAgp.unbuilt; else'), ('C without a shader is fine', 'gAgp.built && !gAgp.unbuilt ? 1', 'true ? 1'), ('B without a copy is fine', 'AGP_FRESH) return gAgp.copies && !gAgp.failed', 'AGP_FRESH) return true'),
    ('A without a copy is fine', 'AGP_ALIGN) return gAgp.copies && !gAgp.failed', 'AGP_ALIGN) return true'), ('nothing seen is fine', 'return gAgp.draws ? 1 : -893;', 'return 1;'), ('a verdict every second', '|| t != AGP_VERDICT_S', '|| t < AGP_VERDICT_S')]
def variants(text, muts):
    yield 'real', text
    for n, a, b in muts:
        need(text.count(a) == 1, f'{n}: text occurs {text.count(a)} times'); yield n, text.replace(a, b)
def judge(res, muts, what, same=()):
    need(not res[0][1], f'{what}: {res[0][1]}')
    miss=[n for n, bad in res[1:] if not (bad or n in same)]; need(not miss, f'{what}: planted bugs not caught: {miss}')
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
    d, name, text, pic = x; d.mkdir(); (d / B).write_text(text); (d / P).write_text(pic); (d / 'm.cpp').write_text((KIT / 'check-shader-log-board.cpp').read_text())
    build(d, d / 'm.cpp', [KIT, D], name); build(d, d / 'm.cpp', [KIT, D], name, more=['-DMISSING'], exe='m')
    for exe, *c in (('t', 'off'), ('t', 'on'), ('m', 'missing'), ('m', 'picmissing'), *(('t', 'pictures', str(k), a) for k in (0, 1, 3, 5, 7, 9, 25, 33) for a in '01')):
        bad = go(d, exe, *c)
        if bad: return name, ' '.join(c) + ': ' + bad
    return name, ''
def sources():
    p = (D / 'NativeAdrenoPublish.cpp').read_text(); x = (KIT / 'AmethystGpuCxProbe.cpp').read_text(); h = re.sub(r'/\*.*?\*/', '', (D / H).read_text(), flags=re.S)
    e = p[p.index('IOReturn AGXDeviceUserClient::externalMethod('):]; e = e[:e.index('\n}\n')]
    at = e.index('if(header[1]==NativeAdrenoMethodShaderNote)')
    need(at < e.index('=run(header[1]') < e.index('noteStatus(') and p.count('NativeAdrenoMethodShaderNote') == 1, 'the call comes before run and noteStatus')
    need('IOLockLock' not in e[:at] and not re.search(r'IOLock|IOMalloc|\bnew\b|IOSleep|while\s*\(', e[at:e.index('tunnel_calls=', at)] + h), 'no lock, no allocation, no waiting on the way of a note')
    need(p.count('nsl_setup(') == 1 and x.count('asl_setup();') == 1 and x.index('asl_setup();') < x.index('context = new NativeAdrenoGpuContext;') and x.count('asl_second(s.seconds);') == 1, 'switched on once, before anything is published; read once a second')
    need('#define AMS_SHADERS (1ull << 40)' in (KIT / 'AmethystSwitches.h').read_text() and 489619716087 + (1 << 40) == 1589131343863, 'bit 40')
    need('#define AMS_PICTURE_SHIFT 43 ' in (KIT / 'AmethystSwitches.h').read_text() and p.count('native_adreno_picture_setup(') == 1, 'bits 43 to 48')
    print('PASS sources: before every lock, no allocation, bit 40', flush=True)
if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='shader-log-') as t, ThreadPoolExecutor(6) as pool:
        t = Path(t); sources()
        r = pool.map(ring, [(t / f'r{i}', n, s) for i, (n, s) in enumerate(variants((D / H).read_text(), RING))])
        b = pool.map(board, [(t / f'b{i}', n, s, (KIT / P).read_text()) for i, (n, s) in enumerate(variants((KIT / B).read_text(), BOARD))])
        p = pool.map(board, [(t / f'p{i}', n, (KIT / B).read_text(), s) for i, (n, s) in enumerate(variants((KIT / P).read_text(), PICTURE))])
        judge(list(r), RING, 'ring: order, overwritten and given up rows counted, six writers at once, off = refused')
        judge(list(b), BOARD, 'board: rows, minute, storm, bit off = no row')
        judge(list(p), PICTURE, 'pictures: bits 43 to 48, each switch alone, numbers of a draw never mixed, verdict -893 to -896 and -898')
