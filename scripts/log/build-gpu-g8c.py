#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""G8c (PLAN-gpu-G8.md §13.19, owner 2026-12-19): H1d + the vsync binding, judge, swipe window, refresh at 60 Hz, RTC lock. Was: H1d (PLAN-h1.md, owner 2026-12-19): H1c + the final pass leaves the MNT_ROOTFS mount mounted (amethyst-halt-rootskip.patch), buttons on report 2 again. H1c was: H1b + the final unmount pass on the trail (amethyst-halt-final.patch: rows + flush per final-pass
unmount, one busy retry), BootLog flush cap 48, and the power button through a separate built-in Consumer Control HID device
(ShengHidInput 0003, amethyst-buttons=2) with keyboard event rows. Stage h1c."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8b3.py')],
          dict(os.environ, AMETHYST_G8B3B='1', AMETHYST_G8B4='1', AMETHYST_G8B5='1', AMETHYST_W5='1', AMETHYST_W5B='1', AMETHYST_H1='1',
               AMETHYST_H1B='1', AMETHYST_H1C='1', AMETHYST_H1D='1', AMETHYST_G8C='1'))
