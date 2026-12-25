#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""gr2b (owner 2026-12-25, PLAN-min-boots.md 13): gr2 + the buffer reader set by this board's own start-up, the longer list, the 8 channels and the
presenter rule (own bits of amethyst-webkit-lc), the new rows. Driver pin gpu-gr2b-pin.txt. Gate: check-boot1.py (all parts and mutants), then gr2's."""
import os, subprocess, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
env = dict(os.environ, AMETHYST_GR1A2='1', AMETHYST_GR1B='1', AMETHYST_GR2='1', AMETHYST_GR2B='1')
if subprocess.run([sys.executable, str(KIT / 'check-boot1.py')], env=env).returncode: raise SystemExit('build-gpu-gr2b: check-boot1 did not pass')
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-gr1a.py')], env)
