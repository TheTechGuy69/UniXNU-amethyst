#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""H1 (PLAN-h1.md, owner 2026-12-17): the W5 boot 2 image line + amethyst-halt-root.patch (power-off / restart reach PSCI SYSTEM_OFF /
SYSTEM_RESET: this port's "/" waits for the final unmount pass; a row + log flush before host_reboot) + the SPMI-polled power and volume
buttons (AmethystButtons.cpp, amethyst-buttons=1, raw rows). amethyst-touch-pos dropped. Stage h1."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8b3.py')],
          dict(os.environ, AMETHYST_G8B3B='1', AMETHYST_G8B4='1', AMETHYST_G8B5='1', AMETHYST_W5='1', AMETHYST_W5B='1', AMETHYST_H1='1'))
