#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""G8d boot 2 (PLAN-gpu-G8.md 13.29, owner D1-D5 2026-12-20; B6 dropped): G8d boot 1 + the stage-name fix (ags_stage_is), iOS's display power
request (slot 229) turning the panel off/on with checked DCS sends (retry once, never left dark on purpose), brightness through DCS 0x51
(AmethystPanel/AmethystBacklight, started by amethyst-stage=g8d2), the -816/silent rules and the screen line resting while the display is off,
895 MHz at 360 s after the acked bandwidth raise, the BootLog export fixes (refusal codes, crash rounds in the upper half, flush header), the
request +0..+255 and fb+0x2a0 hint dump, the keyboard lookup watch (namei). Stage g8d2."""
import os, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
os.execve(sys.executable, [sys.executable, str(KIT / 'build-gpu-g8b3.py')],
          dict(os.environ, AMETHYST_G8B3B='1', AMETHYST_G8B4='1', AMETHYST_G8B5='1', AMETHYST_W5='1', AMETHYST_W5B='1', AMETHYST_H1='1',
               AMETHYST_H1B='1', AMETHYST_H1C='1', AMETHYST_H1D='1', AMETHYST_G8C='1', AMETHYST_G8C2='1', AMETHYST_G8D='1', AMETHYST_G8D2='1'))
