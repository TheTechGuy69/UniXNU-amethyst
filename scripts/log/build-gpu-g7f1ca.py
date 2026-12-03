#!/usr/bin/env python3
"""G7f-1c-a (PLAN-gpu-G7f.md section 18): G7f-1b + the NativeAdreno pin that never poisons the ring on a refused diagnostic read or bus drain and
counts a hang after 2 s without progress, the board's diagnostic read list (live hold only), the declined GBIF halt, the health line and verdict
-233 (ring dead). First the pack-time trust check (check-owner-trust.py), then the tree checks:

1. The tree .scratch/gpu-src/NativeAdreno-<REV7> must equal `git archive REV` of drivers/Adreno740 byte for byte (fatal), and differ from the
   26c1da7 tree (G7e-0 .. G7f-1b) in exactly EXPECTED_DIFF (fatal).
2. build-gpu-g7d3.py with AMETHYST_ADRENO_SRC=NativeAdreno-<REV7> AMETHYST_GPU_STAGE=g7f1ca into gpu-g7f1ca-build/libAmethystGpuG7f1ca.a."""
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
PIN = KIT / 'gpu-g7f1ca-pin.txt'                    # one line: the full NativeAdreno commit
REPO = KIT.parents[1] / 'drivers/Adreno740'
OLD = PROJECT / '.scratch/gpu-src/NativeAdreno-26c1da7'
EXPECTED_DIFF = {'NativeAdrenoPublish.cpp', 'NativeAdrenoRing.cpp', 'NativeAdrenoSubmit.cpp', 'NativeAdrenoSubmit.h',
                 'tests/XnuMemoryFixture.h', 'tests/test_submit.cpp'}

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
if d != EXPECTED_DIFF: raise SystemExit(f'26c1da7 -> {REV[:7]} tree difference {sorted(d)}, expected {sorted(EXPECTED_DIFF)}')
print(f'PASS tree: {TREE.name} = git archive {REV[:7]}; vs 26c1da7 only {sorted(d)}', flush=True)
env = dict(os.environ, AMETHYST_ADRENO_SRC=TREE.name, AMETHYST_GPU_STAGE='g7f1ca')
sys.exit(subprocess.run([sys.executable, KIT / 'build-gpu-g7d3.py'], env=env).returncode)
