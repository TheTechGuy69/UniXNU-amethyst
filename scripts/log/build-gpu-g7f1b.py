#!/usr/bin/env python3
"""G7f-1b (PLAN-gpu-G7f.md sections 12-13): G7f-1 + the diagnostics dump and the stuck-job verdict; AmethystGpuLive.cpp (the board context handover, the user table-update self-test, the
backboardd forward, the live counters), NativeAdrenoGpuContext.o with board_gpu_context globalized, used only with amethyst-gpu-live=1. First the
pack-time trust check (check-owner-trust.py), then the tree checks of build-gpu-g7e0.py and build-gpu-g7d3.py with AMETHYST_GPU_STAGE=g7f1b
into gpu-g7f1b-build/libAmethystGpuG7f1b.a."""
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
g7e0.main('g7f1b')
