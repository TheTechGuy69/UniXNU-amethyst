#!/usr/bin/env python3
"""G7f-2a (PLAN-gpu-G7f.md section 39): the D0 archive (survey gated by amethyst-dram-map=1) on NativeAdreno e999be7: a map over a zombie waits
for the zombie's fence outside the connection lock and is refused only after 2 s (it was 500 ms inside the lock: the D0/D1a resprings).
The D0 builder's description follows; the tree checks are the same with 790834d as the old tree.
D0 (~/unixnu/PLAN-dram-map-D-2026-12-03.md sections 7-9): the G7f-1h archive (NativeAdreno 790834d, same tree checks) + AmethystDramSurvey.o,
the log-only memory survey gated by amethyst-dram-map=1. Below, G7f-1h's own description:
G7f-1h (PLAN-gpu-G7f.md section 32): G7f-1g + NativeAdreno 790834d (native_adreno_fences: the newest fence and the CP's fence word for the
display), with the display's CPU copy waiting for the swap's fence (drivers/NativeMobileDisplay, built by build-native-legacy-display.py). First
the pack-time trust check (check-owner-trust.py), then the tree checks:

1. The tree .scratch/gpu-src/NativeAdreno-<REV7> must equal `git archive REV` of drivers/Adreno740 byte for byte (fatal), and differ from the
   4cc9104 tree (G7f-1g) in exactly EXPECTED_DIFF (fatal).
2. build-gpu-g7d3.py with AMETHYST_ADRENO_SRC=NativeAdreno-<REV7> AMETHYST_GPU_STAGE=g7f1h into gpu-g7f1h-build/libAmethystGpuG7f1h.a.
3. The archive exports _native_adreno_fences and _native_adreno_fences_detail (the display links them weakly: a missing export would
   silently leave the copy unsynchronised)."""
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
PIN = KIT / 'gpu-g7f2a-pin.txt'                    # one line: the full NativeAdreno commit
REPO = KIT.parents[1] / 'drivers/Adreno740'
OLD = PROJECT / '.scratch/gpu-src/NativeAdreno-790834d'
EXPECTED_DIFF = {'NativeAdrenoPublish.cpp', 'NativeAdrenoUserClient.cpp', 'NativeAdrenoUserClient.h'}

r = subprocess.run([sys.executable, '-I', KIT / 'check-owner-trust.py', HOME / 'unixnu/gpu-addon/asteroids-metal.addon',
                    HOME / 'unixnu/gpu-addon/owner-trust.bundle', HOME / 'unixnu/UniXNU/build/original-static-system-trust/original-static-system.bundle'])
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
if d != EXPECTED_DIFF: raise SystemExit(f'790834d -> {REV[:7]} tree difference {sorted(d)}, expected {sorted(EXPECTED_DIFF)}')
print(f'PASS tree: {TREE.name} = git archive {REV[:7]}; vs 790834d only {sorted(d)}', flush=True)
env = dict(os.environ, AMETHYST_ADRENO_SRC=TREE.name, AMETHYST_GPU_STAGE='g7f2a')
rc = subprocess.run([sys.executable, KIT / 'build-gpu-g7d3.py'], env=env).returncode
if rc: sys.exit(rc)
ARCHIVE = KIT / 'gpu-g7f2a-build/libAmethystGpuG7f2a.a'
exported = set(subprocess.run(['llvm-nm', '-g', '--defined-only', '-j', ARCHIVE], capture_output=True, text=True, check=True).stdout.split())
missing = sorted({'_native_adreno_fences', '_native_adreno_fences_detail'} - exported)
if missing: raise SystemExit(f'{ARCHIVE.name}: no {missing}: the display copy would not wait')
print(f'PASS exports: {ARCHIVE.name} defines _native_adreno_fences, _native_adreno_fences_detail', flush=True)
nm = subprocess.run(['llvm-nm', '-g', '--defined-only', '-j', ARCHIVE], capture_output=True, text=True, check=True).stdout.split()
if '_amethyst_dram_survey' not in nm: raise SystemExit(f'{ARCHIVE.name}: no amethyst_dram_survey: the survey would not run')
print(f'PASS survey: {ARCHIVE.name} defines _amethyst_dram_survey (gated by amethyst-dram-map=1)', flush=True)
if not {'_native_adreno_map_outer', '_native_adreno_map_slow_ms'} <= set(nm): raise SystemExit(f'{ARCHIVE.name}: no G7f-2a map counters')
print(f'PASS g7f2a: {ARCHIVE.name} defines _native_adreno_map_outer, _native_adreno_map_slow_ms', flush=True)
