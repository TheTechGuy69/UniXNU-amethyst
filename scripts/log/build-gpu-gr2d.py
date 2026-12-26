#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""gr2d (owner 2026-12-26, PLAN-min-boots.md 16): gr2c's archive exactly (same driver, same sources, same gates); only the two hashes of the add-on's
files are those of CI run 51958551236 (Turnip with the A810's own vertex buffer sizes). AMETHYST_GR2D=1 picks them (AmethystGpuTrust.cpp)."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-gr2c.py')], dict(os.environ, AMETHYST_GR2D='1'))
