#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""The pinned NativeMetal and the names of its iPadOS 17 bundle (PLAN-gpu-G9.md 12, 13), used by build-nativemetal.py (CI, macOS) and
scripts/log/check-nativemetal.py (PC). export(clone, target): the pinned commit's files with patches/nativemetal applied, nothing else."""
import subprocess
import sys
from pathlib import Path

REPOSITORY = 'https://github.com/IOS4Amethyst/NativeMetal.git'
COMMIT = '5fceae0be4abe1baabd7b59d9102b043e336e614'
MESA_COMMIT = '85fda3b36405bcaea8bffc64aa4f2651dc90770d'
MESA_TREE = 'b72ff1eb2138026ed6aba524770899faabf7d7c8'
BUNDLE = 'NativeMetal'            # AmethystGpuPlugin.h AGN_BUNDLE
CLASS = 'NativeMetalDevice'       # AmethystGpuPlugin.h AGN_CLASS
IDENTIFIER = 'org.rootstockos.NativeMetal'
PATCHES = Path(__file__).resolve().parents[1] / 'patches/nativemetal'


def patches():
    found = sorted(PATCHES.glob('*.patch'))
    if len(found) != 9: sys.exit(f"{PATCHES}: {len(found)} patches, expected 9")
    return found


def export(clone, target, without=None):   # without: the number of a patch to leave out (tests only)
    have = subprocess.run(['git', '-C', str(clone), 'rev-parse', f'{COMMIT}^{{commit}}'], capture_output=True, text=True).stdout.strip()
    if have != COMMIT: sys.exit(f'{clone}: the pinned NativeMetal {COMMIT[:7]} is not there')
    target = Path(target)
    if target.exists(): sys.exit(f'{target} exists already')
    target.mkdir(parents=True)
    tar = subprocess.run(['git', '-C', str(clone), 'archive', COMMIT], check=True, capture_output=True).stdout
    subprocess.run(['tar', '-x', '-C', str(target)], input=tar, check=True)
    # Not a repository of its own: git apply would otherwise look for one above it and skip files outside of it.
    subprocess.run(['git', 'init', '-q', str(target)], check=True)
    for p in patches():
        if without and p.name.startswith(without): continue
        subprocess.run(['git', '-C', str(target), 'apply', '--whitespace=nowarn', str(p)], check=True)
    return target
