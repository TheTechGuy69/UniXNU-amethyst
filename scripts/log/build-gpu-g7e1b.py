#!/usr/bin/env python3
"""G7e-1b (PLAN-gpu-G7e.md section 4b): G7e-1 with its -208 fixed. G7e-1's boot (2026-11-28) counted 3 submit timeouts before the hold (the
service's zero-timeout polls of G7d-3's three fence waits) and none in it; G7e-1b takes the counters as the hold starts, judges the hold by what
it adds (-208) and wants every earlier timeout to be such a poll (-209), with the driver's fence-wait and the service's wait counters logged.
Same tree checks as build-gpu-g7e0.py, then build-gpu-g7d3.py with AMETHYST_GPU_STAGE=g7e1b into gpu-g7e1b-build/libAmethystGpuG7e1b.a."""
import importlib.util
from pathlib import Path

spec = importlib.util.spec_from_file_location('build_gpu_g7e0', Path(__file__).resolve().parent / 'build-gpu-g7e0.py')
g7e0 = importlib.util.module_from_spec(spec); spec.loader.exec_module(g7e0)
g7e0.main('g7e1b')
