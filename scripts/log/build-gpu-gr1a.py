#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""GR-1a (PLAN-gpu-GR.md, owner 2026-12-23): one planned GPU reset at 240 s of the hold with the GPU idle (amethyst-webkit-lc bits
1048576 + 2097152; both off = A9). Gate, in order:
 1. check-gpu-gr.c with the real ShengGmuColdStart / AdrenoHfi / ag4f_run / ag5_slumber (ASan/UBSan): the power-down in Linux order, the
    replay's stores equal to the boot's, GX kept, the stop paths, every guard's refusals, the SMMU classes, the verdicts;
 2. its mutants of AmethystGpuGR.h: every one must fail the test;
 3. build-gpu-w5c.py (W5c's full chain, the GPU archive from AMETHYST_ADRENO_SRC = NativeAdreno-2f89fed)."""
import os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent
sys.path.insert(0, str(KIT)); import diskguard; diskguard.preflight('build-gpu-gr1a')
GR1A2 = os.environ.get('AMETHYST_GR1A2') == '1'   # GR-1a2 (build-gpu-gr1a2.py): its own pin, the new mutants too
GR1B = os.environ.get('AMETHYST_GR1B') == '1'     # GR-1b (build-gpu-gr1b.py, with GR1A2): its own pin, check-gpu-gr1b.c and tests/test_hang.cpp with their mutants
PIN = (KIT / ('gpu-g9a-pin.txt' if os.environ.get('AMETHYST_G9A') == '1' else 'gpu-gr2f-pin.txt' if os.environ.get('AMETHYST_GR2F') == '1' else 'gpu-gr2c-pin.txt' if os.environ.get('AMETHYST_GR2C') == '1' else 'gpu-gr2b-pin.txt' if os.environ.get('AMETHYST_GR2B') == '1' else 'gpu-gr2-pin.txt' if os.environ.get('AMETHYST_GR2') == '1' else 'gpu-gr1b-pin.txt' if GR1B else 'gpu-gr1a2-pin.txt' if GR1A2 else 'gpu-gr1a-pin.txt')).read_text().strip()   # the same pin build-gpu-g8b2/g8b3/g7f2k read with AMETHYST_GR1A=1
if len(PIN) != 40: raise SystemExit('gpu-gr1a-pin.txt: not a full commit')
os.environ['AMETHYST_ADRENO_SRC'] = f'NativeAdreno-{PIN[:7]}'
import importlib.util as iu
_s = iu.spec_from_file_location('cg', KIT / 'compile-gpu.py'); cg = iu.module_from_spec(_s); _s.loader.exec_module(cg)
if not GR1A2 and cg.ADRENO.name != 'NativeAdreno-2f89fed': raise SystemExit(f'build-gpu-gr1a: the pin must name 2f89fed (got {cg.ADRENO.name})')
if GR1A2 and cg.ADRENO.name == 'NativeAdreno-2f89fed': raise SystemExit('build-gpu-gr1a2: the GR-1a2 pin must not be GR-1a\'s 2f89fed')
WARN = ['-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-sign-compare']
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
H = 'AmethystGpuGR.h'
MUTANTS = [
    ('collapse value', '#define AGZ_CX_COLLAPSE 0x00228001u', '#define AGZ_CX_COLLAPSE 0x00228000u'),
    ('power-on value', '#define AGZ_CX_ON 0x00228800u', '#define AGZ_CX_ON 0x00228801u'),
    ('budget 2.5 s', '#define AGZ_BUDGET_US 2000000u', '#define AGZ_BUDGET_US 2500000u'),
    ('queue header unchecked', 'if (!m || m[0] != 0u || m[1] != 168u', 'if (!m || m[1] != 168u'),
    ('write index unaligned allowed', 'if (write >= AG4E_QUEUE_WORDS || (write & 3u)) return 2;', 'if (write >= AG4E_QUEUE_WORDS) return 2;'),
    ('slumber packet header unchecked', "if ((q[at] & 0xfffffu) != (AG5_SLUMBER_HEADER & 0xfffffu) || ", 'if ('),
    ('release without an OOB request', ' && g->f->oob_requested && !g->f->released) {', ' && !g->f->released) {'),
    ('release does not mark the guard', '            g->f->released = 1;', ''),
    ('slumber message not checked', '                if (g->bad_message) return agz_down_refuse(g, window, offset, value);\n', ''),
    ('plan after a recovery reset', 'else if (!g->refused && !g->recovery_reset && g->next < AG5_ENTRIES)', 'else if (!g->refused && g->next < AG5_ENTRIES)'),
    ('recovery reset refused', '{g->recovery_reset = 1; return 1;}', '{g->recovery_reset = 1; return 0;}'),
    ('RSC status read early', '&& g->next > AG5_E_RESET) return 1;', ') return 1;'),
    ('second collapse allowed', 'if (*n == 0u && value == AGZ_CX_COLLAPSE) {*n = 1u; return 1;}', 'if (*n <= 1u && value == AGZ_CX_COLLAPSE) {*n = 1u; return 1;}'),
    ('power-on before collapse', 'if (*n == 1u && value == AGZ_CX_ON) {*n = 2u; return 1;}', 'if (*n <= 1u && value == AGZ_CX_ON) {*n = 2u; return 1;}'),
    ('sCR0 change ignored', 'if (v->scr0 != v->boot_scr0 || ', 'if ('),
    ('gfsr ignored', ' || (v->scr0 & AGZ_SCR0_CLIENTPD) || v->gfsr) return AGZ_SMMU_MIXED;', ' || (v->scr0 & AGZ_SCR0_CLIENTPD)) return AGZ_SMMU_MIXED;'),
    ('fresh with a bank on', '!(v->gmu_sctlr & 1u) && !(v->gpu_sctlr & 1u)) return AGZ_SMMU_FRESH;', '!(v->gmu_sctlr & 1u)) return AGZ_SMMU_FRESH;'),
    ('retained with a bank off', '(v->gmu_sctlr & 1u) && (v->gpu_sctlr & 1u)) return AGZ_SMMU_RETAINED;', '(v->gmu_sctlr & 1u)) return AGZ_SMMU_RETAINED;'),
    ('GMU bank root not compared', 'g->next == AG3_PREFIX && g->ttbr0 == boot_ttbr0;', 'g->next == AG3_PREFIX;'),
    ('GPU bank root not compared', 'g->next == AG5C_PREFIX && g->ttbr0 == boot_ttbr0;', 'g->next == AG5C_PREFIX;'),
    ('GX settle skipped', '    io->delay_us(io->cookie, AG4F_SETTLE_US);   // as ag4f_run', '    // as ag4f_run'),
    ('GX later not checked', '    if (r->gx_later & AG4F_GX_OFF_BITS) {r->failed = AG4F_GX_NOT_ON; goto stop;}\n', ''),
    ('stop without reset', '    r->reset_asserted = !ag4f_write(io, AG4D_SYSRESET, 1);', '    r->reset_asserted = 1;'),
    ('kept without the 4 reads', ' && g->vote_rung &&', ' &&'),
    ('ring tail unchecked', '        if (g->ring[i] != want) return 0;', '        (void)want;'),
    ('power-up list unchecked', 'for (uint32_t i = 0; i < AG5G_LIST_WORDS; ++i) if (g->pwrup[i] != g->list[i]) return 0;', ''),
    ('unbounded retries', 'if (g->retries >= AG5F_MAX_RETRIES || !agz_cp_ring_ok(g, value))', 'if (!agz_cp_ring_ok(g, value))'),
    ('store value unchecked', 'if (o != offset || v != value) return agz_cp_refuse(g, offset, value);', 'if (o != offset) return agz_cp_refuse(g, offset, value);'),
    ('extra store allowed', 'if (g->next >= AGZ_CP_STORES) return agz_cp_refuse(g, offset, value);', ''),
]
MUTANTS_GR1A2 = [
    ('CX settle skipped', '    io->delay_us(io->cookie, AGZ_CX_SETTLE_US);\n    for (t->polls_off = 1;; ++t->polls_off) {', '    for (t->polls_off = 1;; ++t->polls_off) {'),
    ('CX not held off 500 us', 'if (AGZ_T() - t->off_at_us >= AGZ_CX_MIN_OFF_US || ', 'if (1 || '),
    ('CX back on not seen', '        if (v & AGZ_PWR_ON) {t->back_at_us = AGZ_T();', '        if (0) {t->back_at_us = AGZ_T();'),
    ('test registers not checked', '    return k->read_failed || k->qtbl || k->gen8 ? AGZ_CODE_KEPT : 0;', '    return 0;'),
    ('RSC woken with the sleep value', 'if (io->write32(io->cookie, 0, AGZ_RSC_REQ, 2u) ||', 'if (io->write32(io->cookie, 0, AGZ_RSC_REQ, 1u) ||'),
    ('RSC request left set', '    return io->write32(io->cookie, 0, AGZ_RSC_REQ, 0u) || io->barrier(io->cookie) ? AGZ_CODE_RSC : 0;', '    return 0;'),
    ('RSC ACK not awaited', '        if (k->ack & 2u) break;', '        break;'),
    ('RSC wake store twice', '((g->next == 0u && value == 2u) ||', '((g->next <= 1u && value == 2u) ||'),
    ('no sink after a stop', 'p.code = rc; p.sink = 1;', 'p.code = rc;'),
    ('no freeze after a stop', ' p.freeze = 1;', ''),
    ('fakes can pass', '    if (fakes) return -809;\n', ''),
    ('restart after 90 s', '#define AGZ_RESTART_S 60u', '#define AGZ_RESTART_S 90u'),
    ('BE6 needs both bits', 'return (lc & (AGZ_BIT_RECOVERY | AGZ_BIT_PLANNED | AGZ_BIT_INJECT)) != 0u;', 'return (lc & (AGZ_BIT_RECOVERY | AGZ_BIT_PLANNED)) == (AGZ_BIT_RECOVERY | AGZ_BIT_PLANNED);'),
    ('BE6 off', 'return (lc & (AGZ_BIT_RECOVERY | AGZ_BIT_PLANNED | AGZ_BIT_INJECT)) != 0u;', 'return 0;'),
]
if GR1A2: MUTANTS = MUTANTS + MUTANTS_GR1A2
# GR-1b: the decisions (check-gpu-gr1b.c), each mutant of AmethystGpuGR.h must fail it
MUTANTS_GR1B = [
    ('watch still plans a reset', 'return !m->watch && in->ms >= m->reset_at', 'return in->ms >= m->reset_at'),
    ('watch turns the planned reset off everywhere', 'return !m->watch && in->ms >= m->reset_at', 'return 0 && in->ms >= m->reset_at'),
    ('recovery alone is off (GR-1b)', 'if (!(lc & AGZ_BIT_RECOVERY)) return 0u;', 'if (!(lc & AGZ_BIT_RECOVERY) || !(lc & AGZ_BIT_PLANNED)) return 0u;'),
    ('recovery alone injects', '((lc & AGZ_BIT_PLANNED) ? lc & AGZ_BIT_INJECT : 0u)', '(lc & AGZ_BIT_INJECT)'),
    ('no recovery bit still on', 'if (!(lc & AGZ_BIT_RECOVERY)) return 0u;', ''),
    ('frame wait 30 s', '#define AGY_FRAME_MS 60000u', '#define AGY_FRAME_MS 30000u'),
    ('a sent frame gets 3 s', '#define AGY_FRAME_DONE_MS 2000u', '#define AGY_FRAME_DONE_MS 3000u'),
    ('hang 30 s after the frame', '#define AGY_GAP_MS 60000u', '#define AGY_GAP_MS 30000u'),
    ('no frame is a stop (GR-1a2)', '            ++m->frames_none;\n', '            return agy_stop(m, -861);\n'),
    ('no frame and the hang anyway', 'if (m->next == AGY_GAP) {m->next = AGY_AFTER; m->skip = AGY_SKIP_FRAME;}', ''),
    ('no frame is a full pass', '    if (m->frames_none) return -848;\n', ''),
    ('a frame from before the reset counts', 'if (in->done > m->offers0) {', 'if (in->done >= m->offers0 && in->done) {'),
    ('a sent frame never judged', 'return in->ms - m->sent_at >= AGY_FRAME_DONE_MS ? agy_stop(m, -861) : AGY_NONE;', 'return AGY_NONE;'),
    ('hang not recovered', '        return AGY_DO_RECOVER;\n', '        return AGY_NONE;\n'),
    ('hangs without limit', '        if (m->recoveries >= AGY_HANGS_MAX) return agy_stop(m, -849);\n', ''),
    ('undetected hang stays', '        return AGY_DO_RELEASE;\n', '        return AGY_NONE;\n'),
    ('no WebKit not said', 'm->skip = AGY_SKIP_WEBKIT; agy_soft(m, -846);', 'm->skip = AGY_SKIP_WEBKIT;'),
    ('late injection lost', '    if (injected) {agy_go(m, in, AGY_HUNG); return;}\n', ''),
    ('busy is a stop', '    if (rc == -850) {', '    if (0) {'),
    ('busy tried for ever', 'if (++m->tries < AGY_RESET_TRIES)', 'if (++m->tries)'),
    ('failed recovery goes on', '    if (aborted) return AGY_NONE;\n    if (rc) return agy_stop(m, rc);\n', '    if (aborted) return AGY_NONE;\n'),
    ('aborted counted', '    if (aborted) return AGY_NONE;\n', ''),
    ('wrong process fine', 'if (!blamed) agy_soft(m, -847);', ''),
    ('no frame wait after the hang', 'agy_frame(m, in, AGY_AFTER); return AGY_NONE;}\n    if (!m->injected_done', 'agy_go(m, in, AGY_AFTER); return AGY_NONE;}\n    if (!m->injected_done'),
    ('injected after a real hang', '    if (!m->injected_done && !m->skip) m->skip = AGY_SKIP_HANG;\n', ''),
    ('innocent lost ignored', "if (in->devlost != m->base.devlost || in->exits != m->base.exits) agy_soft(m, -844);", ''),
    ('real errors ignored', 'if (in->errors != m->base.errors) agy_soft(m, -840);', ''),
    ('presenter off ignored', 'agy_soft(m, -845);', '(void)0;'),
    ('slow reset passes', 'if (rc) return agy_stop(m, rc);\n    ++m->resets;\n    if (total_us >= AGZ_BUDGET_US) agy_soft(m, -862);', 'if (rc) return agy_stop(m, rc);\n    ++m->resets;'),
    ('closed service tried again', 'if (in->closed && m->state < AGY_AFTER) {', 'if (0) {'),
    ('A6xx halt register', '#define AGZ_RBBM_HALT 0x28u', '#define AGZ_RBBM_HALT 0x58u'),
    ('halt without stopping the SQE', '((g->next == 0u && offset == AG5F_SQE_CNTL && value == 3u) ||', '((g->next == 0u && offset == AG5F_SQE_CNTL) ||'),
    ('restart limit 30 s', '#define AGZ_WATCH_MS 20000u', '#define AGZ_WATCH_MS 30000u'),
    ('a stuck flush stops the reset', 'return flushed || ms >= AGZ_WATCH_MS + AGZ_WATCH_FLUSH_MS ?', 'return flushed ?'),
    ('any lost device expected', 'if (banned[i] != who[i]) return 0;', ''),
]
# GR-1b: the driver's recovery (tests/test_hang.cpp) and its mutants
HANG_MUTANTS = [
    ('NativeAdrenoHang.h', 'backboardd banned', ' && !nah_same(name, "backboardd")', ''),
    ('NativeAdrenoHang.h', 'unknown owner banned', "name[0] != '?' && ", ''),
    ('NativeAdrenoHang.h', 'every process a target', 'return nah_prefix(name, "com.apple.WebKit");', 'return 1;'),
    ('NativeAdrenoHang.h', 'busy for 3 s', '#define NAH_BUSY_US 10000000u', '#define NAH_BUSY_US 3000000u'),
    ('NativeAdrenoSubmit.cpp', 'nobody banned', '            if(ban)vm->ban();\n', ''),
    ('NativeAdrenoSubmit.cpp', 'alive failure ignored', '        if(status) {out->status=status;(void)poison();return status;}\n', ''),
    ('NativeAdrenoSubmit.cpp', 'alive job with recovery off', 'if(native_adreno_recovery_on) {   /* GR-1b: our own job first;', 'if(1) {   /* GR-1b: our own job first;'),
    ('NativeAdrenoSubmit.cpp', 'ban with recovery off', '        if(native_adreno_recovery_on) {   /* GR-1b: the owner', '        if(1) {   /* GR-1b: the owner'),
    ('NativeAdrenoSubmit.cpp', 'injection with recovery off', '    if(!attached_ || poisoned_ || !native_adreno_recovery_on)return kIOReturnNotReady;', '    if(!attached_ || poisoned_)return kIOReturnNotReady;'),
    ('NativeAdrenoSubmit.cpp', 'replay waits for jobs not sent yet', 'if(table_mode_==1 && vm!=table_vm_) {', 'if(0) {'),
    ('NativeAdrenoSubmit.cpp', 'a spent wait armed again', 'if(injection_>=NAH_INJECTED || ', 'if(injection_==NAH_INJECTED || '),
    ('NativeAdrenoSubmit.cpp', 'waiters get the 2 s error', 'native_adreno_recovery_on?NAH_BUSY_US:NATIVE_ADRENO_BUSY_HANG_US', 'NATIVE_ADRENO_BUSY_HANG_US'),
    ('NativeAdrenoRing.cpp', 'alive by its fence only', 'return got[0]==value && got[1]==value?kIOReturnSuccess:kIOReturnIOError;', 'return kIOReturnSuccess;'),
    ('NativeAdrenoRing.cpp', 'alive without a limit result', '        if(waited>=timeout_us)return kIOReturnTimeout;\n        IODelay(10);', '        if(waited>=timeout_us)return kIOReturnSuccess;\n        IODelay(10);'),
]
# GR-1a2: the driver's sink (tests/test_sink.cpp, the pinned tree's own files) and its mutants of NativeAdrenoSink.h / sinkDispatch
SINK_MUTANTS = [
    ('NativeAdrenoSink.h', 'submit not faked', '    case NativeAdrenoMethodSubmit: case NativeAdrenoMethodWaitFence:', '    case NativeAdrenoMethodWaitFence:'),
    ('NativeAdrenoSink.h', 'map not faked', ' case NativeAdrenoMethodBoMap: case NativeAdrenoMethodBoFree:', ' case NativeAdrenoMethodBoFree:'),
    ('NativeAdrenoSink.h', 'fence 0 at the wrap', '    if (!f) f = 1u;\n', ''),
    ('NativeAdrenoSink.h', 'ticks at 19 MHz', 'return now_us / 5u * 96u + now_us % 5u * 96u / 5u;', 'return now_us * 19u;'),
    ('NativeAdrenoSink.h', 'old maps released', 'return !mapped_state || !mapped_handle;', 'return 1;'),
    ('NativeAdrenoSink.h', 'sink ignored', '    if (!sink) return NAS_REAL;', '    if (sink) return NAS_REAL;'),
]
SINK_SRCS = ['NativeAdrenoUserClient.cpp', 'NativeAdrenoSubmit.cpp', 'NativeAdrenoRing.cpp', 'NativeAdrenoVm.cpp', 'NativeAdrenoMemory.cpp',
             'NativeAdrenoSmmuMemory.cpp', 'NativeAdrenoTimer.cpp', 'NativeAdrenoProfile.cpp']
STUB_HEADERS = ['IOKit/IOTypes.h', 'IOKit/IOLib.h', 'IOKit/IOBufferMemoryDescriptor.h', 'IOKit/IODeviceMemory.h', 'kern/task.h']

JOBS = min(6, os.cpu_count() or 1)   # mutants at once, each in its own folder
def host(text):   # AArch64 barriers as compiler fences
    return re.sub(r'__asm__ volatile\("d[ms]b [a-z]*" *::: *"memory"\)', '__atomic_thread_fence(__ATOMIC_SEQ_CST)', text)
def survivors(who, mutants, run_one):
    """run_one(index, mutant) -> True survived, False caught, or a str: why it could not be judged. Every mutant is run."""
    with ThreadPoolExecutor(JOBS) as pool: results = list(pool.map(lambda x: run_one(*x), enumerate(mutants)))
    for m, res in zip(mutants, results):
        if isinstance(res, str): raise SystemExit(f'{who}: mutant "{m[-3]}": {res}')
    alive = [m[-3] for m, res in zip(mutants, results) if res]
    if alive: raise SystemExit(f'{who}: mutants survived: ' + '; '.join(alive))

def sink_tests(tmp):
    """The pinned tree in a host copy (dsb/dmb as compiler fences, empty kernel headers; the SMMU kit without its MMIO file, AdrenoPM4)."""
    base = tmp / 'sink'; stub = base / 'stub'
    for h in STUB_HEADERS: (stub / h).parent.mkdir(parents=True, exist_ok=True); (stub / h).write_text('#pragma once\n')
    objs = []
    for c in sorted(cg.SMMU4K.glob('ArmSmmu4K*.c')) + [cg.PM4 / 'AdrenoPM4.c']:
        if c.name == 'ArmSmmu4KMmio.c': continue   # AArch64 only
        o = base / (c.stem + '.o'); base.mkdir(exist_ok=True)
        run(['cc', '-c', '-g', '-w', '-I', cg.SMMU4K, '-I', cg.PM4, c, '-o', o]); objs.append(o)
    def one(tree_files, label, test='test_sink', stubs='sink_stubs.cpp'):
        d = base / label; shutil.rmtree(d, ignore_errors=True); (d / 'tests').mkdir(parents=True)
        for f in cg.ADRENO.iterdir():
            if f.suffix in ('.h', '.cpp'): (d / f.name).write_text(host(f.read_text()))
        for f in (cg.ADRENO / 'tests').iterdir():
            if f.is_file(): shutil.copy(f, d / 'tests' / f.name)
        for name, text in tree_files.items(): (d / name).write_text(host(text))
        if test == 'test_hang':   # its processes have names: the stub without proc_selfname
            (d / 'tests/hang_stubs.cpp').write_text('\n'.join(l for l in (d / 'tests/sink_stubs.cpp').read_text().splitlines() if 'proc_selfname' not in l) + '\n')
        exe = d / test
        p = subprocess.run(['c++', '-std=c++17', *SAN, '-w', '-include', 'tests/XnuMemoryFixture.h', '-include', 'tests/sink_host.h', '-I', stub, '-I', d,
                            '-I', d / 'tests', '-I', cg.SMMU4K, '-I', cg.PM4, d / f'tests/{test}.cpp', d / 'tests' / stubs,
                            *[d / s for s in SINK_SRCS], *objs, '-o', exe], cwd=d, capture_output=True, text=True)
        if p.returncode: return None, p.stderr[-2000:]
        q = subprocess.run([exe], cwd=d, capture_output=True, text=True, timeout=120, env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))   # the fixture leaks by design
        return q.returncode == 0, (q.stdout + q.stderr).strip().splitlines()[-1:] or ['']
    ok, out = one({}, 'real')
    if not ok: raise SystemExit(f'build-gpu-gr1a2: test_sink failed: {out}')
    print(out[0], flush=True)
    def driver_mutant(test, stubs):
        def go(i, m):
            f, label, old, new = m
            text = (cg.ADRENO / f).read_text()
            if text.count(old) != 1: return f'text occurs {text.count(old)} times'
            ok, why = one({f: text.replace(old, new)}, f'{test}-{i}', test, stubs)
            shutil.rmtree(base / f'{test}-{i}', ignore_errors=True)
            return f'does not compile: {why}' if ok is None else ok
        return go
    survivors('build-gpu-gr1a2 sink', SINK_MUTANTS, driver_mutant('test_sink', 'sink_stubs.cpp'))
    print(f'PASS GR-1a2 sink mutants: {len(SINK_MUTANTS)}/{len(SINK_MUTANTS)} caught', flush=True)
    if GR1B:
        ok, out = one({}, 'real', 'test_hang', 'hang_stubs.cpp')
        if not ok: raise SystemExit(f'build-gpu-gr1b: test_hang failed: {out}')
        print(out[0], flush=True)
        survivors('build-gpu-gr1b hang', HANG_MUTANTS, driver_mutant('test_hang', 'hang_stubs.cpp'))
        print(f'PASS GR-1b hang mutants: {len(HANG_MUTANTS)}/{len(HANG_MUTANTS)} caught', flush=True)
    nmd = KIT.parent.parent / 'drivers/NativeMobileDisplay'
    run(['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', nmd, nmd / 'Test/check-gop-swap.c', '-o', tmp / 'gop'])
    g = run([tmp / 'gop']).stdout.strip().splitlines()
    if not g or not g[-1].startswith('PASS check-gop-swap'): raise SystemExit('build-gpu-gr1a2: check-gop-swap did not pass')
    print(g[-1][:200], flush=True)

def run(cmd, cwd=None, check=True):
    p = subprocess.run([str(c) for c in cmd], cwd=cwd, capture_output=True, text=True)
    if check and p.returncode: raise SystemExit(f'build-gpu-gr1a: {cmd[0]} failed\n{p.stdout[-3000:]}{p.stderr[-3000:]}')
    return p

def plan_tests(tmp):
    """GR-1b: check-gpu-gr1b.c (the whole boot's decisions on a model phone) and its mutants."""
    text = (KIT / H).read_text()
    def one(t, name):
        m = tmp / name; m.mkdir(); shutil.copy(KIT / 'check-gpu-gr1b.c', m / 'check-gpu-gr1b.c')
        (m / H).write_text(t); exe = m / 'check'
        p = subprocess.run(['cc', *WARN, *SAN, '-DSHENG_GMU_HOST_TEST=1', *[f'-I{x}' for x in (m, KIT, cg.SOC, cg.GEN, cg.HFI, cg.ADRENO)], str(m / 'check-gpu-gr1b.c'), '-o', str(exe)], capture_output=True, text=True)
        if p.returncode: return None, p.stderr[-2000:]
        q = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
        return q.returncode == 0 and 'PASS check-gpu-gr1b' in q.stdout, q.stdout + q.stderr
    ok, out = one(text, 'plan')
    if not ok: raise SystemExit(f'build-gpu-gr1b: check-gpu-gr1b failed: {out}')
    print(out.strip().splitlines()[-1], flush=True)
    def go(i, m):
        label, old, new = m
        if text.count(old) != 1: return f'text occurs {text.count(old)} times'
        ok, out = one(text.replace(old, new), f'plan-{i}')
        return f'does not compile: {out}' if ok is None else ok
    survivors('build-gpu-gr1b plan', MUTANTS_GR1B, go)
    print(f'PASS GR-1b plan mutants: {len(MUTANTS_GR1B)}/{len(MUTANTS_GR1B)} caught', flush=True)

def main():
    tmp = Path(tempfile.mkdtemp(prefix='gr1a-'))
    try:
        src = (cg.HFI / 'AdrenoHfi.c').read_text()
        host = re.sub(r'__asm__ volatile\("d[ms]b [a-z]*":::"memory"\)', '__atomic_thread_fence(__ATOMIC_SEQ_CST)',
                      src.replace('#if !defined(__aarch64__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__', '#if 0'))
        if host.count('__atomic_thread_fence') != 3 or '#if 0' not in host: raise SystemExit('AdrenoHfi.c host copy: unexpected source')
        (tmp / 'AdrenoHfi.host.c').write_text(host)
        run(['c++', '-c', '-g', '-I', cg.ADRENO, KIT / 'check-gpu-g4d-sha.cpp', '-o', tmp / 'sha.o'])
        run(['c++', '-c', '-g', '-I', cg.ADRENO, cg.ADRENO / 'NativeAdrenoSha256.cpp', '-o', tmp / 'sha2.o'])
        def build(inc, out):
            run(['cc', *WARN, *SAN, '-DSHENG_GMU_HOST_TEST=1', '-I', inc, '-I', KIT, '-I', cg.SOC, '-I', cg.GEN, '-I', cg.HFI, '-I', cg.ADRENO,
                 KIT / 'check-gpu-gr.c', cg.SOC / 'ShengGmu.c', cg.HFI / 'AdrenoFirmware.c', tmp / 'AdrenoHfi.host.c', cg.HFI / 'AdrenoHfiStartup.c',
                 cg.HFI / 'AdrenoHfiVotes.c', KIT / 'ShengGmuVotes.c', cg.SOC / 'ShengGmuCommandDb.c', tmp / 'sha.o', tmp / 'sha2.o', '-lstdc++', '-o', out])
        build(KIT, tmp / 'check')
        out = run([tmp / 'check']).stdout.strip().splitlines()
        if not out or not out[-1].startswith('PASS check-gpu-gr'): raise SystemExit('build-gpu-gr1a: check-gpu-gr did not pass')
        print(out[-1], flush=True)
        text = (KIT / H).read_text()
        def go(i, m):
            label, old, new = m
            if text.count(old) != 1: return f'text occurs {text.count(old)} times'
            mdir = tmp / f'm{i}'; mdir.mkdir()
            shutil.copy(KIT / 'check-gpu-gr.c', mdir / 'check-gpu-gr.c')   # a quoted include looks in the test's own folder first
            (mdir / H).write_text(text.replace(old, new))
            exe = mdir / 'mutant'
            p = subprocess.run(['cc', *WARN, *SAN, '-DSHENG_GMU_HOST_TEST=1', '-I', mdir, '-I', KIT, '-I', cg.SOC, '-I', cg.GEN, '-I', cg.HFI, '-I', cg.ADRENO,
                                str(mdir / 'check-gpu-gr.c'), str(cg.SOC / 'ShengGmu.c'), str(cg.HFI / 'AdrenoFirmware.c'), str(tmp / 'AdrenoHfi.host.c'),
                                str(cg.HFI / 'AdrenoHfiStartup.c'), str(cg.HFI / 'AdrenoHfiVotes.c'), str(KIT / 'ShengGmuVotes.c'), str(cg.SOC / 'ShengGmuCommandDb.c'),
                                str(tmp / 'sha.o'), str(tmp / 'sha2.o'), '-lstdc++', '-o', str(exe)], capture_output=True, text=True)
            return p.returncode == 0 and subprocess.run([str(exe)], capture_output=True, text=True, timeout=120).returncode == 0
        survivors('build-gpu-gr1a', MUTANTS, go)
        caught = len(MUTANTS)
        print(f'PASS GR-1a mutants: {caught}/{len(MUTANTS)} caught', flush=True)
        if GR1B: plan_tests(tmp)
        if GR1A2: sink_tests(tmp)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

if __name__ == '__main__':
    if os.environ.get('AMETHYST_LANE') != 'build': main()   # run-archive.py's two halves: 'checks' runs these, 'build' the rest
    if os.environ.get('AMETHYST_GR1A_TESTS_ONLY') == '1': sys.exit(0)
    env = dict(os.environ, AMETHYST_GR1A='1')   # with AMETHYST_GR1A2=1 too, the chain reads gpu-gr1a2-pin.txt
    env.pop('AMETHYST_ADRENO_SRC', None)   # the chain takes the tree from gpu-gr1a-pin.txt (build-gpu-g7f2k.py passes it on), as A9 from its pin
    os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-w5c.py')], env)
