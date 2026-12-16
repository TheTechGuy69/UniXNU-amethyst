#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""G8b-4 (PLAN-gpu-G8.md §13.15, owner 2026-12-16): build-gpu-g8b3.py with AMETHYST_G8B4=1 (implies G8b-3b): NativeAdreno's turns
(NativeAdrenoTurn.h: the owner's 8 ms quantum, the display's switch first, a 50 ms fair bound, only the chosen waiter drains), the overdue row's
own budget + the turn snapshot (also at -816), the switch-cost row; fifo. Then the G8b-2 and G8a gates on that tree and the GPU archive."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8b3.py')], dict(os.environ, AMETHYST_G8B3B='1', AMETHYST_G8B4='1'))
