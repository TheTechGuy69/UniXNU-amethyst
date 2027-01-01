#!/usr/bin/env python3
"""G7f-2k (PLAN-gpu-G7f.md sections 56-57): G7f-2j's GPU archive (NativeAdreno fe5f340, amethyst-gpu-clients=8, exit watch) + the closed-client
buffer log (g7f2k close lines: a closed client's row live KiB at the close and 5 s later; host test check-gpu-g7f2k.c). The icon logs are kernel
patches (patches/xnu/amethyst-icon-watch.patch, amethyst-exc-log bits 2 and 4), not in this archive."""
import importlib.util
import os
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
HOME = Path.home()
PROJECT = KIT.parents[2]
PIN = KIT / 'gpu-g7f2k-pin.txt'                    # one line: the full NativeAdreno commit
REPO = KIT.parents[1] / 'drivers/Adreno740'
OLD = PROJECT / '.scratch/gpu-src/NativeAdreno-e999be7'
EXPECTED_DIFF = {'NativeAdrenoPublish.cpp'}
# G8b-1 (PLAN-gpu-G8 §13.7, build-gpu-g8b1.py sets AMETHYST_G8B1=1): the same archive from NativeAdreno 8f2d1fa = fe5f340 + the KB-1 status
# log and the b0 FAR buffer lookup; only these files may differ from fe5f340.
# G8b-2 (§13.8, build-gpu-g8b2.py sets AMETHYST_G8B2=1): NativeAdreno 25a3360 = 60f96ee + status rows from the first call (last call time,
# timeout selector) and the FAR record's FSR/FAR.
# G8b-3 (§13.11, build-gpu-g8b3.py sets AMETHYST_G8B3=1 with AMETHYST_G8B2=1: the same add-on): NativeAdreno 1987fd4 = 25a3360 + busy instead
# of a timeout for the table switch (bounded, reservation), busy per connection.
if os.environ.get('AMETHYST_G8B3') == '1':
    # G8b-3b (AMETHYST_G8B3B=1 too): NativeAdreno cbebefd = 1987fd4 + backboardd never yields; the same files differ from 25a3360.
    # G8b-4 (AMETHYST_G8B4=1 too): + NativeAdrenoTurn.h (turns: quantum, the display first, fair bound; switch cost, queue snapshot).
    PIN = KIT / ('gpu-g9a-pin.txt' if os.environ.get('AMETHYST_G9A') == '1' else 'gpu-gr2f-pin.txt' if os.environ.get('AMETHYST_GR2F') == '1' else 'gpu-gr2c-pin.txt' if os.environ.get('AMETHYST_GR2C') == '1' else 'gpu-gr2b-pin.txt' if os.environ.get('AMETHYST_GR2B') == '1' else 'gpu-gr2-pin.txt' if os.environ.get('AMETHYST_GR2') == '1' else 'gpu-gr1b-pin.txt' if os.environ.get('AMETHYST_GR1B') == '1' else 'gpu-gr1a2-pin.txt' if os.environ.get('AMETHYST_GR1A2') == '1' else 'gpu-gr1a-pin.txt' if os.environ.get('AMETHYST_GR1A') == '1' else 'gpu-g8b5-pin.txt' if os.environ.get('AMETHYST_G8B5') == '1' else 'gpu-g8b4-pin.txt' if os.environ.get('AMETHYST_G8B4') == '1' else 'gpu-g8b3b-pin.txt' if os.environ.get('AMETHYST_G8B3B') == '1' else 'gpu-g8b3-pin.txt')
    OLD = PROJECT / '.scratch/gpu-src/NativeAdreno-25a3360'
    EXPECTED_DIFF = {'NativeAdrenoBusy.h', 'NativeAdrenoDiag.h', 'NativeAdrenoRing.cpp', 'NativeAdrenoRing.h', 'NativeAdrenoStatusLog.h', 'NativeAdrenoSubmit.cpp',
                     'NativeAdrenoSubmit.h'} | ({'NativeAdrenoTurn.h'} if os.environ.get('AMETHYST_G8B4') == '1' else set()) \
        | ({'NativeAdrenoGmuContext.h', 'NativeAdrenoGpuContext.h', 'NativeAdrenoPublish.cpp', 'NativeAdrenoSmmuContext.cpp', 'NativeAdrenoSmmuContext.h'}
           if os.environ.get('AMETHYST_GR1A') == '1' else set()) \
        | ({'NativeAdrenoSink.h', 'NativeAdrenoUserClient.cpp', 'NativeAdrenoUserClient.h', 'tests/test_sink.cpp', 'tests/sink_stubs.cpp', 'tests/sink_host.h'}
           if os.environ.get('AMETHYST_GR1A2') == '1' else set()) \
        | ({'NativeAdrenoHang.h', 'NativeAdrenoVm.h', 'tests/test_hang.cpp'}   # GR-1b: + the hang recovery (alive job, ban, injection)
           if os.environ.get('AMETHYST_GR1B') == '1' else set()) \
        | ({'NativeAdrenoCapture.h', 'tests/test_capture.cpp', 'tests/test_submit.cpp', 'tests/test_userclient.cpp'}   # GR-2 boot 1: + the hang capture, killed count, shadow rule
           if os.environ.get('AMETHYST_GR2') == '1' else set()) \
        | ({'NativeAdrenoVm.cpp', 'tests/test_vm_tree.cpp', 'NativeAdrenoFault.h', 'tests/test_fault.cpp'} if os.environ.get('AMETHYST_GR2F') == '1' else set()) \
        | ({'NativeAdrenoMapHere.h', 'NativeAdrenoPluginChoice.h', 'tests/test_map_here.cpp', 'tests/test_plugin_choice.cpp', 'NativeAdrenoShaderLog.h', 'tests/test_shader_log.cpp', 'NativeAdrenoLongWait.h'} if os.environ.get('AMETHYST_G9A') == '1' else set()) \
        | ({'tests/test_reset.cpp'} if os.environ.get('AMETHYST_GR2C') == '1' else set())   # gr2c: + the reset before every job. GR-1a: NativeAdreno 2f89fed = ba74198 + the planned restart, the SMMU reprogram; GR-1a2: 243d3f5 = 2f89fed + the sink after a failed reset
elif os.environ.get('AMETHYST_G8B2') == '1':
    PIN = KIT / 'gpu-g8b2-pin.txt'
    OLD = PROJECT / '.scratch/gpu-src/NativeAdreno-60f96ee'
    EXPECTED_DIFF = {'NativeAdrenoDiag.h', 'NativeAdrenoStatusLog.h', 'NativeAdrenoSubmit.cpp'}
elif os.environ.get('AMETHYST_G8B1') == '1':
    PIN = KIT / 'gpu-g8b1-pin.txt'
    OLD = PROJECT / '.scratch/gpu-src/NativeAdreno-fe5f340'
    EXPECTED_DIFF = {'NativeAdrenoDiag.h', 'NativeAdrenoPublish.cpp', 'NativeAdrenoStatusLog.h', 'NativeAdrenoSubmit.cpp', 'NativeAdrenoVm.cpp', 'NativeAdrenoVm.h'}

# G8b-2: AmethystGpuG7d.h carries the G8b-2 run's NativeAdrenoMetal CDHash, so the trust check is against that pair (PINS_G8B2).
ADDON, TRUST_ENV = HOME / 'unixnu/gpu-addon', dict(os.environ)
if os.environ.get('AMETHYST_GR2D') == '1':   # gr2d: g8d2's plugin with the A810's own vertex buffer sizes in Turnip (CI 51958551236)
    ADDON, TRUST_ENV['AMETHYST_TRUST_BASE'] = HOME / 'unixnu/gpu-addon-gr2d', 'gr2d'
elif os.environ.get('AMETHYST_G8D2') == '1':   # G8d boot 2: the g8d2 run's plugin (CI 50611368170)
    ADDON, TRUST_ENV['AMETHYST_TRUST_BASE'] = HOME / 'unixnu/gpu-addon-g8d2', 'g8d2'
elif os.environ.get('AMETHYST_G8D') == '1':   # G8d: the G8d run's plugin (AG7H_METAL 63c4b270)
    ADDON, TRUST_ENV['AMETHYST_TRUST_BASE'] = HOME / 'unixnu/gpu-addon-g8d', 'g8d'
elif os.environ.get('AMETHYST_G8B2') == '1':
    ADDON, TRUST_ENV['AMETHYST_TRUST_BASE'] = HOME / 'unixnu/gpu-addon-g8b2', 'g8b2'
r = subprocess.run([sys.executable, '-I', KIT / 'check-owner-trust.py', ADDON / 'asteroids-metal.addon',
                    ADDON / 'owner-trust.bundle', HOME / 'unixnu/UniXNU/build/original-static-system-trust/original-static-system.bundle'], env=TRUST_ENV)
if r.returncode: raise SystemExit('check-owner-trust failed: no archive')
spec = importlib.util.spec_from_file_location('build_gpu_g7e0', KIT / 'build-gpu-g7e0.py')
g7e0 = importlib.util.module_from_spec(spec); spec.loader.exec_module(g7e0)

REV = PIN.read_text().strip()
if len(REV) != 40: raise SystemExit(f'{PIN}: not a full commit')
TREE = PROJECT / f'.scratch/gpu-src/NativeAdreno-{REV[:7]}'
if subprocess.run(['git', '-C', REPO, 'rev-parse', f'{REV}^{{commit}}'], capture_output=True, text=True).stdout.strip() != REV:
    raise SystemExit(f'{REPO}: no commit {REV}')
with tempfile.TemporaryDirectory() as tmp:
    tar = Path(tmp) / 'a.tar'
    subprocess.run(['git', '-C', REPO, 'archive', '-o', tar, REV], check=True)
    with tarfile.open(tar) as t: t.extractall(Path(tmp) / 'x', filter='data')
    d = g7e0.tree_diff(Path(tmp) / 'x', TREE)
    if d: raise SystemExit(f'{TREE} differs from git archive {REV[:7]}: {sorted(d)}')
d = g7e0.tree_diff(OLD, TREE)
if d != EXPECTED_DIFF: raise SystemExit(f'{OLD.name} -> {REV[:7]} tree difference {sorted(d)}, expected {sorted(EXPECTED_DIFF)}')
print(f'PASS tree: {TREE.name} = git archive {REV[:7]}; vs {OLD.name} only {sorted(d)}', flush=True)
spec_cg = importlib.util.spec_from_file_location('compile_gpu', KIT / 'compile-gpu.py')
cg = importlib.util.module_from_spec(spec_cg); spec_cg.loader.exec_module(cg)
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'check-gpu-g7f2e'
    subprocess.run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-sign-compare', '-DSHENG_GMU_HOST_TEST=1',
                    '-I', KIT, '-I', cg.SOC, '-I', cg.GEN, '-I', cg.HFI, KIT / 'check-gpu-g7f2e.c', '-o', exe], check=True)
    print(subprocess.run([exe], check=True, capture_output=True, text=True).stdout.strip(), flush=True)
    exe2 = Path(tmp) / 'check-gpu-g7f2d'
    subprocess.run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-I', KIT, KIT / 'check-gpu-g7f2d.c', '-o', exe2], check=True)
    print(subprocess.run([exe2], check=True, capture_output=True, text=True).stdout.strip(), flush=True)
    exe3 = Path(tmp) / 'check-gpu-g7f2k'
    subprocess.run(['cc', '-Wall', '-Wextra', '-Wno-unused-function', '-I', KIT, KIT / 'check-gpu-g7f2k.c', '-o', exe3], check=True)
    print(subprocess.run([exe3], check=True, capture_output=True, text=True).stdout.strip(), flush=True)
OUT_STAGE = os.environ.get('AMETHYST_GPU_OUT_STAGE', 'g7f2k')   # W3: 'w3' = the same archive from the W3 sources (thermal guard, log diet) into gpu-w3-build
if OUT_STAGE not in ('g7f2k', 'w3'): raise SystemExit(f'AMETHYST_GPU_OUT_STAGE {OUT_STAGE}: g7f2k or w3')
env = dict(os.environ, AMETHYST_ADRENO_SRC=TREE.name, AMETHYST_GPU_STAGE=OUT_STAGE)
rc = subprocess.run([sys.executable, KIT / 'build-gpu-g7d3.py'], env=env).returncode
if rc: sys.exit(rc)
ARCHIVE = KIT / f'gpu-{OUT_STAGE}-build/libAmethystGpu{OUT_STAGE.capitalize()}.a'
exported = set(subprocess.run(['llvm-nm', '-g', '--defined-only', '-j', ARCHIVE], capture_output=True, text=True, check=True).stdout.split())
missing = sorted({'_native_adreno_fences', '_native_adreno_fences_detail'} - exported)
if missing: raise SystemExit(f'{ARCHIVE.name}: no {missing}: the display copy would not wait')
print(f'PASS exports: {ARCHIVE.name} defines _native_adreno_fences, _native_adreno_fences_detail', flush=True)
nm = subprocess.run(['llvm-nm', '-g', '--defined-only', '-j', ARCHIVE], capture_output=True, text=True, check=True).stdout.split()
if '_amethyst_dram_survey' not in nm: raise SystemExit(f'{ARCHIVE.name}: no amethyst_dram_survey: the survey would not run')
print(f'PASS survey: {ARCHIVE.name} defines _amethyst_dram_survey (gated by amethyst-dram-map=1)', flush=True)
if not {'_native_adreno_map_outer', '_native_adreno_map_slow_ms'} <= set(nm): raise SystemExit(f'{ARCHIVE.name}: no G7f-2a map counters')
print(f'PASS g7f2a: {ARCHIVE.name} defines _native_adreno_map_outer, _native_adreno_map_slow_ms', flush=True)
if '_native_adreno_metal_row_count' not in nm: raise SystemExit(f'{ARCHIVE.name}: no native_adreno_metal_row_count: the blur rows 48..63 would not be kept')
print(f'PASS g7f2b: {ARCHIVE.name} defines _native_adreno_metal_row_count (64 telemetry rows)', flush=True)
if '_amethyst_gpu_g7e_drop' not in nm: raise SystemExit(f'{ARCHIVE.name}: no amethyst_gpu_g7e_drop: the 70 C re-vote is missing')
print(f'PASS g7f2e: {ARCHIVE.name} defines _amethyst_gpu_g7e_drop (the 70 C level-1 re-vote)', flush=True)
if '_amethyst_gpu_g7f2k_closes' not in nm: raise SystemExit(f'{ARCHIVE.name}: no amethyst_gpu_g7f2k_closes: the closed-client buffer log is missing')
print(f'PASS g7f2k: {ARCHIVE.name} defines _amethyst_gpu_g7f2k_closes (closed-client buffer log)', flush=True)
if os.environ.get('AMETHYST_G8B2') == '1':
    want = {'_native_adreno_status_log', '_native_adreno_far_buffer', '_native_adreno_vm_owner', '_amethyst_g8b_status', '_amethyst_g8b_frozen'}
    if not want <= set(nm): raise SystemExit(f'{ARCHIVE.name}: G8b-2 symbols missing: {sorted(want - set(nm))}')
    print(f'PASS g8b2: {ARCHIVE.name} defines the status log, the FAR record, the owner lookup, the g8b printer and the -816 second', flush=True)
elif os.environ.get('AMETHYST_G8B1') == '1':
    want = {'_native_adreno_status_log', '_native_adreno_far_buffer', '_native_adreno_vm_owner', '_amethyst_g8b_status'}
    if not want <= set(nm): raise SystemExit(f'{ARCHIVE.name}: G8b-1 probe symbols missing: {sorted(want - set(nm))}')
    print(f'PASS g8b1: {ARCHIVE.name} defines the status log, the FAR buffer record, the address-space owner and the g8b printer', flush=True)
