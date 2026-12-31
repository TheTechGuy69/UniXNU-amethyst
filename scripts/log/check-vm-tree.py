#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""gr2f (PLAN-min-boots.md 23): the GPU driver's list of mappings as a tree. PC only, no image, no phone.
 same   old and new code side by side, 1.2 million random steps, every answer and page-table entry compared (ASan + UBSan)
 faults every register access of a free fails once: memory the GPU may still reach is kept
 worst  a million (and 2.4 million) pages mapped, 272 buffers freed: old and new time (no sanitizer)
 mut    planted bugs in the new code: each must be caught
 board  the switch reaches the driver before the first address space, the [vmf] row, run-archive.py fails loudly, the patch order check
 old    every earlier mapping test of the driver and the page-table kit, with the switch off and on
usage: check-vm-tree.py [same|faults|worst|mut|board|old ...]   (nothing: all)"""
import importlib.util, os, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent
_s = importlib.util.spec_from_file_location('b1', KIT / 'check-boot1.py'); b1 = importlib.util.module_from_spec(_s); _s.loader.exec_module(b1)
ADRENO, SMMU, need = b1.ADRENO, b1.SMMU4K, b1.need
VM = 'NativeAdrenoVm.cpp'
KIT_C = [c for c in sorted(SMMU.glob('ArmSmmu4K*.c')) if c.name != 'ArmSmmu4KMmio.c']
SEEDS, STEPS = 12, 100000
MUTANTS = [
    ('left and right swapped in the search', 'if(lastByte(n)<iova)n=mappings_[n-1].right;else {best=n;n=mappings_[n-1].left;}', 'if(lastByte(n)<iova)n=mappings_[n-1].left;else {best=n;n=mappings_[n-1].right;}'),
    ('the search misses a last byte', 'if(lastByte(n)<iova)n=', 'if(lastByte(n)<=iova)n='),
    ('overlap with the next buffer not seen', 'if(n && mappings_[n-1].iova<=iova+(memory->bytes()-1))return kIOReturnBusy;', '(void)n;'),
    ('overlap one page too strict', 'if(n && mappings_[n-1].iova<=iova+(memory->bytes()-1))', 'if(n && mappings_[n-1].iova<=iova+memory->bytes())'),
    ('priorities ignored on insert', 'while(*at && mappings_[*at-1].priority>=m.priority)', 'while(*at && mappings_[*at-1].priority>=m.priority/2)'),
    ('split loses a side', '*below=*above=0;*at=node;', '*below=0;*at=node;'),
    ('split sends equal sides wrong', 'if(r.iova<m.iova) {*below=rest;', 'if(r.iova>m.iova) {*below=rest;'),
    ('merge drops the right side', '*at=a?a:b;\n    return true;', '*at=a;\n    return true;'),
    ('merge ignores the priorities', 'if(mappings_[a-1].priority>=mappings_[b-1].priority) {*at=a;', 'if(1) {*at=a;'),
    ('a freed buffer stays in the tree', '        if(!unlink(node)) {', '        if(0) {'),
    ('lost mapping not noticed', 'if(tree_ && nodeAt(record->iova)!=node) {', 'if(0) {'),
    ('lost mapping not counted', 'native_adreno_vm_tree_state[1]=native_adreno_vm_tree_state[1]+1;return fail(ArmSmmu4KStateMismatch);\n    }', 'return fail(ArmSmmu4KStateMismatch);\n    }'),
    ('span count not lowered', 'if(upper)upper_count_-=spans;else lower_count_-=spans;\n    } else erase', '} else erase'),
    ('class count not lowered', '        class_spans_[aliasClass(record->permissions,record->writeback,record->shareability)&15]-=spans;\n', ''),
    ('class count not raised', 'class_spans_[cls]+=spans;\n        if(upper)', '\n        if(upper)'),
    ('shared pages of another class allowed', 'if(scratch) {if(index.overlaps(r.physical,r.bytes))return kIOReturnBadArgument;continue;}', 'if(scratch)continue;'),
    ('shared pages of the same class refused', 'if(!m.memory || aliasClass(m.permissions,m.writeback,m.shareability)==mine)continue;', 'if(!m.memory)continue;'),
    ('gap search skips the first buffer', 'for(uint32_t n=nodeAt(a->iova);;n=nodeAfter(n)) {', 'for(uint32_t n=nodeAfter(nodeAt(a->iova));;n=nodeAfter(n)) {'),
    ('gap search accepts one page too little', '(at>=offset && bytes<=at-offset)', '(at>=offset && bytes<=at-offset+4096)'),
    ('gap search ignores the end', 'if(bytes>a->bytes-offset)return kIOReturnNoResources;\n            const uint64_t at=', 'const uint64_t at='),
    ('the switch ignored', 'tree_=native_adreno_vm_tree!=0;if(tree_)', 'tree_=true;if(tree_)'),
    ('page table not compared before a free', 'if(tree_) {ArmSmmu4KLiveRegion &own=upper?high:lower;own.ranges=ranges_;own.count=spans;}', ''),
    ('staged addresses off by a page', 'out[i]={m.iova+span.offset,span.physical', 'out[i]={m.iova+span.offset+4096,span.physical'),
    ('room for the new spans not made', 'if(memory && memory->spanCount() && !growRanges(memory->spanCount()+(first?spanCount():0)))return', 'if(0)return'),
]
WORLDS = {}

def at_once(n): return max(1, min(n, int(os.environ.get('AMETHYST_JOBS', n))))   # AMETHYST_JOBS: fewer test programs at once, for a PC that is short of memory (up to 0.4 GB each); the tests are the same
def tree_copy(d, edit=None, on=False):
    (d / 'tests').mkdir(parents=True)
    for f in ADRENO.iterdir():
        if f.suffix in ('.h', '.cpp'): (d / f.name).write_text(b1.host(f.read_text()))
    for f in (ADRENO / 'tests').iterdir():
        if f.is_file(): shutil.copy(f, d / 'tests' / f.name)
    s = (d / VM).read_text()
    if edit: need(s.count(edit[0]) == 1, f'mutant text occurs {s.count(edit[0])} times: {edit[0][:80]}'); s = s.replace(*edit)
    if on: a = 'volatile uint32_t native_adreno_vm_tree;'; need(s.count(a) == 1, 'switch text'); s = s.replace(a, 'volatile uint32_t native_adreno_vm_tree=1;')
    (d / VM).write_text(s)
    for h in ('IOKit/IOTypes.h', 'IOKit/IOReturn.h', 'IOKit/IOLib.h', 'IOKit/IOBufferMemoryDescriptor.h', 'IOKit/IODeviceMemory.h', 'IOKit/IOMemoryDescriptor.h', 'kern/task.h'):
        (d / 'stub' / h).parent.mkdir(parents=True, exist_ok=True); (d / 'stub' / h).write_text('#pragma once\n#include "XnuMemoryFixture.h"\n')
    return d
def kit_objs(d, flags):
    d.mkdir()
    def one(c): o = d / (c.stem + '.o'); subprocess.run(['cc', '-std=gnu11', '-w', *flags, '-I', SMMU, '-c', c, '-o', o], check=True); return o
    with ThreadPoolExecutor(at_once(8)) as p: return list(p.map(one, KIT_C))
# Stand-ins for what a test does not bring itself (weak: its own win).
STANDINS = """#include "XnuMemoryFixture.h"
#include "NativeAdrenoVm.h"
#define W __attribute__((weak))
extern "C" {W volatile unsigned native_adreno_trace_stage;W unsigned int native_pmap_user_mappings(ppnum_t,void **,uint64_t *,char *) {return 0;}}
W bool NativeAdrenoPagesUncached(const NativeAdrenoPhysicalSpan *,size_t) {return false;}
W void NativeAdrenoNotePhase(unsigned,size_t) {}
W IOReturn NativeAdrenoSetPagesCacheMode(const NativeAdrenoPhysicalSpan *s,size_t n,bool) {return s && n?kIOReturnSuccess:kIOReturnBadArgument;}
W IOReturn NativeAdrenoReassertWriteCombined(const NativeAdrenoPhysicalSpan *s,size_t n,uint32_t *r) {return s && n && r?kIOReturnSuccess:kIOReturnBadArgument;}
W IOReturn NativeAdrenoMaintainPhysicalPages(uint64_t p,size_t n,NativeAdrenoCacheOperation) {return p && n?kIOReturnSuccess:kIOReturnBadArgument;}
"""
def build(d, flags, objs, test='test_vm_tree', srcs=(VM, 'NativeAdrenoMemory.cpp', 'NativeAdrenoSmmuMemory.cpp')):
    (d / 'trace.cpp').write_text(STANDINS)
    p = subprocess.run(['c++', '-std=c++20', '-w', '-fno-access-control', *flags, '-I', 'stub', '-I', '.', '-I', 'tests', '-I', SMMU, f'tests/{test}.cpp', *srcs, 'trace.cpp', *objs, '-o', test], cwd=d, capture_output=True, text=True)
    return None if not p.returncode else p.stderr[-2500:]
def run(d, *a, test='test_vm_tree', t=600):
    try: r = subprocess.run([d / test, *map(str, a)], cwd=d, capture_output=True, text=True, timeout=t, env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
    except subprocess.TimeoutExpired: return False, 'timeout'
    return r.returncode == 0, (r.stdout + r.stderr[-1500:]).strip()
SANO = ['-O1', *b1.SAN]
def world(tmp):
    if 'san' not in WORLDS:
        objs = kit_objs(tmp / 'kit-san', SANO); d = tree_copy(tmp / 'san'); e = build(d, SANO, objs); need(not e, f'does not compile: {e}'); WORLDS['san'] = (d, objs)
    return WORLDS['san']
def same(tmp):
    d, _ = world(tmp)
    with ThreadPoolExecutor(at_once(12)) as p: res = list(p.map(lambda s: run(d, 'random', s, STEPS), range(1, SEEDS + 1)))
    for ok, out in res: need(ok, 'same: ' + out)
    return '\n'.join(o for _, o in res) + f'\nPASS same: {SEEDS * STEPS} random steps, old and new code give the same answers, page tables and TLB orders (ASan, UBSan)'
def faults(tmp):
    ok, out = run(world(tmp)[0], 'faults'); need(ok, 'faults: ' + out); return 'PASS faults: ' + out
def worst(tmp):
    objs = kit_objs(tmp / 'kit-fast', ['-O2']); d = tree_copy(tmp / 'fast'); e = build(d, ['-O2'], objs); need(not e, f'worst: {e}'); rows = []
    for n in (200000, 1000000, 2400000): ok, out = run(d, 'worst', n); need(ok, 'worst: ' + out); rows.append(out)
    return '\n'.join(rows) + '\nPASS worst (this PC, not the phone)'
def mut(tmp):
    objs = world(tmp)[1]
    def one(im):
        i, (what, a, b) = im; d = tree_copy(tmp / f'm{i}', (a, b)); e = build(d, SANO, objs)
        if e: return what, None, e
        ok = run(d, 'faults', t=120)[0] and all(run(d, 'random', s, 12000, t=120)[0] for s in (1, 2, 3)); shutil.rmtree(d); return what, ok, ''
    with ThreadPoolExecutor(at_once(8)) as p: res = list(p.map(one, enumerate(MUTANTS)))
    for what, ok, e in res: need(ok is not None, f'mutant "{what}" does not compile: {e}')
    alive = [w for w, ok, _ in res if ok]; need(not alive, f'mutants survived: {alive}')
    return f'PASS mutants: {len(MUTANTS)}/{len(MUTANTS)} caught'
def old(tmp):
    rows = []; kit = tmp / 'kit-tests'; kit.mkdir()
    # Linux's own functions as the reference (made by UniXNU's scripts/check-smmu4k-*.py from pinned files, checksums checked: .scratch/gpu-src/linux-smmu)
    oracle = [SMMU.parent / 'linux-smmu/root/build' / f for f in ('arm-smmu-4k-permissions/original-permissions.c', 'arm-smmu-4k-context/source-oracle.c', 'arm-smmu-4k-program/source-registers.c', 'arm-smmu-4k-streams/original-streams.c')]
    need(all(o.is_file() for o in oracle), 'the Linux reference files are missing: .scratch/gpu-src/linux-smmu')
    # The register access file is ARM only; as the driver's own host script does, the barrier becomes a compiler fence.
    mmio = b1.re.sub(r'(?ms)^#if !defined\(__aarch64__\).*?^#endif\n', '', (SMMU / 'ArmSmmu4KMmio.c').read_text()); (kit / 'mmio.c').write_text(b1.host(mmio))
    def kit_test(c):
        exe = kit / c.stem; p = subprocess.run(['cc', '-std=gnu11', '-w', *SANO, '-Wl,--allow-multiple-definition', '-DSOURCE_ORACLE', '-I', SMMU, c, *KIT_C, kit / 'mmio.c', *oracle, '-o', exe], capture_output=True, text=True)
        if p.returncode: return c.stem, False, p.stderr[-1500:]
        r = subprocess.run([exe], capture_output=True, text=True, timeout=600); return c.stem, r.returncode == 0, (r.stdout + r.stderr)[-600:].strip()
    with ThreadPoolExecutor(at_once(8)) as p:
        for n, ok, out in p.map(kit_test, sorted(SMMU.glob('test_*.c'))): need(ok, f'page-table kit {n}: {out}'); rows.append(n)
    objs = world(tmp)[1]; mem = [VM, 'NativeAdrenoMemory.cpp', 'NativeAdrenoSmmuMemory.cpp']
    drv = b1.driver_objs(tmp)
    names = ['test_vm', 'test_vm_alias', 'test_smmu_memory', 'test_memory', 'test_system_memory', 'test_pool']
    client = ['test_userclient', 'test_bo_live', 'test_submit', 'test_hang', 'test_sink', 'test_reset']
    def small(x):
        n, on = x; d = tree_copy(tmp / f'o-{n}-{on}', on=on)
        if n == 'test_memory':   # one line expects the 256 MiB limit the driver no longer has: it fails on every driver since then, gr2e's too
            f = d / 'tests/test_memory.cpp'; a = 'CHECK(memory.allocate(4096,32,false,256u*1024u*1024u+1)==kIOReturnBadArgument);'; t = f.read_text(); need(t.count(a) == 1, 'test_memory: its old line'); f.write_text(t.replace(a, ''))
        e = ''
        for srcs in (mem, mem[1:], mem[1:2], []):   # a test links as much of the driver as it has stand-ins for
            now = build(d, SANO, objs, n, srcs); e = e or now
            if not now: e = None; break
        return (n, on, False, e) if e else (n, on, *run(d, test=n))
    def big(x):
        n, on = x; a = 'volatile uint32_t native_adreno_vm_tree;'; ok, out = b1.driver_run(tmp, f'{n}-{on}', n, drv, (VM, a, a[:-1] + ('=1;' if on else '=0;')))
        return n, on, ok, out
    with ThreadPoolExecutor(at_once(8)) as p: res = [*p.map(small, [(n, on) for n in names for on in (False, True)]), *p.map(big, [(n, on) for n in client for on in (False, True)])]
    for n, on, ok, out in res: need(ok, f'{n}, tree {"on" if on else "off"}: {out}')
    return f'PASS earlier tests: page-table kit {len(rows)} ({", ".join(rows)}); driver, switch off and on: {", ".join(names + client)} (test_memory without its outdated 256 MiB line)'
ROW = r'''#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "NativeGOPPresent.h"
#define CHECK(x) do {if (!(x)) {printf("line %d: %s\n", __LINE__, #x); return 1;}} while (0)
int main(void) {
    NveCount a = {100, 5000, 40, 90, 6000, 7, 0}, b = {372, 9000, 623, 362, 12000, 7, 0}, m; char r[320];
    CHECK(nve_row(r, sizeof r, 628000, 5000, 1, &a, &b, 90) > 0); puts(r);
    CHECK(strstr(r, "272 GPU buffers freed (583 MiB), total 4000 us, longest 90 us; free calls 272 held the driver lock 6000 us; tree on, address spaces 7; verdict 1"));
    CHECK(nve_verdict(0, &b) == 0); b.bad = 1; CHECK(nve_verdict(1, &b) == -884 && nve_verdict(0, &b) == -884); b.bad = 0; b.spaces = 0; CHECK(nve_verdict(1, &b) == 0);
    memset(&m, 0xff, sizeof m); const NveCount z = {0}; CHECK(nve_row(r, sizeof r, ~0ull, ~0u, 0, &z, &m, ~0ull) > 0);   /* the longest row fits */
    CHECK(nve_row(r, 60, 1, 1, 1, &a, &b, 1) == -1);
    return 0;
}'''
def board(tmp):
    d = tmp / 'row'; d.mkdir(); (d / 't.c').write_text(ROW)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Wno-unused', *b1.SAN, '-I', b1.NMD, d / 't.c', '-o', d / 't'], check=True)
    r = subprocess.run([d / 't'], capture_output=True, text=True); need(r.returncode == 0, 'row: ' + r.stdout + r.stderr[-600:])
    probe, disp = (KIT / 'AmethystGpuCxProbe.cpp').read_text(), (b1.NMD / 'NativeLegacyDisplay.cpp').read_text(); vm = (ADRENO / VM).read_text()
    at = probe.index('native_adreno_vm_tree = on;'); need(at < probe.index('context = new NativeAdrenoGpuContext;') and probe.count('native_adreno_vm_tree = on;') == 1, 'the switch is set after the first address space')
    need(disp.count('freeRow(&freed,now,from);') == 1 and disp.index('if(now-from<5000000)continue;') < disp.index('freeRow(&freed,now,from);'), 'the row is not one per 5 s')
    # nothing lets the memory go before the page tables and the TLB are done with it
    u = vm[vm.index('IOReturn NativeAdrenoVm::unmap('):]; u = u[:u.index('\n}\n')]
    order = [u.index(x) for x in ('nodeAt(record->iova)!=node', 'stage(*record,ranges_);', 'ArmSmmu4KLiveUpdateContextBatch(', 'if(status)return fail(status);\n    clock.lap(1,3);', 'unlink(node)', 'retireAfterQuiescence()')]
    need(order == sorted(order), f'unmap order {order}')
    # run-archive.py: every way to fail is loud, has an exit code, and leaves no .ok
    arc, out = tmp / 'a.a', []
    def go(name, body):
        b = tmp / f'{name}.py'; b.write_text(body); q = subprocess.run([sys.executable, KIT / 'run-archive.py', b, tmp / f'{name}.log'], capture_output=True, text=True, env=dict(os.environ, AMETHYST_ARCHIVE=str(arc)))
        return q.returncode, q.stderr, Path(str(arc) + '.ok').is_file()
    write = f"from pathlib import Path; Path({str(arc)!r}).write_text('x' * 9)\n"
    c, e, ok = go('good', write); need(c == 0 and ok, f'run-archive good: {c} {e}')
    c, e, ok = go('stopped', "raise SystemExit('source proof failed: x')"); need(c == 1 and 'ARCHIVE BUILD FAILED' in e and 'source proof failed: x' in e and not ok, 'run-archive: a stopped builder is not loud')
    c, e, ok = go('nothing', 'pass'); need(c == 1 and 'wrote no archive' in e and not ok, 'run-archive: an old archive passes')
    c, e, ok = go('late', write + 'raise SystemExit(3)'); need(c == 3 and not ok, 'run-archive: a failure after the archive is lost')
    # the patch order check: sp2-ask after W5c is fine, an unknown patch, a wrong place or no W5c is not
    src = (KIT / 'build-gpu-g8b3.py').read_text(); fn = src[src.index('AFTER_W5C = ['):src.index("H1D = os.environ.get('AMETHYST_H1D')")]
    s = (b1.REPO / 'patches/xnu/series').read_text().rstrip(); s = s[:s.index('\namethyst-w5c.patch')]; w = '\namethyst-w5c.patch'; ask = '\namethyst-sp2-ask.patch'
    def order_ok(text):
        class P:
            def __truediv__(self, _): return self
            def read_text(self): return text
        env = dict(os=type('o', (), {'environ': {'AMETHYST_W5C': '1'}}), DEV=P(), G8D2=True, G8C2=True); exec(fn, env)
        try: return env['series_text']()
        except SystemExit as x: return x
    good = order_ok(s + w + '\n'); need(isinstance(good, str) and 'w5c' not in good and order_ok(s + w + ask + '\n') == good, 'the patch order check refuses sp2-ask')
    for bad in (s + w + '\namethyst-new.patch\n', s + ask + w + '\n', s + '\n', s + w + ask + ask + '\n'): need(isinstance(order_ok(bad), SystemExit), f'the patch order check takes {bad[-60:]!r}')
    return 'PASS board: ' + r.stdout.strip() + '\nPASS board: switch before the first address space, one row per 5 s, memory last in every free, run-archive.py loud in 3 of 3 failures, patch order 2 right and 4 wrong'
def main():
    todo = {'same': same, 'faults': faults, 'worst': worst, 'mut': mut, 'board': board, 'old': old}
    if not sys.argv[1:]:   # all: the independent parts at the same time, then the timing alone
        with ThreadPoolExecutor(at_once(3)) as p: res = list(p.map(lambda a: subprocess.run([sys.executable, __file__, *a], capture_output=True, text=True), (['same', 'board'], ['faults', 'mut'], ['old'])))
        for r in res: print(r.stdout + r.stderr, end='', flush=True)
        need(not any(r.returncode for r in res), 'vm-tree: a part failed'); sys.argv.append('worst')
    with tempfile.TemporaryDirectory(prefix='vm-tree-', dir=os.environ.get('AMETHYST_SCRATCH')) as t:
        for w in sys.argv[1:] or list(todo): need(w in todo, f'unknown part {w}'); print(todo[w](Path(t)), flush=True)
if __name__ == '__main__': main()
