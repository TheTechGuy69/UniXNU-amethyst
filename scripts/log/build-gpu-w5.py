#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""W5 (PLAN-wifi.md 45-46, owner 2026-12-17): the G8b-5 image line + WifiNet layer log (AMETHYST_W5=1).
(NativeAdrenoTurn.h: the owner's 8 ms quantum, the display's switch first, a 50 ms fair bound, only the chosen waiter drains), the overdue row's
own budget + the turn snapshot (also at -816), the switch-cost row; fifo. Then the G8b-2 and G8a gates on that tree and the GPU archive."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8b3.py')], dict(os.environ, AMETHYST_G8B3B='1', AMETHYST_G8B4='1', AMETHYST_G8B5='1', AMETHYST_W5='1'))
