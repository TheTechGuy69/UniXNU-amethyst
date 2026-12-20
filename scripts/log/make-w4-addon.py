#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""W4 (PLAN-wifi.md 40-42): the W4 add-on and owner trust bundle from the pinned M1 pair and the supplicant from the owner's CI run
(.github/workflows/wifi-supplicant.yml, artifact amethyst-wifi-supplicant-ios17, unpacked into CI_DIR).

  make-w4-addon.py CI_DIR OUT_DIR

OUT_DIR gets asteroids-metal-w4.addon (M1's entries + wifi-bin/wifiFirmwareLoader 0755 + etc/wifi/wpa_supplicant.conf 0644),
owner-trust-w4.bundle (M1's bundle with one more module after M1's: the supplicant's CDHash), supplicant.cdhash (40 hex digits, for
amethyst-wifi-lc) and inputs.txt (the CI run's own inputs file, then the sha256 of every output). It refuses to overwrite OUT_DIR's files.
It runs check-owner-trust.py's W4 check first and writes nothing when that fails. No network, nothing outside the two directories."""
import hashlib
import importlib.util
import struct
import sys
import zlib
from pathlib import Path

KIT = Path(__file__).resolve().parent
HOME = Path.home()
# G8b-2 (PLAN-gpu-G8.md §13.8): AMETHYST_ADDON_BASE=DIR takes another CI add-on pair as the base (the G8b-2 plugin, unpacked from the
# owner's gpu-addon run into ~/unixnu/gpu-addon-g8b2); unset = M1, as for W4.
import os
BASE_DIR = Path(os.environ['AMETHYST_ADDON_BASE']) if os.environ.get('AMETHYST_ADDON_BASE') else HOME / 'unixnu/gpu-addon'
M1_ADDON = BASE_DIR / 'asteroids-metal.addon'
M1_OWNER = BASE_DIR / 'owner-trust.bundle'
ORIGINAL = HOME / 'unixnu/UniXNU/build/original-static-system-trust/original-static-system.bundle'
spec = importlib.util.spec_from_file_location('trust', KIT / 'check-owner-trust.py')
trust = importlib.util.module_from_spec(spec)
spec.loader.exec_module(trust)


def one(root, name):
    found = sorted(root.rglob(name))
    if len(found) != 1: raise SystemExit(f'{root}: {len(found)} files named {name} (expected 1)')
    return found[0]


def pack(files):
    out = b''
    for name, mode, body in files:
        raw = name.encode() + b'\0'
        if len(raw) > 160: raise SystemExit(f'add-on path too long: {name}')
        packed = zlib.compress(body, 9)
        out += struct.pack('<IIQQ', len(raw), mode, len(body), len(packed)) + raw + bytes(-len(raw) % 8) + packed + bytes(-len(packed) % 8)
    return b'NGPUADD2' + struct.pack('<IIQ', len(files), 0, 24 + len(out)) + out


def bundle(mods):
    head = 4 + 4 * len(mods)
    starts, at = [], head
    for m in mods:
        starts.append(at); at += len(m)
        if len(m) % 4: raise SystemExit('module not 4-byte sized')
    return struct.pack(f'<I{len(mods)}I', len(mods), *starts) + b''.join(mods)


def main():
    if len(sys.argv) != 3: raise SystemExit(__doc__)
    ci, out = Path(sys.argv[1]), Path(sys.argv[2])
    sup_path, conf_path, inputs_path = one(ci, 'unixnu-wpa_supplicant'), one(ci, 'wpa_supplicant.conf'), one(ci, 'inputs.txt')
    sup, conf = sup_path.read_bytes(), conf_path.read_bytes()
    # the CI run's own record: the two files are the ones it built
    ci_inputs = inputs_path.read_text()
    for data in (sup, conf):
        if hashlib.sha256(data).hexdigest() not in ci_inputs: raise SystemExit('a CI file differs from the sha256 in its inputs.txt')
    cd = trust.cdhash(sup)   # thin arm64, one SHA-256 CodeDirectory
    m1_files = trust.addon_files(M1_ADDON.read_bytes())
    files = [(p, mode, data) for p, (mode, data) in m1_files.items()]
    files += [('wifi-bin/wifiFirmwareLoader', 0o755, sup), ('etc/wifi/wpa_supplicant.conf', 0o644, conf)]
    if os.environ.get('AMETHYST_CACHE_EXPORT') == '1': files.append(trust.CACHE_EXPORT)   # G8d boot 1: the export marker
    m1_mods = trust.modules(M1_OWNER.read_bytes())
    form = m1_mods[0][1][0][20:]   # M1's entry form: hash type 2, flags, constraint category
    uuid = hashlib.sha256(b'amethyst w4 supplicant trust module ' + cd).digest()[:16]
    wifi_module = struct.pack('<I', 2) + uuid + struct.pack('<I', 1) + cd + form
    owner = bundle([m1_mods[0][0], wifi_module] + [m for m, _ in m1_mods[1:]])
    targets = {'asteroids-metal-w4.addon': pack(files), 'owner-trust-w4.bundle': owner, 'supplicant.cdhash': (cd.hex() + '\n').encode()}
    # the check first, on what would be written: nothing is written when it fails
    trust.w4_check(targets['asteroids-metal-w4.addon'], owner, ORIGINAL.read_bytes(), M1_ADDON.read_bytes(), M1_OWNER.read_bytes(), cd.hex())
    out.mkdir(parents=True, exist_ok=True)
    for name in list(targets) + ['inputs.txt']:
        if (out / name).exists(): raise SystemExit(f'{out / name} exists: not overwritten (move it aside first)')
    for name, data in targets.items(): (out / name).write_bytes(data)
    (out / 'inputs.txt').write_text(ci_inputs.rstrip('\n') + '\n' + ''.join(f'{hashlib.sha256(d).hexdigest()}  {n}\n' for n, d in targets.items()))
    print(f'W4 add-on {hashlib.sha256(targets["asteroids-metal-w4.addon"]).hexdigest()[:16]}, owner bundle '
          f'{hashlib.sha256(owner).hexdigest()[:16]}, supplicant CDHash {cd.hex()} -> {out}')


if __name__ == '__main__':
    main()
