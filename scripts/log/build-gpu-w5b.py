#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""W5 boot 2 (PLAN-wifi.md 48, owner 2026-12-17): W5 boot 1's image line (G8b-5 + WifiNet layer log) + the WebKit launch-constraint pass
(patches/xnu/amethyst-webkit-lc.patch, amethyst-webkit-lc=1), the Wi-Fi module's join trace (NW_JOIN_TRACE), the "internet" line on QUIC,
and the "123" geometry probe (amethyst-touch-pos=2: kb probe rows + the display's brightness maps). Stage w5b."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8b3.py')],
          dict(os.environ, AMETHYST_G8B3B='1', AMETHYST_G8B4='1', AMETHYST_G8B5='1', AMETHYST_W5='1', AMETHYST_W5B='1'))
