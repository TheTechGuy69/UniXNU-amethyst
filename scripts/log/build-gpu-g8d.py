#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""G8d boot 1 (PLAN-gpu-G8.md §13.27, owner 2026-12-19): G8c boot 2 + the changed area (damage hint at request +273/+325, shadow audits,
band copies after 100 clean audits), the bandwidth vote to row 7 (18.6 GB/s) at 300 s with the 70/65 C guard kept, the read-only G8d-0
survey [g8z], the [g8k] pipeline-cache row, the primer at 30 s UI libraries first, the cache export at 540 s. Stage g8d."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8b3.py')],
          dict(os.environ, AMETHYST_G8B3B='1', AMETHYST_G8B4='1', AMETHYST_G8B5='1', AMETHYST_W5='1', AMETHYST_W5B='1', AMETHYST_H1='1',
               AMETHYST_H1B='1', AMETHYST_H1C='1', AMETHYST_H1D='1', AMETHYST_G8C='1', AMETHYST_G8C2='1', AMETHYST_G8D='1'))
