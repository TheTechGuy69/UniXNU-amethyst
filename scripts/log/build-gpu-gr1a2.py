#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""GR-1a2 (owner 2026-12-23, after GR-1a's -855/-804): the same planned reset with the CX collapse proven (settle, traced polls, held off
>= 500 us, two flops that must read 0: -865), the RSC woken before the GMU cold start (a6xx_rpmh_start: -866), and after any failed
step the driver's sink, the display's last good frame, its own close reason (-231), "GPU STOPPED <code>, RESTARTING" and the H1 restart
60 s later; fake answers counted, never a pass (-809). Gate: build-gpu-gr1a.py with AMETHYST_GR1A2=1 (its pin gpu-gr1a2-pin.txt, the
GR-1a2 mutants, tests/test_sink.cpp + its mutants, check-gop-swap), then the W5c chain."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
env = dict(os.environ, AMETHYST_GR1A2='1')
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-gr1a.py')], env)
