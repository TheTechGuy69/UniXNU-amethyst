#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""gr2f-log (owner 2026-12-30, PLAN-min-boots.md 24): gr2f's archive (AMETHYST_GR2F) + the record of a GPU memory fault (bit 37). Gate: check-fault.py, then
everything build-gpu-gr2f.py checks. Start it through run-archive.py."""
import os, subprocess, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
if os.environ.get('AMETHYST_LANE') != 'build' and subprocess.run([sys.executable, str(KIT / 'check-fault.py')]).returncode: raise SystemExit('build-gpu-gr2f-log: check-fault did not pass')
os.execv(sys.executable, [sys.executable, str(KIT / 'build-gpu-gr2f.py')])
