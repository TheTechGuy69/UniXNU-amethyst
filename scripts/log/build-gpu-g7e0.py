#!/usr/bin/env python3
"""G7e-0 (PLAN-gpu-G7e.md section 3): G7d-3's archive with NativeAdreno 26c1da7 (the Metal add-on's pin) in place of 5e2b23e; nothing else.

1. The tree .scratch/gpu-src/NativeAdreno-26c1da7 must equal `git archive 26c1da7` of drivers/Adreno740 byte for byte (fatal), and differ from the
   5e2b23e tree in exactly NativeAdrenoABI.h, NativeAdrenoUserClient.cpp and NativeAdrenoUserClient.h (fatal).
2. build-gpu-g7d3.py runs unchanged with AMETHYST_ADRENO_SRC=NativeAdreno-26c1da7 AMETHYST_GPU_STAGE=g7e0: every G7d-3 check (chain test
   --no-cache included) against the new driver, into gpu-g7e0-build/libAmethystGpuG7e0.a."""
import filecmp, os, subprocess, sys, tarfile, tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
PROJECT = KIT.parents[2]
REV = '26c1da780d602c7bfe2fcd62bff41f9009ead6a3'
TREE = PROJECT / '.scratch/gpu-src/NativeAdreno-26c1da7'
OLD = PROJECT / '.scratch/gpu-src/NativeAdreno'
REPO = KIT.parents[1] / 'drivers/Adreno740'
EXPECTED_DIFF = {'NativeAdrenoABI.h', 'NativeAdrenoUserClient.cpp', 'NativeAdrenoUserClient.h'}


def tree_diff(a, b):
    c = filecmp.dircmp(a, b, ignore=[])
    out = set()
    def walk(c, rel):
        for n in c.left_only + c.right_only + c.diff_files + c.funny_files: out.add(rel + n)
        for n, sub in c.subdirs.items(): walk(sub, rel + n + '/')
    walk(c, '')
    # dircmp compares by stat signature first; force a content compare of every common file
    for root, _, files in os.walk(a):
        for f in files:
            pa = Path(root) / f; rel = str(pa.relative_to(a)); pb = Path(b) / rel
            if pb.exists() and not filecmp.cmp(pa, pb, shallow=False): out.add(rel)
    return out


def main(stage='g7e0'):   # G7e-1: build-gpu-g7e1.py calls main('g7e1'): the same tree checks, then the g7e1 stage
    if subprocess.run(['git', '-C', REPO, 'rev-parse', f'{REV}^{{commit}}'], capture_output=True, text=True).stdout.strip() != REV:
        raise SystemExit(f'{REPO}: no commit {REV}')
    with tempfile.TemporaryDirectory() as tmp:
        tar = Path(tmp) / 'a.tar'
        subprocess.run(['git', '-C', REPO, 'archive', '-o', tar, REV], check=True)
        with tarfile.open(tar) as t: t.extractall(Path(tmp) / 'x', filter='data')
        d = tree_diff(Path(tmp) / 'x', TREE)
        if d: raise SystemExit(f'{TREE} differs from git archive {REV[:7]}: {sorted(d)}')
    d = tree_diff(OLD, TREE)
    if d != EXPECTED_DIFF: raise SystemExit(f'5e2b23e -> 26c1da7 tree difference {sorted(d)}, expected {sorted(EXPECTED_DIFF)}')
    print(f'PASS tree: {TREE.name} = git archive {REV[:7]}; vs 5e2b23e only {sorted(d)}', flush=True)
    env = dict(os.environ, AMETHYST_ADRENO_SRC=TREE.name, AMETHYST_GPU_STAGE=stage)
    sys.exit(subprocess.run([sys.executable, KIT / 'build-gpu-g7d3.py'], env=env).returncode)


if __name__ == '__main__':
    main()
