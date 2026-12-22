#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""W5c (PLAN-wifi.md 51, owner 2026-12-22): G8d boot 2's GPU, touch and display side exactly (build-gpu-g8d2.py's flags, the proofs read
~/unixnu/verify-g8d2/build-g8d2.sh), with amethyst-w5c.patch last in the series (AMETHYST_W5C=1 lets the series proof skip it)."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8d2.py')], dict(os.environ, AMETHYST_W5C='1'))
