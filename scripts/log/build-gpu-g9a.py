#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9a, g9a-color and g9a-wait (owner 2026-12-30 and 31, PLAN-gpu-G9.md 13, 17 and 19): gr2f-log's archive + NativeMetal for backboardd and SpringBoard with the way back to Turnip (bit 38), driver pin
gpu-g9a-pin.txt (AMETHYST_G9A). Shaders compiled on the phone are logged (bit 40). Gates: check-map-here.py, check-plugin-choice.py, check-shader-log.py, check-fault.py, g9a-nm-fix-1's check-long-wait.py (bit 41) and check-hold.py (bit 42), g9a-nm-fix-2's check-surface-maker.py (bit 49), g9a-nm-fix-6's fix D in check-shader-log.py (bit 48), then everything build-gpu-gr2f.py checks. The plugin itself and
the add-on are not part of the archive: check-nativemetal.py, check-video-copy.py, make-g9a-addon.py. Start it through run-archive.py."""
import os, subprocess, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
env = dict(os.environ, AMETHYST_GR2D='1', AMETHYST_GR2F='1', AMETHYST_G9A='1')
for check in () if env.get('AMETHYST_LANE') == 'build' else ('check-map-here.py', 'check-plugin-choice.py', 'check-g9a-fallback.py', 'check-g9a-frame.py', 'check-shader-log.py', 'check-fault.py', 'check-long-wait.py', 'check-hold.py', 'check-surface-maker.py'):
    if subprocess.run([sys.executable, str(KIT / check)], env=env).returncode: raise SystemExit(f'build-gpu-g9a: {check} did not pass')
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-gr2f.py')], env)
