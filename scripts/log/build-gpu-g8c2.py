#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""G8c boot 2 (PLAN-gpu-G8.md §13.24, owner 2026-12-19): G8c + amethyst-ca-env.patch (with amethyst-ca-env=1 backboardd gets
CA_FORCE_TIMER=1, so QuartzCore registers for the framebuffer vsync), swipe-window row [g8m], amethyst-present dropped (fifo = default). Stage g8c2."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8b3.py')],
          dict(os.environ, AMETHYST_G8B3B='1', AMETHYST_G8B4='1', AMETHYST_G8B5='1', AMETHYST_W5='1', AMETHYST_W5B='1', AMETHYST_H1='1',
               AMETHYST_H1B='1', AMETHYST_H1C='1', AMETHYST_H1D='1', AMETHYST_G8C='1', AMETHYST_G8C2='1'))
