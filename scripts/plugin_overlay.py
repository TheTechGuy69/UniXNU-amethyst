#!/usr/bin/env python3
"""G8b-2 (PLAN-gpu-G8.md §13.8): the device's changes to UniXNU's plugin sources, without touching UniXNU.

The gpu-addon CI checks out UniXNU at a fixed ref; the plugin compiles UniXNU's drivers/AdrenoMetal sources (the frontend, the scanout
client) beside package/AsteroidsMetalPlugin.mm. The device's changes to them live in patches/plugin/*.patch (paths below drivers/,
applied in name order). overlay(unixnu) copies drivers/AdrenoMetal and drivers/GopFramebuffer into a fresh temporary directory outside
any git work tree, applies the patches there and returns that directory's drivers/AdrenoMetal; the checkout is never written.
Each patch must apply whole (git apply --check first); anything else stops the build.

  plugin_overlay.py UNIXNU [OUT]   make the overlay (into OUT, which must not exist, or a temporary directory) and print its path"""
import shutil, subprocess, sys, tempfile
from pathlib import Path

DEVICE = Path(__file__).resolve().parents[1]
PATCHES = DEVICE / 'patches/plugin'
COPIED = ('AdrenoMetal', 'GopFramebuffer')


def patches():
    return sorted(PATCHES.glob('*.patch'))


def overlay(unixnu, out=None):
    unixnu = Path(unixnu).resolve()
    root = Path(out) if out else Path(tempfile.mkdtemp(prefix='plugin-overlay-'))
    if out:
        root.mkdir(parents=True)   # refuses an existing directory
    for name in COPIED:
        shutil.copytree(unixnu / 'drivers' / name, root / 'drivers' / name, ignore=shutil.ignore_patterns('.git'), symlinks=True)
    # git apply inside a work tree would take the patch's paths from that tree's top; the overlay must be outside every work tree.
    inside = subprocess.run(['git', 'rev-parse', '--is-inside-work-tree'], cwd=root, capture_output=True, text=True)
    if inside.returncode == 0 and inside.stdout.strip() == 'true':
        sys.exit(f'plugin overlay {root} is inside a git work tree')
    for patch in patches():
        for step in (['--check'], []):
            r = subprocess.run(['git', 'apply', '--whitespace=nowarn', *step, str(patch)], cwd=root, capture_output=True, text=True)
            if r.returncode:
                sys.exit(f'plugin patch {patch.name} does not apply to {unixnu}: {r.stderr.strip()}')
        print(f'plugin patch {patch.name} applied', flush=True)
    return root / 'drivers/AdrenoMetal'


if __name__ == '__main__':
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    print(overlay(sys.argv[1], sys.argv[2] if len(sys.argv) == 3 else None))
