#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9a-wait (owner 2026-12-31): the -886 rule's counter sees the first frame NativeMetal finishes, also a late one, with no Turnip anywhere. PC only.
The whole way is real code: the shipped NativeMetal (pin and patches of nativemetal_source.py), our accelerator, the display's hand-off, the plugin choice.
usage: check-g9a-frame.py [--driver FOLDER] [--nativemetal CLONE]"""
import subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent; R = KIT.parents[1]; D = R / 'drivers/Adreno740'; G = R / 'drivers/NativeMobileDisplay'; CLONE = Path.home() / 'unixnu/g9-0/NativeMetal'
if '--driver' in sys.argv: D = Path(sys.argv[sys.argv.index('--driver') + 1])
if '--nativemetal' in sys.argv: CLONE = Path(sys.argv[sys.argv.index('--nativemetal') + 1])
sys.path.insert(0, str(R / 'scripts')); import nativemetal_source as nm
CASES = ('good', 'late', 'broken', 'never', 'other')
MUTS = [('the old counter: late frames are not seen', 'AmethystGpuPlugin.h', 'AGN_CLASS, &native_gop_gpu_last_done', 'AGN_CLASS, &native_gop_gpu_completions'), ('30 s', 'NativeAdrenoPluginChoice.h', 'NPC_FRAME_MS=90000', 'NPC_FRAME_MS=30000'),
        ('the counter is not published', 'gop1.inc', 'native_gop_gpu_last_done=st.last_done;', ''), ('a failed copy counts', 'NativeGOPSwap.h', 'if (!status) s->last_done = done.sequence;', 's->last_done = done.sequence;'),
        ('the completion is not forwarded', 'tunnel.inc', 'method<=NativeAdrenoHandoffLast', 'method<NativeAdrenoHandoffLast'), ('NativeMetal reports every frame as failed', 'nm.inc', 'ok ? 0u : kIOReturnErrorValue', 'kIOReturnErrorValue'),
        ('NativeMetal reports another frame', 'nm.inc', 'Complete done = {swap.sequence,', 'Complete done = {swap.sequence + 1,'), ('anybody may finish frames', 'NativeGOPGate.h', 'return ngg_is_grant(name);}\n#endif', 'return 1;}\n#endif')]
def need(ok, what):
    if not ok: raise SystemExit(f'check-g9a-frame: FAIL {what}')
def cut(t, a, z, what):
    need(t.count(a) == 1 and z in t[t.index(a):], f'{what} is not where it was'); return t[t.index(a):t.index(z, t.index(a))]
def files(tree):
    s = (tree / 'objc/NativeAdrenoMetalV2/NMV2ScanoutServer.h').read_text(); p = (D / 'NativeAdrenoPublish.cpp').read_text(); g = (G / 'NativeGOPPresenter.cpp').read_text()
    ext = cut(p, '    if(arguments && arguments->structureInput && arguments->structureInputSize>=8 &&', '    native_adreno_metal_diag.ext_selector=selector;', 'the tunnel')
    run = cut(p, '    if(method>=NativeAdrenoHandoffBase && method<=NativeAdrenoHandoffLast)', '    if(method==NativeAdrenoExportMethod)', 'the forwarding')
    wire = cut(s, "// NativeGOPWire.h (the display driver's wire records).", 'static os_log_t scanoutLog()', "NativeMetal's records and Link")
    serve = cut(s, '    bool serveOne(uint64_t timeoutMs) {', '    uint64_t refused() const', 'serveOne'); go = cut(s, '    bool goOn(uint32_t status) {', '    static uint32_t ticksToUs', 'goOn')
    need('AnswerRule rule_{true};' in s and 'while (server.serveOne(500))' in s and 'strcmp(name, "backboardd") != 0' in s, "NativeMetal's display thread")
    return {'nm.inc': 'namespace nm_v2_scanout {\n' + wire + 'enum : uint32_t {kMarkFirstFrame};\nstruct Server {\n    struct {void mark(uint32_t) {}} reporter_; Link link_; uint64_t frames_ = 0, failures_ = 0, lastTicks_ = 0; AnswerRule rule_{true};\n    bool copy(const Swap &);\n' + go + serve + '};\n}\n',
            'NMV2ScanoutAnswer.h': (tree / 'objc/NativeAdrenoMetalV2/NMV2ScanoutAnswer.h').read_text(),
            'tunnel.inc': cut(p, 'enum : UInt32 {NativeAdrenoPluginOpenType=', '\n', 'the magic') + '\n' + cut(p, 'enum : UInt32 {NativeAdrenoHandoffBase=', '/* Open type 0x4148', 'the hand-off numbers') + 'enum : uint32_t {NativeAdrenoMethodShaderNote=0x4d42};\n'
            '    IOReturn run(uint32_t method,const void *input,size_t input_size,void *output,size_t output_size) {\n' + run + '        return kIOReturnUnsupported;\n    }\n    IOReturn call(IOExternalMethodArguments *arguments) {\n' + ext + '        return kIOReturnUnsupported;\n    }\n',
            'gop1.inc': cut(g, 'void NativeGOPPresenter::publish() {', '// The client went away with a frame outstanding', 'publish to completeSwap'), 'gop2.inc': cut(g, 'IOReturn NativeGOPPresenter::handoffCall(', '// The scanout as a writable', 'handoffCall'),
            'driver.inc': cut(p, 'static NativeAdrenoPluginChoice gPlugin;', '/* g9a: the shaders NativeMetal compiled itself', 'the plugin choice'),
            **{n: (G / n).read_text() for n in ('NativeGOPSwap.h', 'NativeGOPGate.h')}, 'NativeAdrenoPluginChoice.h': (D / 'NativeAdrenoPluginChoice.h').read_text(), 'AmethystGpuPlugin.h': (KIT / 'AmethystGpuPlugin.h').read_text(), 'm.cpp': (KIT / 'check-g9a-frame.cpp').read_text()}
def run(x):
    d, name, have, mut = x; d.mkdir(); have = dict(have)
    if mut: need(have[mut[0]].count(mut[1]) == 1, f'{name}: text not found once'); have[mut[0]] = have[mut[0]].replace(mut[1], mut[2])
    for f, t in have.items(): (d / f).write_text(t)
    c = subprocess.run(['clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Wno-unused', '-Wno-unused-parameter', '-Wno-missing-field-initializers', '-Wno-pointer-bool-conversion', '-Wno-ignored-attributes', '-Wno-misleading-indentation', '-Werror', '-fsanitize=address,undefined', '-DAMETHYST_G8D=1', '-I.', f'-I{G}', f'-I{KIT}', 'm.cpp', '-o', 't'], cwd=d, capture_output=True, text=True)
    need(not c.returncode, f'{name}: does not compile: {c.stderr[-1800:]}'); res = []
    for n in CASES: r = subprocess.run(['./t', n], cwd=d, capture_output=True, text=True, timeout=120); res.append((n, r.returncode, (r.stdout + r.stderr).strip()))
    return name, res
if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='g9a-frame-') as t, ThreadPoolExecutor(3) as pool:
        t = Path(t); have = files(nm.export(CLONE, t / 'nm'))
        (_, real), *bad = pool.map(run, [(t / 'real', 'real', have, None)] + [(t / f'm{i}', n, have, (f, a, b)) for i, (n, f, a, b) in enumerate(MUTS)])
        for n, rc, o in real: need(not rc, f'{n}: {o[:1500]}'); print(f'PASS {n}: {o}')
        for n, res in bad: need(any(rc for _, rc, _ in res), f'planted bug not caught: {n}')
        print(f'PASS check-g9a-frame: the counter sees NativeMetal\'s own first frame, late ones too; planted bugs {len(MUTS)}/{len(MUTS)} caught')
