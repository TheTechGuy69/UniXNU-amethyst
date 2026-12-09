#!/usr/bin/env python3
"""G7f-2t (PLAN-gpu-G7f.md section 60, the G7f-2 closing boot): G7f-2k's GPU archive unchanged (build-gpu-g7f2k.py), the touch preset
(AmethystTouchPreset.h: amethyst-touch=1 for six touch arguments; host test check-touch-preset.c with the HomeOnce gate check) built into
touch-build-g7f2t/libAmethystTouch.a (configs/g7f2t.overlay), and the check-touch-*.py source checks. The icon log is the kernel patch
patches/xnu/amethyst-icon-watch.patch (amethyst-exc-log bit 8, amethyst-mig-match lines), not in an archive."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'check-touch-preset'
    subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', '-I', KIT, KIT / 'check-touch-preset.c', '-o', exe], check=True)
    print(subprocess.run([exe, DEV / 'package/AmethystHomeOnce.cpp'], check=True, capture_output=True, text=True).stdout.strip(), flush=True)
for check in ('check-touch-snapshot.py', 'check-touch-goodix.py'):
    subprocess.run([sys.executable, '-I', KIT / check], check=True, cwd=KIT)
    print(f'PASS {check}', flush=True)
subprocess.run([sys.executable, KIT / 'build-touch.py'], check=True, env=dict(os.environ, AMETHYST_TOUCH_OUT='touch-build-g7f2t'))
sys.exit(subprocess.run([sys.executable, KIT / 'build-gpu-g7f2k.py']).returncode)
