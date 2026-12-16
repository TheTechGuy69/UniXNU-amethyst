#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""G8b-3b (PLAN-gpu-G8.md §13.12, owner 2026-12-16): build-gpu-g8b3.py with AMETHYST_G8B3B=1: NativeAdreno cbebefd (the render server's
submits never yield; display-exempt counter), the display's validated-table pruning + refusal rows + render-server reset, the overdue busy
row; then the G8b-2 and G8a gates on that tree and the GPU archive."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8b3.py')], dict(os.environ, AMETHYST_G8B3B='1'))
