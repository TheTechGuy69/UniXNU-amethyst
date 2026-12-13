#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""G8b-1 probe boot (PLAN-gpu-G8.md §13.7, owner 2026-12-13): G8a boot 4 + NativeAdreno 60f96ee (scripts/log/gpu-g8b1-pin.txt: the KB-1
per-connection status log and the b0 FAR buffer lookup) + the probe's b0 fault row, [g8q], phase t=, [g8i] and sheng-vsync=60 (measured).
Kernel + NativeAdreno only; the W4 add-on unchanged. Gate, in order:
 1. check-g8b-status.c (ASan/UBSan) against the pinned NativeAdrenoStatusLog.h, and its mutants (each must make it FAIL);
 2. Test/request-state.c with native_legacy_take_head_why (each refusal reason) and its mutants;
 3. source proofs: the status hooks on both externalMethod paths, their own lock, the FAR lookup reads only, CBFRSYNRA read only after a
    fault, the [g8q] row, the [g8i] window under the gate, sheng-vsync=60 in the image script;
 4. build-gpu-g8a.py with AMETHYST_G8B1=1 (G8a's gate incl. the [g8i] and phase t= mutants; the GPU archive from the 60f96ee tree)."""
import os, shutil, subprocess, sys, tempfile
from pathlib import Path
KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
PROJECT = KIT.parents[2]
if __name__ == '__main__':
    sys.path.insert(0, str(KIT)); import diskguard; diskguard.preflight('build-gpu-g8b1'); diskguard.watch_self('build-gpu-g8b1')
NMD = DEV / 'drivers/NativeMobileDisplay'
REV = (KIT / 'gpu-g8b1-pin.txt').read_text().strip()
TREE = PROJECT / f'.scratch/gpu-src/NativeAdreno-{REV[:7]}'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
if len(REV) != 40 or not (TREE / 'NativeAdrenoStatusLog.h').is_file(): raise SystemExit(f'no pinned tree {TREE}')

STATUS_MUTANTS = [
    ('a row from a success', '    if (!status || status == NASL_TIMEOUT) {', '    if (status == NASL_TIMEOUT) {'),
    ('a row from a timeout', '    if (!status || status == NASL_TIMEOUT) {', '    if (!status) {'),
    ('first error overwritten', '    if (!r->first_status) {r->first_selector = selector;', '    if (1) {r->first_selector = selector;'),
    ('last error not kept', '    r->last_selector = selector; r->last_status = status; r->last_ms = now_ms;', ''),
    ('timeouts not counted', '            if (status) {++r->timeouts; r->last_timeout_ms = now_ms; ++l->seq;}', ''),
    ('timeout counted as an error', '            if (status) {++r->timeouts; r->last_timeout_ms = now_ms; ++l->seq;}', '            if (status) {++r->errors; r->last_timeout_ms = now_ms; ++l->seq;}'),
    ('rows past 16', '    if (l->used >= NASL_ROWS) {++l->overflow; ++l->seq; return 0;}', '    if (l->used >= NASL_ROWS + 1) {++l->overflow; ++l->seq; return 0;}'),
    ('overflow not counted', '    if (l->used >= NASL_ROWS) {++l->overflow; ++l->seq; return 0;}', '    if (l->used >= NASL_ROWS) {++l->seq; return 0;}'),
    ('name not cut', 'i + 1 < sizeof r->name && name[i]', 'i < sizeof r->name && name[i]'),
    ('key 0 makes a row', '    if (!key) return 0;\n', '\n'),
    ('calls not counted', '            ++r->calls;\n            if (status)', '            if (status)'),
]
REQUEST_MUTANTS = [
    ('why 3 and 4 swapped', '    if (head!=request) {*why=3;return 0;}', '    if (head!=request) {*why=4;return 0;}'),
    ('why 6 and 7 swapped', '    if (followerPrevious!=ownNext) {*why=6;return 0;}', '    if (followerPrevious!=ownNext) {*why=7;return 0;}'),
    ('why not cleared on success', '    *why=0;\n', '\n'),
    ('no request: why 2', '    if (!request) {*why=1;return 0;}', '    if (!request) {*why=2;return 0;}'),
    ('alone tail check reason 4', '        if (tail!=ownNext) {*why=5;return 0;}', '        if (tail!=ownNext) {*why=4;return 0;}'),
    ('follower tail check dropped', '    if (tail==ownNext) {*why=7;return 0;}', ''),
]


def run_mutants(label, src_dir, header, mutants, build_run):
    text = (src_dir / header).read_text()
    r = build_run(src_dir)
    if r != 'pass': raise SystemExit(f'{label}: {r} on the real source')
    caught = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, old, new in mutants:
            if text.count(old) != 1: raise SystemExit(f'{label} mutant "{name}": anchor not unique ({text.count(old)})')
            m = Path(tmp) / 'm'
            shutil.rmtree(m, ignore_errors=True); m.mkdir()
            for f in src_dir.glob('*.h'): shutil.copy(f, m / f.name)
            (m / header).write_text(text.replace(old, new))
            got = build_run(m)
            if got == 'pass': raise SystemExit(f'{label} mutant "{name}" SURVIVED')
            if got == 'compile': raise SystemExit(f'{label} mutant "{name}" only fails to compile: rewrite it')
            caught += 1
    print(f'PASS {label}: real source passes; mutants {caught}/{len(mutants)} caught', flush=True)


def status_run(hdr):
    with tempfile.TemporaryDirectory() as t:
        x = Path(t) / 'x'
        if subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', str(hdr), str(KIT / 'check-g8b-status.c'), '-o', str(x)], capture_output=True).returncode:
            return 'compile'
        r = subprocess.run([str(x)], capture_output=True, text=True, timeout=60)
        return 'pass' if r.returncode == 0 and 'PASS check-g8b-status' in r.stdout else 'fail'


def request_run(hdr):
    with tempfile.TemporaryDirectory() as t:
        d = Path(t)
        (d / 'Test').mkdir()
        for f in hdr.glob('*.h'): shutil.copy(f, d / f.name)
        shutil.copy(NMD / 'Test/request-state.c', d / 'Test/request-state.c')
        if subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', *SAN, '-I', str(d), str(d / 'Test/request-state.c'), '-o', str(d / 'x')], capture_output=True).returncode:
            return 'compile'
        return 'pass' if subprocess.run([str(d / 'x')], capture_output=True, timeout=60).returncode == 0 else 'fail'


run_mutants('check-g8b-status (KB-1 status log, ASan/UBSan)', TREE, 'NativeAdrenoStatusLog.h', STATUS_MUTANTS, status_run)
run_mutants('request-state take_head_why (queue shape, ASan/UBSan)', NMD, 'NativeLegacyRequest.h', REQUEST_MUTANTS, request_run)

pub = (TREE / 'NativeAdrenoPublish.cpp').read_text()
sub = (TREE / 'NativeAdrenoSubmit.cpp').read_text()
vm = (TREE / 'NativeAdrenoVm.cpp').read_text()
probe = (KIT / 'AmethystGpuCxProbe.cpp').read_text()
live = (KIT / 'AmethystGpuLive.cpp').read_text()
g5e = (KIT / 'AmethystGpuG5e.h').read_text()
disp = (NMD / 'NativeLegacyDisplay.cpp').read_text()
pres = (NMD / 'NativeGOPPresenter.cpp').read_text()
script = (Path.home() / 'unixnu/verify-g8b1/build-g8b1.sh').read_text()
base = [l for l in script.splitlines() if l.startswith('BASE="')]
if len(base) != 1: raise SystemExit('build-g8b1.sh: not exactly one BASE= line')
base = ' ' + base[0][6:-1] + ' '
fault_branch = probe.split('else if ((s.fsr & AG5F_FSR_FAULTS) || s.gfsr != s.gfsr_before) {', 1)[-1].split('g7iClose(AG7I_CLOSED_FAULT);', 1)[0]
mapping_at = vm.split('bool NativeAdrenoVm::mappingAt(', 1)[-1].split('\n}\n', 1)[0]
for what, ok in [
    ('status noted on the tunnel path', 'noteStatus(header[1],tunneled);\n        return tunneled;' in pub),
    ('status noted on the selector path', 'noteStatus(selector,result);\n    return result;' in pub),
    ('status log has its own lock (never g.lock)', 'IOLockLock(gStatusLock);' in pub and 'IOLockLock(g.lock);\n    nasl_note' not in pub and 'if(!gStatusLock)gStatusLock=IOLockAlloc();' in pub),
    ('FAR lookup at the stall snapshot, from the fault record', 'const uint64_t far=(uint64_t)fault[2]<<32|fault[1];' in sub and 'in->mappingAt(far,&handle,&base,&bytes,&owner)' in sub),
    ('mappingAt only reads', '=' not in mapping_at.replace('==', '').replace('>=', '').replace('<=', '').replace('!=', '').replace('*handle=', '').replace('*base=', '')
                             .replace('*bytes=', '').replace('*owner=', '').replace('size_t i=0', '').replace('const Mapping &m=', '')),
    ('CBFRSYNRA on the read list', '0x01400u};' in g5e),
    ('CBFRSYNRA read only in the fault branch', probe.count('0x01400') == 1 and 'g5eRead(AG5F_WIN_SMMU, 0x01400, &frsynra)' in fault_branch),
    ('fault row before the close', 'AMETHYST GPU-CX: g8b fault t=%u s: fsr %08x far %08x%08x fsynr0 %08x cbfrsynra %08x (sid %u)%s' in fault_branch),
    ('g8b printer called each watcher second', 'amethyst_g8b_status(s.seconds)' in probe or 'amethyst_g8b_status(' in probe.split('amethyst_gpu_g8_row(s.seconds', 1)[-1][:600]),
    ('far row printed outside the 5 s gate', live.split('extern "C" void amethyst_g8b_status(unsigned t) {', 1)[-1].index('farShown') <
                                             live.split('extern "C" void amethyst_g8b_status(unsigned t) {', 1)[-1].index('if (t % 5u) return;')),
    ('[g8q] row on a refused retirement, first 8', 'if(native_legacy_copy_fence[9]<=8)IOLog("AMETHYST G8: [g8q] retirement refused %u: check %d (%s)' in disp
                                                  and 'native_legacy_take_head_why(reinterpret_cast<unsigned char *>(this)+5472,request,2960,&why);' in disp),
    ('[g8i] window fed at every offer, under the gate', 'IOLockLock(gate);\n    ngi_offer(&interval,ngsNowUs());' in pres),
    ('[g8i] row built under the gate, logged after', 'const int iok=ngi_row(irow,sizeof irow,seconds,&interval,ngr_cpu(&c));   // G8b-1\n    IOLockUnlock(gate);' in pres
                                                     and 'if(iok>0)IOLog("AMETHYST G8: %s\\n",irow);' in pres),
    ('sheng-vsync=60 in the image (measured only)', ' sheng-vsync=60 ' in base and base.count('sheng-vsync') == 1),
    ('stage screen g8b1', ' amethyst-stage=g8b1 ' in base),
    ('touch phase log stays on (=2)', ' amethyst-touch-pos=2 ' in base),
]:
    if not ok: raise SystemExit(f'source proof failed: {what}')
print('PASS G8b-1 source proofs (16)', flush=True)

rc = subprocess.run([sys.executable, KIT / 'build-gpu-g8a.py'], env=dict(os.environ, AMETHYST_G8B1='1')).returncode
if rc: raise SystemExit(f'build-gpu-g8a.py (AMETHYST_G8B1=1) failed: {rc}')
print('PASS G8b-1 gate', flush=True)
