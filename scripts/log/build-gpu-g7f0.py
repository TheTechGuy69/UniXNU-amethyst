#!/usr/bin/env python3
"""G7f-0 (PLAN-gpu-G7f.md section 2): G7e-1b + AmethystGpuTrust.cpp (read only: the add-on's two CDHashes and two controls looked up in the
static trust cache, the kernel's add-on install and mount counters, logged with their own verdict). Opens stay refused. First the pack-time
trust check (check-owner-trust.py: owner bundle = original + exactly the add-on's two recomputed CDHashes), then the same tree checks as
build-gpu-g7e0.py and build-gpu-g7d3.py with AMETHYST_GPU_STAGE=g7f0 into gpu-g7f0-build/libAmethystGpuG7f0.a."""
import importlib.util
import subprocess
import sys
from pathlib import Path

KIT = Path(__file__).resolve().parent
HOME = Path.home()
r = subprocess.run([sys.executable, '-I', KIT / 'check-owner-trust.py', HOME / 'unixnu/gpu-addon/asteroids-metal.addon',
                    HOME / 'unixnu/gpu-addon/owner-trust.bundle', HOME / 'unixnu/UniXNU/build/original-static-system-trust/original-static-system.bundle'])
if r.returncode: raise SystemExit('check-owner-trust failed: no archive')
spec = importlib.util.spec_from_file_location('build_gpu_g7e0', KIT / 'build-gpu-g7e0.py')
g7e0 = importlib.util.module_from_spec(spec); spec.loader.exec_module(g7e0)
g7e0.main('g7f0')
