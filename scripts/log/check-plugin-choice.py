#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9a (PLAN-gpu-G9.md 12.6): NativeMetal for backboardd and SpringBoard, and the way back to Turnip inside the boot. PC only, no image, no phone.
 rules    the driver's test_plugin_choice.cpp on the real header, and planted bugs: each must be caught
 board    AmethystGpuPlugin.h: switch, rows, who is ended; and planted bugs
 sources  where the driver, the accelerator and the board use it; without bit 38 nothing answers
usage: check-plugin-choice.py [--driver FOLDER]"""
import re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent; D = KIT.parents[1] / 'drivers/Adreno740'
if '--driver' in sys.argv: D = Path(sys.argv[sys.argv.index('--driver') + 1])
H = 'NativeAdrenoPluginChoice.h'; B = 'AmethystGpuPlugin.h'
def need(ok, what):
    if not ok: raise SystemExit(f'check-plugin-choice: {what}')
RULES = [('on is ignored for the name', 'if(!c->on || i<0 || pid<=0)return false;', 'if(i<0 || pid<=0)return false;'), ('on is ignored for the open', '    if(!c->on)return true;\n', ''),
    ('everybody gets the GPU', 'if(c->trip)return true;', 'return true;'), ('nobody after the way back', 'if(c->trip)return true;', ''),
    ('name part is enough', '!strcmp(name,kNpcNames[i])', '!strncmp(name,kNpcNames[i],9)'), ('NativeMetal again after the way back', 'p.native=!c->trip;', 'p.native=true;'),
    ('name and class of two plugins', 'if(p.pid==pid)return p.native;', 'if(p.pid==pid)return p.native && !c->trip;'), ('one exit is enough', 'starts>=3', 'starts>=2'),
    ('exits any time apart', ' && now<=before+NPC_EXIT_MS', ''), ('a second connection restarts the clock', 'p.pid==pid && !p.opened', 'p.pid==pid'),
    ('frames of before count', 'p.frames=frames;', 'p.frames=0;'), ('still screen counts as no frame', 'frames==d.frames && ', ''), ('one more second', 'now>=d.opened_ms+NPC_FRAME_MS', 'now>d.opened_ms+NPC_FRAME_MS'),
    ('never opened is not seen', 'npc_trip(c,NPC_NO_OPEN,now);', '{}'), ('SpringBoard is the display', 'd=c->p[0];', 'd=c->p[1];'), ('old faults count', 'c->faults=faults;', ''), ('old hangs count', 'c->faults=faults;c->hangs=hangs;', 'c->faults=faults;'), ('one stuck job counts again and again', '!c->stuck || hang_fence!=c->stuck_fence', 'true'), ('the 30 s of g9a', 'NPC_FRAME_MS=90000', 'NPC_FRAME_MS=30000'), ('times are subtracted', 'now>=d.opened_ms+NPC_FRAME_MS', 'now-d.opened_ms>=NPC_FRAME_MS'),
    ('two hangs', 'NPC_HANGS=3', 'NPC_HANGS=2'), ('a fault is ignored', 'faults>c->faults || ', ''), ('the reason changes', 'if(!c->trip) {c->trip=why;c->trip_ms=now;}', '{c->trip=why;c->trip_ms=now;}'),
    ('ended before the record', ' || now-c->trip_ms<NPC_GRACE_MS', ''), ('ended again and again', 'c->p[i].native=false;', ''), ('a Turnip process is ended', 'if(c->p[i].native) {', '{')]
BOARD = [('bit 37', 'AMS_NATIVE)', 'AMS_FAULT)'), ('32 bits read', 'uint64_t wide = 0;', 'uint32_t wide = 0;'), ('a missing driver is hidden', 'want && !gAgnOn ? ', 'false ? '), ('off is ignored', '    if (!gAgnOn) return;\n', ''),
    ('reason every second', 'if (why && !last.trip) IOLog(', 'if (why) IOLog('), ('another process is ended', 'if (same) proc_signal', 'proc_signal'), ('nobody is ended', 'if (same) proc_signal(pid[i], 9);', ''),
    ('verdict always good', 't, why ? why : 1,', 't, 1,'), ('verdict again and again', 'said = true; ', ''), ('the ended process draws', ' && !ended', ''), ('ended is never seen', 'd.asked_ms < gAgnSeen.trip_ms', 'false'), ('open is enough for the screen', ' && native_gop_gpu_last_done > d.frames', ''), ('no step row', 'agn_steps_row(t, why);', '(void)0;'), ('the self-test counts as a job', 's.base = before;', 's.base = {};'), ('first frame every second', 's.first = true;', ''), ('late frames are not seen', 'AGN_CLASS, &native_gop_gpu_last_done', 'AGN_CLASS, &native_gop_gpu_offers'),
    ('a frame without a connection', 'd.opened && !ended', '!ended'), ('the reason is not shown', 'd.frames, gAgnSeen.trip)', 'd.frames, 0)'), ('driver shown when off', '    if (!gAgnOn) return false;\n', ''), ('hangs not passed on', 'native_adreno_plugin_tick(faults, h[6],', 'native_adreno_plugin_tick(faults, h[5],')]
CASES = ('off', 'missing', 'good', 'noframe', 'reused', 'fault', 'hangs', 'steps')
def variants(text, muts):
    yield 'real', text
    for n, a, b in muts:
        need(text.count(a) == 1, f'{n}: text occurs {text.count(a)} times'); yield n, text.replace(a, b)
def judge(res, muts, what):
    need(not res[0][1], f'{what}: {res[0][1]}')
    for n, bad in res[1:]: need(bad, f'{what}: planted bug not caught: {n}')
    print(f'PASS {what}; mutants {len(muts)}/{len(muts)} caught', flush=True)
def build(d, src, inc, name):
    c = subprocess.run(['clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Wno-unused', '-Wno-unused-parameter', '-Werror', '-fsanitize=address,undefined', *[f'-I{i}' for i in inc], str(src), '-o', 't'], cwd=d, capture_output=True, text=True)
    need(not c.returncode, f'{name}: does not compile: {c.stderr[-700:]}')
def rule(x):
    d, name, text = x; (d / 'tests').mkdir(parents=True); (d / H).write_text(text); (d / 'tests/t.cpp').write_text((D / 'tests/test_plugin_choice.cpp').read_text())
    build(d, d / 'tests/t.cpp', [], name); r = subprocess.run([d / 't'], capture_output=True, text=True, timeout=30); return name, (r.stdout + r.stderr)[-300:] if r.returncode else ''
def board(x):
    d, name, text = x; d.mkdir(); (d / B).write_text(text); (d / 'm.cpp').write_text((KIT / 'check-plugin-board.cpp').read_text())
    build(d, d / 'm.cpp', [KIT, D], name)
    for c in CASES:
        r = subprocess.run([d / 't', c], capture_output=True, text=True, timeout=30)
        if r.returncode: return name, c + ': ' + (r.stdout + r.stderr)[-300:]
    return name, ''
def sources():
    p = (D / 'NativeAdrenoPublish.cpp').read_text(); a = (KIT / 'AmethystGpuAccelerator.cpp').read_text(); x = (KIT / 'AmethystGpuCxProbe.cpp').read_text(); code = lambda t: re.sub(r'\s+', ' ', t)
    need(a.count('OWN_ANSWER(key ? key->getCStringNoCopy() : nullptr)\n    return IORegistryEntry::copyProperty(key);') == 2 and a.count('OWN_ANSWER(key)\n    return IORegistryEntry::copyProperty(key);') == 1, 'all three property reads')
    o = p[p.index('extern "C" IOReturn native_adreno_new_user_client('):]
    need(o.index('type!=NativeAdrenoPluginOpenType') < o.index('!kernel && !native_adreno_plugin_open(opener)') < o.index('setProperty("NativeSandboxGrant"') < o.index('connection->mount(kernel)'), 'refused before the grant and before an address space exists; the kernel is never refused')
    need('if(!native)return nullptr;' in p and 'gPluginText[which]->retain();' in p, 'the answer is retained, no answer = the property')
    s = p[p.index('static NativeAdrenoPluginChoice gPlugin;'):p.index('/* Why the latest mount')]
    need('g.lock' not in s and s.count('IOLockLock(lock);') == s.count('IOLockUnlock(lock);') == 3, 'its own lock, given back')
    need(x.index('agn_setup();') < x.index('context = new NativeAdrenoGpuContext;'), 'switched on before anything is published')
    need(code(x).count('++s.seconds; #ifdef AMETHYST_HAVE_NPC agn_second(s.seconds, l.faults);') == 1, 'once a second, also after the service closed')
    need('#define AMS_NATIVE (1ull << 38)' in (KIT / 'AmethystSwitches.h').read_text() and 223331743735 + (1 << 38) == 498209650679 and len(str(498209650679)) == 12, 'bit 38, the command line does not grow')
    codes = (KIT.parents[1] / 'ERROR-CODES.md').read_text()
    for c in re.findall(r'NPC_\w+=(-\d+)', (D / H).read_text()): need(f'| {c} |' in codes, f'{c} is not registered')
    print('PASS sources: all reads, one gate before the grant, own lock, bit 38, codes registered', flush=True)
if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='plugin-choice-') as t, ThreadPoolExecutor(6) as pool:
        t = Path(t); sources()
        r = pool.map(rule, [(t / f'r{i}', n, s) for i, (n, s) in enumerate(variants((D / H).read_text(), RULES))])
        b = pool.map(board, [(t / f'b{i}', n, s) for i, (n, s) in enumerate(variants((KIT / B).read_text(), BOARD))])
        judge(list(r), RULES, 'rules: list, first frame, exits, faults, hangs, once Turnip always Turnip')
        judge(list(b), BOARD, 'board: rows, verdict, only the right process is ended, bit off = no row and nobody ended')
