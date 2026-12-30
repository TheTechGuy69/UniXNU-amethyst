#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""gr2f (owner 2026-12-30, PLAN-min-boots.md 23): gr2d's archive + the driver's mappings as a tree (bit 36 of amethyst-webkit-lc). Driver pin gpu-gr2f-pin.txt.
Gate: check-vm-tree.py (old against new code, faults, worst case, mutants, every earlier mapping test), then gr2c's with gr2d's add-on.
Start it through run-archive.py: that says loudly when it did not work."""
import os, subprocess, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
env = dict(os.environ, AMETHYST_GR2D='1', AMETHYST_GR2F='1')
if env.get('AMETHYST_LANE') != 'build' and subprocess.run([sys.executable, str(KIT / 'check-vm-tree.py')], env=env).returncode: raise SystemExit('build-gpu-gr2f: check-vm-tree did not pass')
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-gr2c.py')], env)
