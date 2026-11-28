#!/usr/bin/env python3
"""G7e-1 (PLAN-gpu-G7e.md sections 3-4): G7e-0's archive (NativeAdreno 26c1da7) + the accelerator Metal discovers: AmethystGpuMetal.cpp (IOGPUFamily
loaded, a second OSMetaClass window, AGXAccelerator registered with the three properties, report rows, the driver's hang counters),
AmethystGpuAccelerator.cpp (every open refused, decision 2; its __mod_init_func staged out) and the bindings of its three original IOAcceleratorES
imports, re-checked against this kernel's candidate. The same tree checks as build-gpu-g7e0.py, then build-gpu-g7d3.py with
AMETHYST_GPU_STAGE=g7e1 (every G7d-3 check, the chain test --no-cache with the G7e-1 cases and mutants) into gpu-g7e1-build/libAmethystGpuG7e1.a."""
import importlib.util
from pathlib import Path

spec = importlib.util.spec_from_file_location('build_gpu_g7e0', Path(__file__).resolve().parent / 'build-gpu-g7e0.py')
g7e0 = importlib.util.module_from_spec(spec); spec.loader.exec_module(g7e0)
g7e0.main('g7e1')
