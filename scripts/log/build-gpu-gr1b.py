#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""GR-1b (owner 2026-12-24, PLAN-gpu-GR.md section 10): GR-1a2's planned reset judged by our own GPU job (-867) and a really sent iOS frame
(-861; none = not judged, -848), then a hang injected into WebKit's own GPU work (amethyst-webkit-lc bit 4194304), recovered by the same reset:
only its owner loses the device. The restart after a stop: a flushed row before each step, 20 s limit, countdown. Gate: build-gpu-gr1a.py with
AMETHYST_GR1A2=1 AMETHYST_GR1B=1 (pin gpu-gr1b-pin.txt; check-gpu-gr1b.c, tests/test_hang.cpp and their mutants), then the W5c chain."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
env = dict(os.environ, AMETHYST_GR1A2='1', AMETHYST_GR1B='1')
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-gr1a.py')], env)
