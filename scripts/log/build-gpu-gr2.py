#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""GR-2 boot 1 (owner 2026-12-25, PLAN-min-boots.md): GR-1b's archive + the hang capture, the killed count, the shadow hang rule (driver, pin
gpu-gr2-pin.txt), the display copy fix and the -816 fix, each behind its own bit of amethyst-webkit-lc (AmethystSwitches.h). Gate: check-boot1.py
(all parts and mutants), then build-gpu-gr1b.py's whole gate and chain with AMETHYST_GR2=1."""
import os, subprocess, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
env = dict(os.environ, AMETHYST_GR1A2='1', AMETHYST_GR1B='1', AMETHYST_GR2='1')
if subprocess.run([sys.executable, str(KIT / 'check-boot1.py')], env=env).returncode: raise SystemExit('build-gpu-gr2: check-boot1 did not pass')
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-gr1a.py')], env)
