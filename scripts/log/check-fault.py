#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""gr2f-log (PLAN-min-boots.md 24): the fault path. driver: tests/test_fault.cpp over the real driver sources. slot: the board's own functions, the fault's
own blocks and the reader, stopped after every step. publish: the driver's lock is waited for only so long. screen: -804 before the presenter's codes.
sources: what cannot run here. All with mutants."""
import importlib.util, os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('b1', KIT / 'check-boot1.py'); b1 = importlib.util.module_from_spec(spec); spec.loader.exec_module(b1)
need, REPO, ADRENO, NMD = b1.need, b1.REPO, b1.ADRENO, b1.NMD
F, S, V = 'NativeAdrenoFault.h', 'NativeAdrenoSubmit.cpp', 'NativeAdrenoVm.cpp'
MUT = [(F, 'if(!half)return 1;', 'if(!high)return 1;'), (F, 'const uint32_t half=high&0x1ffffu;', 'const uint32_t half=high&0xffffffffu;'), (F, 'if(!(w[k]&(3u<<17)))', ''), (F, 'if(p.id==0x43)', 'if(p.id==0x42)'),
       (F, 'if(p.id==0x3f && p.count>=3)', 'if(0)'), (F, 'if(seen)continue;', ''), (F, 'i<to && i+1<n', 'i<to && i+2<n'), (F, 'l->history?l->last.iova:0', '0'), (F, 'r->low=low-back;', 'r->low=low;'),
       (F, '(o->job?0u:2u)', '0u'), (F, '(o->regs.bad?1u:0u)', '0u'), (F, 'o->segs_lost || o->unread?4u:0u', 'o->segs_lost?4u:0u'), (F, 'o->buffers_late || o->buffers_unread?8u', 'o->buffers_unread?8u'),
       (S, 'l.at=far+((uint64_t)i<<32);', 'l.at=far;'), (S, '{job=j;o->same_table=1;}', '{o->same_table=1;}'), (S, 'if(!job)job=j;', 'job=j;'), (S, 'if(e.vm==own)continue;', ''), (S, 'kept?kept-4:0', 'kept'),
       (S, 'end?have:have-4', 'have'), (S, '{memmove(piece,piece+have-8,32);kept=8;}', '{}'), (S, 'if(bytes>NAF_SMALL)', 'if(0)'), (S, '>NAF_SCAN_US)', '>NAF_SCAN_US*100)'), (S, 'if(bad)++o->buffers_unread;', 'if(0);'),
       (S, 'g.unread=1;++o->unread;continue;', 'g.unread=1;continue;'), (S, 'naf_follow(o,s);', ''), (V, 'out[k]=static_cast<const volatile uint32_t *>(m.mapping())[offset/4+k];\n        return true;', 'out[k]=static_cast<const volatile uint32_t *>(m.mapping())[k];\n        return true;')]
MUT += [(F, 'if(o->regs.far_hi || !far)return;', 'if(!far)return;'), (F, '&& !next && far-w[k]<best', '&& far-w[k]<best'), (F, 'far-w[k]<best)', '1)'), (F, 'if(!next)++out[1];', '++out[1];'), (F, 'k+i-back<g->n?', '1?'), (F, '(o->gone?16u:0u)', '0u'),
        (S, '{o->gone=1;return true;}', '{return true;}'), (S, ' || job->vm!=o->vm', '')]
EQUAL = {'end?have:have-4'}   # looks at the 4 words twice: the list of hits drops the second
def driver(tmp):
    objs = b1.driver_objs(tmp); ok, out = b1.driver_run(tmp, 'fault', 'test_fault', objs); need(ok, 'fault: ' + str(out))
    muts = [m for m in MUT if m[1] not in EQUAL]
    with ThreadPoolExecutor(6) as p: res = list(p.map(lambda x: b1.driver_run(tmp, f'fm{x[0]}', 'test_fault', objs, edit=x[1]), enumerate(muts)))
    for m, r in zip(muts, res): need(r[0] is not None, f'fault mutant does not compile: {m[1][:50]}: {r[1]}')
    alive = [m[1][:60] for m, r in zip(muts, res) if r[0]]; need(not alive, 'fault mutants survived: ' + '; '.join(alive))
    return out + f'; mutants {len(muts)}/{len(muts)} caught'
def words(tmp):
    """The board side compiled once: the real functions, cut out."""
    q = tmp / 'slot'; q.mkdir(exist_ok=True)
    boot, probe = (KIT / 'BootLog.c').read_text(), (KIT / 'AmethystGpuCxProbe.cpp').read_text()
    a = boot.index('int amethyst_boot_log_fault(uint32_t step, const void *data, uint32_t bytes);'); b = boot.index('\n}\n', a) + 3
    inc = '#include "BootLogFault.h"\nextern "C" {\n' + boot[a:b].replace('!&native_ufs_log_try_write || ', '') + '}\n'
    a = probe.index('// gr2f-log (bit 37): once, at a GPU memory fault'); b = probe.index('#else\nbool g2FaultSeen(unsigned) {return false;}', a)
    c = probe.index('void g2FaultRows(unsigned t) {'); d = probe.index('\n}\n', c) + 3
    return q, inc, probe[a:b] + probe[c:d]
def build(q, name, boot, probe, edit=None):
    w = q / name; w.mkdir()
    for h in ('BootLogFault.h', 'AmethystGpuFault.h', 'check-fault-slot.cpp'):   # the harness too: a quoted include looks beside it first
        (w / h).write_text((KIT / h).read_text())
    (w / 'slot-bootlog.inc').write_text(boot); (w / 'slot-probe.inc').write_text(probe)
    if edit:
        f, a, b = edit; x = (w / f).read_text(); need(x.count(a) == 1, f'slot mutant text occurs {x.count(a)} times: {a}'); (w / f).write_text(x.replace(a, b))
    p = subprocess.run(['c++', '-std=c++17', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-Wall', '-Wextra', '-Wno-unused-function', '-include', 'cstring', '-include', 'cstdint', '-I', w, '-I', KIT, '-I', ADRENO, w / 'check-fault-slot.cpp', '-o', w / 'run'], capture_output=True, text=True)
    return (w / 'run' if not p.returncode else None), p.stderr[-1500:]
def reader():
    s = importlib.util.spec_from_file_location('rd', KIT / 'sheng/read-sheng-log.py'); m = importlib.util.module_from_spec(s); s.loader.exec_module(m); return m
BOOT = 0x1122334455667788
def window(old=False):
    """8192 blocks: a log header, and in the fault's place either nothing or a whole record of an older boot."""
    import struct, zlib
    b = bytearray(8192 * 4096); b[:8] = b'SHLOG001'; struct.pack_into('<IIQ', b, 8, 4, 0, BOOT)
    struct.pack_into('<8I', b, 32, 8192, 1, 1024, 0, 1025, 16, 447, 0)
    if old:
        for n in range(15):
            k = bytearray(4096); struct.pack_into('<8sIIQQII', k, 0, b'AMFAULT1', 1, n, 0x99, 5, 4032, 0); k[64:] = b'\xee' * 4032; struct.pack_into('<I', k, 36, zlib.crc32(k)); b[(8177 + n) * 4096:(8178 + n) * 4096] = k
    return bytes(b)
def slot_run(exe, d, name, how, n, start):
    f = d / f'{name}.bin'; f.write_bytes(start); p = subprocess.run([exe, f, how, str(n)], capture_output=True, text=True, timeout=60)
    img = f.read_bytes(); f.unlink()   # 32 MiB each: about 2.8 GB together when they stay until the end
    return p.returncode, p.stdout + p.stderr[-600:], img
def slot_all(exe, d, rd, full_cut=True):
    """Everything the slot promises; the first broken promise as text, '' = none."""
    d.mkdir(); start = window(True); rc, out, img = slot_run(exe, d, 'full', 'none', 0, start)
    if rc: return 'full run: ' + out[-300:]
    want, _, notes = rd.fault_steps(img, BOOT)
    if sorted(want) != list(range(15)) or notes: return f'full run: steps {sorted(want)} {notes}'
    if img[:8177 * 4096] != start[:8177 * 4096]: return 'something outside the 15 blocks was written'
    w = want[0]
    if w[:14] != (77, 0, 0x80000402, 0x0f44e180, 0, 0x00150002, 3, 0x1000, 9, 0, 5, 0x81, 0x0f44e180, 0): return f'raw registers {w}'
    if 'SEEN 1 reads 13 writes 1 screen 1' not in out: return 'the first record is not on storage before anything else'
    if not re.search(r'PART 0 after 1 writes.*PART 1 after 2 writes.*PART 2 after 13 writes.*BEFORE after 15 writes\nSELECTORS', out, re.S): return 'a step began before the one before was saved'
    if [want[n][0] for n in range(4, 13)] != [1007 * i for i in range(9)] or want[12][-1] != 0xc0000000 + 9 * 1007 - 1: return 'the words of the job'
    text = rd.fault_text(want, [])
    for t in ('FAR high 00000000 low 0f44e180 (read again: high 00000000 low 0f44e180)', 'fence 664 of backboardd (pid 60)', '10f44e180: LIVE buffer 10f440000 + 10000 handle 42', 'ZERO UPPER HALF: 30 times',
              '10f100008 state group 1, upper half 000a0000', '>0f440080 000a0000', 'part 1: state group of part 0, 10f100000, 1000 words, kept 1000 from 11000', 'other buffers searched 300', '1024 KiB', 'verdict 1, missing 0, driver 0'):
        if t not in text: return f'the reader does not say: {t}'
    for t in ('READ at 000000000f44e180 by BR_SP', 'first record in its own block: 0 ', 'steps in their own blocks: all (0)', 'native_adreno_stall_fault 0 0', 'verdict 1\n', 'LIVE buffer 10f440000', 'CAPTURE ROWS', 'screen 1'):
        if t not in out: return f'the log does not say: {t}'
    for how in ('cut', 'torn'):
        for n in range(1, 16):   # a stop after (or in the middle of) every single write
            rc, out, img = slot_run(exe, d, how, how, n, start); done = n if how == 'cut' else n - 1; got, _, notes = rd.fault_steps(img, BOOT)
            if rc or got != {k: want[k] for k in range(done)}: return f'{how} {n}: steps {sorted(got)} {out[-200:] if rc else ""}'
            if how == 'torn' and not any(f'block {n - 1}: damaged' in x for x in notes): return f'torn {n}: a half block is not named {notes}'
            if got and (('STOPPED EARLY: last step on storage' in rd.fault_text(got, notes)) != (14 not in got)): return f'{how} {n}: the early end is not said'
    rc, out, img = slot_run(exe, d, 'busy', 'busy', 60, start)
    if rc or len(rd.fault_steps(img, BOOT)[0]) != 15 or 'SLEPT 60 ' not in out: return 'a storage busy for 60 ms loses a step'
    rc, out, img = slot_run(exe, d, 'busy2', 'busy', 250, start)   # longer than one step waits: written with a later step
    if rc or len(rd.fault_steps(img, BOOT)[0]) != 15 or 'first record in its own block: -2' not in out: return 'a block kept in memory is not written later'
    rc, out, img = slot_run(exe, d, 'never', 'always-busy', 0, start)
    if rc or rd.fault_steps(img, BOOT)[0] or 'SLEPT 1500 ' not in out or 'NOT ALL (-2)' not in out or 'verdict 1' not in out: return 'a storage that is never free: ' + out[-200:]
    rc, out, img = slot_run(exe, d, 'fails', 'write-fails', 3, start)
    if rc or sorted(rd.fault_steps(img, BOOT)[0]) != [k for k in range(15) if k != 2] or 'NOT ALL (-3)' not in out: return 'one failed write must cost one step'
    for n in range(3):
        rc, out, img = slot_run(exe, d, f'refuse{n}', 'driver-refuses', n, start); got = rd.fault_steps(img, BOOT)[0]
        if rc or sorted(got) != sorted({0, 14} | ({1} if n else set()) | (set(range(2, 13)) if n > 1 else set())) or got[14][0] != 2**32 - 885 or got[14][2] != 2 or 'verdict -885' not in out or 'CAPTURE ROWS' not in out: return f'driver lock busy at part {n}: {sorted(got)}'
    rc, out, img = slot_run(exe, d, 'noreg', 'no-register', 0x20064, start); got = rd.fault_steps(img, BOOT)[0]
    if rc or got[0][1] != 1 << 2 | 1 << 11 or got[14][:2] != (2**32 - 885, 1) or 'A REGISTER WAS NOT READ' not in out: return 'a register that cannot be read'
    rc, out, img = slot_run(exe, d, 'whole', 'whole', 0, start); got = rd.fault_steps(img, BOOT)[0]
    if rc or got[0][4] != 1 or 'at 000000010f44e180' not in out: return 'a whole address loses its upper half'
    for how, t in (('quiet', 'SEEN 0 reads 1 writes 0 screen 0'), ('switch-off', 'SEEN 0 reads 0 writes 0 screen 0')):   # no fault: one register read; the switch off: none
        rc, out, img = slot_run(exe, d, how, how, 0, start)
        if rc or t not in out or img != start or 'PART' in out: return f'{how}: {out[-200:]}'
    if 'RESEAL -4' not in slot_run(exe, d, 'again', 'none', 0, start)[1]: return 'a saved step can be written over'
    rc, out, img = slot_run(exe, d, 'short', 'short', 0, start); got = rd.fault_steps(img, BOOT)[0]   # a small job: no empty blocks
    if rc or sorted(got) != [0, 1, 2, 3, 4, 5, 13, 14] or len(got[5]) != 1 + 2000 - 1007: return f'a small job: {sorted(got)}'
    rc, out, img = slot_run(exe, d, 'late', 'late', 0, start)
    if rc or len(rd.fault_steps(img, BOOT)[0]) != 15: return 'late'
    rc, out, img = slot_run(exe, d, 'off', 'log-off', 0, start)
    if rc or img != start or 'first record in its own block: -1' not in out: return 'without a log'
    return ''
H, B, A = 'BootLogFault.h', 'slot-bootlog.inc', 'slot-probe.inc'
SLOT_M = [(H, 'h->crc = blf_crc(b, BlfBlock);', ''), (H, 'h->boot_id = boot_id;', ''), (H, 'if (w < 0) return -2;', 'if (w < 0) {a->waiting = 0; return -2;}'), (H, '    else {a->failed |= 1u << s; rc = -3;}', ''), (H, 'try_write(first + s,', 'try_write(first + (s & 7u),'),
    (H, '(a->written | a->waiting) >> step & 1u', 'false'), (B, 'startup_blocks - BlfBlocks;', 'startup_blocks - BlfBlocks - 1;'), (A, 'rc == -2 && i < 100', 'i < 100 && rc == -9'), (A, 'if (!gG2Fault || gG2FaultHave) return;', 'if (!gG2Fault) return;'),
    (A, 'gG2FaultStore[step] = rc;', ''), (A, '    g2FaultFirst(t);\n    return true;', '    return true;'), (A, 'if (rc) bad = rc;', ''), (A, 'r.bad |= 1u << i;', ';'), (A, 's < AGF_S_BUFFERS; ++s', 's < AGF_S_BUFFERS - 1; ++s'),
    (A, 'r.sid &= 0xffffu;', ''), (A, '{AG5F_WIN_SMMU, 0x20064, &r.far_hi}', '{AG5F_WIN_SMMU, 0x20060, &r.far_hi}'), (F2 := 'AmethystGpuFault.h', 'if (from >= o->words) return 0;', 'if (from + AGF_ROOM >= o->words) return 0;'), (F2, 'w[n++] = from; memcpy', 'w[n++] = 0; memcpy')]
def slot(tmp):
    rd = reader(); q, boot, probe = words(tmp); exe, why = build(q, 'real', boot, probe); need(exe, 'slot does not compile: ' + why)
    bad = slot_all(exe, q / 'r', rd); need(not bad, 'slot: ' + bad)
    def one(x):
        exe, why = build(q, f'm{x[0]}', boot, probe, x[1]); need(exe, f'slot mutant does not compile: {x[1][1][:50]}: {why}')
        try: return slot_all(exe, q / f'r{x[0]}', rd)
        except (ValueError, KeyError, IndexError, subprocess.TimeoutExpired) as e: return repr(e)
    with ThreadPoolExecutor(6) as p: res = list(p.map(one, enumerate(SLOT_M)))
    alive = [m[1][:60] for m, r in zip(SLOT_M, res) if not r]; need(not alive, 'slot mutants survived: ' + '; '.join(alive))
    # the real decode(), as the pull calls it: this boot's record, and another boot's
    import contextlib, io
    d = q / 'decode'; d.mkdir(); _, _, img = slot_run(exe, d, 'x', 'none', 0, window())
    for blob, name in ((img, 'fault.txt'), (window(True), 'fault-other-boot.txt'), (window(), None)):
        o = d / str(name); o.mkdir()
        with contextlib.redirect_stdout(io.StringIO()): run = rd.decode(blob, o)
        need(sorted(x.name for x in run.glob('fault*')) == ([name] if name else []), f'decode wrote {sorted(x.name for x in run.glob("fault*"))}, not {name}')
    return f'PASS slot: raw registers on storage first (13 reads, no lock waited for); cut and torn after each of 15 steps, earlier steps stay readable; busy, failing and missing storage; older boot told apart; mutants {len(SLOT_M)}/{len(SLOT_M)} caught'
PUBLISH = r"""
#include <cassert>
static int free_after, taken, ms; struct Lock {} L;
static bool IOLockTryLock(Lock *) {if (ms < free_after) return false; ++taken; return true;}
static void IOLockUnlock(Lock *) {--taken;}
static void IOSleep(unsigned n) {ms += n;}
static size_t copy(char *d, const char *s, size_t n) {return (size_t)snprintf(d, n, "%s", s);}
#define strlcpy copy
struct NativeAdrenoVm {int x;}; static NativeAdrenoVm mine, other;
struct Submit {int calls = 0, part = -1; bool ok = true, dead = false; bool fault(const NafRegs *, NafRecord *o, uint32_t p) {assert(taken == 1); ++calls; part = (int)p; if (!p) {o->vm = &mine; o->others = 1; o->other[0].e.vm = &other;} return ok;}
    bool poisoned() {return dead;} bool capture(NacCapture *c) {assert(taken == 1); c->fence = 7; return ok;} const NativeAdrenoVm *jobVm(uint32_t f) {assert(f == 7); return &mine;}} S;
static struct {bool published = true; Lock *lock = &L; Submit *submit = &S; int *ring = &ms;} g;
struct {const void *vm; uint32_t pid;} gVmNames[2] = {{&mine, 1}, {&mine, 60}}; static uint32_t gVmNamesUsed = 2;
static const char *native_adreno_vm_owner(const void *v) {return v == &mine ? "backboardd" : "MobileSafari";}
#include "publish.inc"
static NafRecord o; static NacCapture c;
int main() {
    NafRegs r = {};
    assert(!native_adreno_fault_part(&r, &o, NAF_WHO, 1000) && ms == 0 && !taken && o.pid == 60 && !strcmp(o.name, "backboardd") && !strcmp(o.other[0].name, "MobileSafari"));
    o.pid = 5; assert(!native_adreno_fault_part(&r, &o, NAF_JOB, 1000) && S.part == NAF_JOB && o.pid == 5 && !taken);
    free_after = 400; assert(!native_adreno_fault_part(&r, &o, NAF_BUFFERS, 1000) && ms == 400 && S.calls == 3);
    free_after = 1 << 30; ms = 0; assert(native_adreno_fault_part(&r, &o, NAF_WHO, 1000) == 2 && ms == 1000 && S.calls == 3 && !taken);
    ms = 0; assert(native_adreno_fault_regs(&c, 1000) == 2 && ms == 1000);
    free_after = 0; assert(!native_adreno_fault_regs(&c, 1000) && c.pid == 60 && !strcmp(c.name, "backboardd") && !taken);
    S.dead = true; assert(native_adreno_fault_regs(&c, 1000) == 1 && !taken); S.dead = false;
    S.ok = false; assert(native_adreno_fault_part(&r, &o, NAF_WHO, 1000) == 1 && !taken);
    g.published = false; assert(native_adreno_fault_part(&r, &o, NAF_WHO, 1000) == 1 && native_adreno_fault_regs(&c, 1000) == 1); g.published = true; g.submit = nullptr; assert(native_adreno_fault_part(&r, &o, NAF_WHO, 1000) == 1);
    puts("PASS publish: the driver's lock is waited for 1 s at most, always given back; names and process ids");
}
"""
PUBLISH_M = [('if(!regs || !out || !g.published || !g.lock || !g.submit || !g.ring)return 1;\n    for(uint32_t i=0;!IOLockTryLock(g.lock);++i) {if(i>=wait_ms)', 'if(!regs || !out || !g.published || !g.lock || !g.submit || !g.ring)return 1;\n    for(uint32_t i=0;!IOLockTryLock(g.lock);++i) {if(i>=wait_ms*9)'), ('ok && part==NAF_WHO', 'ok'), ('!g.submit->poisoned() && ', ''), ('for(uint32_t i=gVmNamesUsed;i-->0;)if(out->vm', 'for(uint32_t i=0;i<gVmNamesUsed;++i)if(out->vm'), ('    IOLockUnlock(g.lock);\n    return ok?0:1;\n}\n/* gr2\'s capture', '    return ok?0:1;\n}\n/* gr2\'s capture')]
SCREEN = r"""
#include <assert.h>
#include <stdio.h>
#include "NativeGOPRow.h"
int main(void) {
    static const int before[] = {0, 1, -802, -803, -810, -812, -816};
    for (unsigned i = 0; i < 7; ++i) {   /* the presenter is off or late, the watcher spoke first: the fault is the cause */
        NgrJudge j = {0}; j.verdict = before[i]; j.at = 5;
        assert(!ngj_fault(&j, 60, 0, 3) && !ngj_fault(&j, 60, 1, 0) && j.verdict == before[i] && j.at == 5);
        assert(ngj_fault(&j, 61, 1, 1) == -804 && j.verdict == -804 && j.at == 61);
        assert(!ngj_fault(&j, 62, 1, 2) && j.at == 61);   /* said once */
        assert(ngr_fault_screen(before[i], 1, 1, 0) == -804 && ngr_fault_screen(before[i], 0, 1, 0) == before[i] && ngr_fault_screen(before[i], 1, 0, 0) == before[i] && ngr_fault_screen(before[i], 1, 1, 1) == before[i]);
    }
    NgrJudge j = {0}; j.verdict = -861; j.stopped = 1; assert(!ngj_fault(&j, 9, 1, 1) && j.verdict == -861);
    puts("PASS screen: -804 before -802, -803, -810, -812 and -816, at once; a stop code of the GPU reset stays; the switch off changes nothing");
}
"""
SCREEN_M = [('if (!on || !faults || j->stopped || j->verdict == -804) return 0;', 'if (!on || !faults || j->verdict == -804) return 0;'), ('if (!on || !faults || j->stopped || j->verdict == -804) return 0;', 'if (!faults || j->stopped || j->verdict == -804) return 0;'), ('if (!on || !faults || j->stopped || j->verdict == -804) return 0;', 'if (!on || !faults || j->stopped) return 0;'), ('on && fault && !stopped ? -804 : verdict', 'on && fault && !stopped && verdict >= 0 ? -804 : verdict')]
def small(tmp, tag, cc, src, texts, inc, mutants):
    def one(name, edit=None):
        d = tmp / f'{tag}-{name}'; d.mkdir()
        for f, x in texts.items(): (d / f).write_text(x.replace(*edit) if edit else x)
        (d / src[0]).write_text(src[1]); p = subprocess.run([*cc, '-g', '-fsanitize=address,undefined', '-w', *[f'-I{i}' for i in (d, *inc)], d / src[0], '-o', d / 't'], capture_output=True, text=True); need(not p.returncode, f'{tag} {name}: {p.stderr[-1500:]}')
        q = subprocess.run([d / 't'], capture_output=True, text=True, timeout=60); return not q.returncode, q.stdout.strip() + q.stderr[-400:]
    ok, out = one('real'); need(ok, f'{tag}: {out}'); whole = ''.join(texts.values())
    for a, _ in mutants: need(whole.count(a) == 1, f'{tag} mutant text occurs {whole.count(a)} times: {a[:60]}')
    with ThreadPoolExecutor(6) as p: res = list(p.map(lambda x: one(f'm{x[0]}', x[1])[0], enumerate(mutants)))
    alive = [m[1][:60] for m, r in zip(mutants, res) if r]; need(not alive, f'{tag} mutants survived: ' + '; '.join(alive)); return out + f'; mutants {len(mutants)}/{len(mutants)} caught'
def publish(tmp):
    t = b1.host((ADRENO / 'NativeAdrenoPublish.cpp').read_text()); a = t.index('extern "C" int native_adreno_fault_part'); b = t.index('/* gr2: the board', a)
    return small(tmp, 'publish', ['c++', '-std=c++17', '-include', 'cstdio', '-include', 'cstring', '-include', 'NativeAdrenoFault.h'], ('t.cpp', PUBLISH), {'publish.inc': t[a:b]}, [ADRENO], PUBLISH_M)
UFS = r"""
#include <cassert>
static bool locked; static int calls;
#include "bridge.inc"
static uint64_t cb(unsigned op, uint64_t, uint64_t, void *) {++calls; static uint64_t t; return op == 4 ? t += 100000 : 0;}   // a device that never answers
int main() {
    alignas(4096) static uint8_t block[4096]; memset(block, 0xaa, 4096);
    ufs_test_reset(cb, 0x100000000ull); assert(ufs_test_log_open(5000, 100)); const int before = calls;
    locked = true; assert(hostWrite4k(0, 5000, 1, block, true, false) == kIOReturnBusy && calls == before);   // nothing sent, nothing copied
    for (unsigned i = 0; i < kDmaBytes; ++i) assert(!memory[i]);
    assert(hostWrite4k(0, 5100, 1, block, true, false) == kIOReturnBadArgument && calls == before);          // outside the window: refused as ever
    locked = false; const IOReturn a = hostWrite4k(0, 5000, 1, block, true, false); assert(a != kIOReturnSuccess && calls > before && !held);   // sent, no answer, lock given back
    assert(memory[kDataOffset] == 0xaa);
    puts("PASS ufs: a busy command lock sends and copies nothing; the window still guards; the lock is given back after a failure");
}
"""
UFS_M = [('else if (!IOLockTryLock (gHost.lock)) return kIOReturnBusy;', 'else IOLockTryLock (gHost.lock);'), ('if (wait) IOLockLock (gHost.lock);\n  else if (!IOLockTryLock (gHost.lock)) return kIOReturnBusy;', 'IOLockLock (gHost.lock);')]
def ufs(tmp):
    d = REPO / 'drivers/ShengUfs'; t = (d / 'tests/RootCommandsBridge.cpp').read_text(); x = (d / 'RootCommands.h').read_text()
    for a, b in (('static void IOLockLock(void *) {}', 'static int held; static void IOLockLock(void *) {++held;}'), ('static void IOLockUnlock(void *) {}', 'static void IOLockUnlock(void *) {--held;}'), ('{ return true; }', '{ if (locked) return false; ++held; return true; }')):
        need(t.count(a) == 1, 'ufs: the test bridge changed: ' + a); t = t.replace(a, b)
    t = t.replace('#include "../', '#include "').replace('#include "RootCommands.h"', '#include "commands.inc"')
    return small(tmp, 'ufs', ['c++', '-std=c++17'], ('t.cpp', UFS), {'bridge.inc': t, 'commands.inc': x}, [d], UFS_M)
def screen(tmp): return small(tmp, 'screen', ['cc', '-std=gnu11'], ('t.c', SCREEN), {'NativeGOPRow.h': (NMD / 'NativeGOPRow.h').read_text()}, [NMD], SCREEN_M)
def sources(tmp):
    """What a PC test cannot run, proven in the sources."""
    probe, pres, ufs, cmds, patch = [(REPO / f).read_text() for f in ('scripts/log/AmethystGpuCxProbe.cpp', 'drivers/NativeMobileDisplay/NativeGOPPresenter.cpp', 'drivers/ShengUfs/NativeUfs.cpp', 'drivers/ShengUfs/RootCommands.h', 'patches/xnu/amethyst-fault-exit.patch')]
    first = probe[probe.index('void g2FaultFirst(unsigned t) {'):probe.index('bool g2FaultSeen(unsigned t) {')]; put = (KIT / 'BootLog.c').read_text(); a = put.index('int amethyst_boot_log_fault(uint32_t step, const void *data, uint32_t bytes) {'); put = put[a:put.index('\n}\n', a)] + (KIT / 'BootLogFault.h').read_text()
    whole = ufs[ufs.index('native_ufs_log_try_write'):ufs.index('// The export region below')]
    for what, ok in (('no lock, memory or log row in the first record', not re.search(r'IOLockLock|lck_|Alloc|kalloc|IOLog|grFlushRow|new ', first + put)), ('the driver is not asked before it', 'native_adreno' not in first),
                     ('the storage lock is only tried', '1, src, true, false)' in whole and 'if (wait) IOLockLock (gHost.lock);\n  else if (!IOLockTryLock (gHost.lock)) return kIOReturnBusy;' in cmds),
                     ('every other storage write waits as before', len(re.findall(r'hostWrite4k \(0, [^;]*;', ufs)) == 4 and ufs.count('true, false)') == 1 and 'bool fua = false, bool wait = true)' in cmds),
                     ('both halves of FAR', all(x in first for x in ('0x20060, &r.far_lo', '0x20064, &r.far_hi', '0x20060, &again[0]', '0x20064, &again[1]'))),
                     ('one check per 100 ms, only with a service open', probe.count('if (!l.closed) {g2Poll(s.seconds); if (g2FaultSeen(s.seconds)) break;}') == 1 and probe.count('g2FaultSeen(s.seconds)') == 1),
                     ('the record before the service closes', probe.index('g2Fault(s.seconds);') < probe.index('++l.faults; g7iClose(AG7I_CLOSED_FAULT);') < probe.index('g2FaultRows(s.seconds);')),
                     ('the first record before the fault row', probe.index('g2FaultFirst(s.seconds);') < probe.index('g8b fault t=%u s: fsr')),
                     ('the presenter off does not hide it', '*verdict=ngr_fault_screen(ngr_screen_verdict(' in pres and 'if(const int fault=ngj_fault(&judge,seconds,faultFirst,gpuFaults))failed=fault;' in pres),
                     ('backboardd only, only with bit 37', '(1ull << 37)' in patch and '"backboardd", 11) == 0' in patch and patch.count('amethyst_flt_backboardd(p)') == 2)): need(ok, 'sources: not true: ' + what)
    return 'PASS sources: first record takes no lock and no memory and comes before every row; other storage writes unchanged; the record before the close; backboardd rows only with bit 37'
def main():
    todo = {k: v for k, v in globals().items() if k in PARTS}
    with tempfile.TemporaryDirectory(prefix='fault-', dir=os.environ.get('AMETHYST_SCRATCH')) as t:
        for w in sys.argv[1:] or PARTS: need(w in todo, f'unknown part {w}'); print(todo[w](Path(t)), flush=True)
PARTS = ['driver', 'slot', 'publish', 'ufs', 'screen', 'sources']
if __name__ == '__main__': main()
