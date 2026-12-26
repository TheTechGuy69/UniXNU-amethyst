#!/usr/bin/env python3
"""gr2d (PLAN-min-boots.md 16): the device's own changes to Turnip, beside plugin_overlay.py for the plugin.

UniXNU records its Mesa patches in scripts/data/adreno-compiler-inputs.json; its build script refuses a Mesa tree with any change that is not
recorded there, and the CI's Turnip cache key is made from that list. record(unixnu) copies patches/mesa/*.patch (name order) into the UniXNU
checkout's patches/mesa and adds them at the END of the list, so that they apply after UniXNU's, are checked like them, and change the cache
key. Run before the cache key is made. A second run changes nothing. A name UniXNU has with other contents stops the build.

  mesa_overlay.py UNIXNU [PATCHDIR]"""
import json, sys
from pathlib import Path

PATCHES = Path(__file__).resolve().parents[1] / 'patches/mesa'


def record(unixnu, patches=PATCHES):
    unixnu = Path(unixnu).resolve()
    pins_file = unixnu / 'scripts/data/adreno-compiler-inputs.json'
    pins = json.loads(pins_file.read_text())
    ours = sorted(Path(patches).glob('*.patch'))
    if not ours:
        sys.exit(f'no Mesa patch in {patches}')
    names = [f'patches/mesa/{p.name}' for p in ours]
    for patch, name in zip(ours, names):
        target = unixnu / name
        if target.exists() and target.read_bytes() != patch.read_bytes():
            sys.exit(f'{name} is already in {unixnu} with other contents')
        target.write_bytes(patch.read_bytes())
    listed = [n for n in pins['patches'] if n in names]
    if listed and (listed != names or pins['patches'][-len(names):] != names):
        sys.exit("the device's Mesa patches are recorded, but not whole and last")
    if not listed:
        pins['patches'] += names
        pins_file.write_text(json.dumps(pins, indent=2) + '\n')
    for name in names:
        print('Mesa patch recorded:', name, flush=True)
    return names


if __name__ == '__main__':
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    record(*sys.argv[1:])
