#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""gr2c (owner 2026-12-25, PLAN-min-boots.md 15): gr2b + the context reset before every GPU job (own bit of amethyst-webkit-lc), the detector fix of the
log-only hang rule, the wider capture, -803 on the screen with count and time, the 65 C rows, the display survey for f2-flip. Driver pin
gpu-gr2c-pin.txt. Gate: check-boot1.py (all parts and mutants), then gr2b's."""
import os, subprocess, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
env = dict(os.environ, AMETHYST_GR1A2='1', AMETHYST_GR1B='1', AMETHYST_GR2='1', AMETHYST_GR2B='1', AMETHYST_GR2C='1')
if env.get('AMETHYST_LANE') != 'build' and subprocess.run([sys.executable, str(KIT / 'check-boot1.py')], env=env).returncode: raise SystemExit('build-gpu-gr2c: check-boot1 did not pass')
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-gr1a.py')], env)
