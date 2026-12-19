#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""H1b (PLAN-h1.md, owner 2026-12-19): H1 + the shutdown trail (amethyst-halt-trail.patch: a row + log flush per shutdown step, PSCI
version / features before the platform call, rows before and after it), one shared SPMI lock for buttons and Wi-Fi, error-tolerant
button polling (first 4 errors logged; stop on denied or 100 in a row), BootLog flush cap 24. Stage h1b."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8b3.py')],
          dict(os.environ, AMETHYST_G8B3B='1', AMETHYST_G8B4='1', AMETHYST_G8B5='1', AMETHYST_W5='1', AMETHYST_W5B='1', AMETHYST_H1='1',
               AMETHYST_H1B='1'))
