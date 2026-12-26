#!/usr/bin/env python3
"""G7f-0 pack-time check (PLAN-gpu-G7f.md section 3; owner decision 2): the owner trust bundle may differ from the original static trust bundle
only by one new module holding exactly the CDHashes of the add-on's two Mach-O files, recomputed here from the add-on file that is packed.
Read-only; prints PASS lines (for the build log and the report) or exits 1. Never copies the inputs anywhere.

  check-owner-trust.py ADDON OWNER_BUNDLE ORIGINAL_BUNDLE
  check-owner-trust.py --w4 W4_ADDON W4_OWNER ORIGINAL_BUNDLE M1_ADDON M1_OWNER SUPPLICANT_CDHASH_HEX   (W4: M1 + the supplicant)

Also checks that the constants the boot reads (AmethystGpuG7d.h AG7H_*) are the same hashes, and that the two controls hold: the Apple control
hash is in the original module, the absent control is in no module."""
import hashlib
import os
import re
import struct
import sys
import zlib
from pathlib import Path

KIT = Path(__file__).resolve().parent
# M1 add-on (CI run 47489867581, 2026-12-05). Before: addon 2d9c37906b52bc5c..., owner 9f3e6ef7a3408f88... (~/unixnu/gpu-addon-2d9c3790).
PINS = {'addon': 'd5c8212934eab21167c71bb2d03127cda8763007a82d415d65e667260fc0f8ff',
        'owner': '563df7cec6b1dea4c4f3d90bf169bc4f0a5aadf0bd6732e307c6b0bb05f389a2',
        'original': '7416ca4f8377146626bb284e2133c76bee6cb4e3ee0af5d648b186235a7323a7'}
# G8b-2 (PLAN-gpu-G8.md §13.8): AMETHYST_TRUST_BASE=g8b2 checks against the G8b-2 CI run's pair instead of M1 (filled in when the owner's
# run is adopted; empty = refused). The original bundle is the same.
# CI run 49524787721 (2026-12-15, device dd80944, plugin patch eec8cff3), ~/unixnu/gpu-addon-g8b2.
PINS_G8B2 = {'addon': 'f0aa5c88dfd75b8d9ec35a135dad2b639caaa2237acb85985ea8ffc64e9e6cc4',
             'owner': '9db4d1911c10f4ff7f30198025d4c3890e200e1bdf8ae8af4ec27caaded491d1'}
# G8d (PLAN-gpu-G8.md section 13.27): AMETHYST_TRUST_BASE=g8d, CI run 50524900027 (2026-12-20, device 533bf91, plugin patches eec8cff3 +
# d885bde6), ~/unixnu/gpu-addon-g8d.
PINS_G8D = {'addon': '4689e43a39c9517f76831fb4d90078ad168b1408485680cef8cfa0d5ffb01f18',
            'owner': '5a9d97e4118f3203ccf053851b30cb3d114b3eee36fb86c2f4d47daf4b2b5ce6'}
# G8d boot 2 (PLAN-gpu-G8.md section 13.29, D4): AMETHYST_TRUST_BASE=g8d2, CI run 50611368170 (2026-12-20, device c97e138, plugin patches
# eec8cff3 + d885bde6 + cdcf04f3), ~/unixnu/gpu-addon-g8d2.
PINS_G8D2 = {'addon': 'c238b567055364367e3c81212be76d08fb8226eed192a89625baaf50314b4aaf',
             'owner': 'a85d2f90b2eb4d82ff7d3cd79750cb2feb928221503c088e004ecae07f38f55a'}
# gr2d (PLAN-min-boots.md 16): AMETHYST_TRUST_BASE=gr2d, CI run 51958551236 (2026-12-26, device aae698c, g8d2's plugin patches + the Mesa patch
# gr2d-a810-sysmem-vpc 7b98eebd), ~/unixnu/gpu-addon-gr2d. The boot constants then come from the header's AMETHYST_GR2D part.
PINS_GR2D = {'addon': 'bc420441bff430e7b4744f046468749d75fcc6c5d34a43f29a41b1a85ca88e31',
             'owner': 'd10e352fa4a42489c649917f2687e3464aab138eecd1e6176ded171466208425'}
GR2D = os.environ.get('AMETHYST_TRUST_BASE') == 'gr2d'
if GR2D:
    PINS = dict(PINS, **PINS_GR2D)
elif os.environ.get('AMETHYST_TRUST_BASE') == 'g8d2':
    PINS = dict(PINS, **PINS_G8D2)
elif os.environ.get('AMETHYST_TRUST_BASE') == 'g8d':
    PINS = dict(PINS, **PINS_G8D)
elif os.environ.get('AMETHYST_TRUST_BASE') == 'g8b2':
    if not all(PINS_G8B2.values()): raise SystemExit('FAIL check-owner-trust: the G8b-2 add-on is not adopted yet (PINS_G8B2 empty)')
    PINS = dict(PINS, **PINS_G8B2)
elif os.environ.get('AMETHYST_TRUST_BASE'):
    raise SystemExit(f'FAIL check-owner-trust: unknown AMETHYST_TRUST_BASE {os.environ["AMETHYST_TRUST_BASE"]!r}')
MACHO = ('addons/NativeAdrenoMetal.bundle/libvulkan_freedreno.dylib', 'addons/NativeAdrenoMetal.bundle/NativeAdrenoMetal')


def fail(msg):
    raise SystemExit(f'FAIL check-owner-trust: {msg}')


def addon_files(blob):
    if blob[:8] != b'NGPUADD2': fail('add-on is not NGPUADD2')
    n, _, total = struct.unpack_from('<IIQ', blob, 8)
    at, out = 24, {}
    for _ in range(n):
        pl, mode, size, csz = struct.unpack_from('<IIQQ', blob, at); at += 24
        path = blob[at:at + pl - 1].decode(); at += pl + (-pl % 8)
        data = zlib.decompress(blob[at:at + csz]); at += csz + (-csz % 8)
        if len(data) != size or path in out: fail(f'add-on entry {path}')
        out[path] = (mode, data)
    if at != len(blob): fail('add-on trailing bytes')
    return out


def cdhash(macho):
    """CodeDirectory hash (SHA-256, first 20 bytes) of the SHA-256 CodeDirectory of a thin arm64 Mach-O."""
    magic, cpu, _, _, ncmds, _, _, _ = struct.unpack_from('<IIIIIIII', macho)
    if magic != 0xfeedfacf or cpu != 0x0100000c: fail('not a thin arm64 Mach-O')
    at, sig = 32, None
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<II', macho, at)
        if cmd == 0x1d: sig = struct.unpack_from('<II', macho, at + 8)
        at += size
    if not sig: fail('no LC_CODE_SIGNATURE')
    blob = macho[sig[0]:sig[0] + sig[1]]
    smagic, _, count = struct.unpack_from('>III', blob)
    if smagic != 0xfade0cc0: fail('no embedded signature')
    found = []
    for i in range(count):
        typ, off = struct.unpack_from('>II', blob, 12 + 8 * i)
        if typ == 0 or 0x1000 <= typ < 0x1005:
            cmagic, length = struct.unpack_from('>II', blob, off)
            if cmagic == 0xfade0c02 and blob[off + 37] == 2: found.append(hashlib.sha256(blob[off:off + length]).digest()[:20])
    if len(found) != 1: fail(f'{len(found)} SHA-256 CodeDirectories')
    return found[0]


def modules(bundle):
    count = struct.unpack_from('<I', bundle)[0]
    if not 0 < count <= 128: fail('bundle module count')
    starts = struct.unpack_from(f'<{count}I', bundle, 4)
    out = []
    for i, s in enumerate(starts):
        e = starts[i + 1] if i + 1 < count else len(bundle)
        m = bundle[s:e]
        if s < 4 + 4 * count or s & 3 or len(m) < 24 or struct.unpack_from('<I', m)[0] != 2: fail(f'module {i} header')
        n = struct.unpack_from('<I', m, 20)[0]
        if len(m) != 24 + 24 * n: fail(f'module {i} size')
        entries = [m[24 + 24 * k:48 + 24 * k] for k in range(n)]
        if any(not 1 <= x[20] <= 4 for x in entries) or any(entries[k - 1][:20] >= entries[k][:20] for k in range(1, n)): fail(f'module {i} entries')
        out.append((m, entries))
    return out


def header_constants():
    text = (KIT / 'AmethystGpuG7d.h').read_text()
    m = re.search(r'#ifdef AMETHYST_GR2D\b[^\n]*\n(.*?)#else\n(.*?)#endif\n', text, re.S)   # one add-on's hashes, as the compiler sees them
    if not m: fail('AmethystGpuG7d.h: no AMETHYST_GR2D part')
    text = text[:m.start()] + m.group(1 if GR2D else 2) + text[m.end():]
    got = {}
    for name in ('AG7H_VULKAN', 'AG7H_METAL', 'AG7H_APPLE', 'AG7H_ABSENT'):
        m = re.search(rf'#define {name} \{{([^}}]*)\}}', text)
        if not m: fail(f'{name} missing in AmethystGpuG7d.h')
        got[name] = bytes(int(x, 16) for x in m.group(1).replace(' ', '').split(',') if x)
        if len(got[name]) != 20: fail(f'{name} is not 20 bytes')
    return got


def main():
    if len(sys.argv) != 4: fail(__doc__)
    addon, owner, original = (Path(p).read_bytes() for p in sys.argv[1:])
    for name, data in zip(('addon', 'owner', 'original'), (addon, owner, original)):
        if hashlib.sha256(data).hexdigest() != PINS[name]: fail(f'{name} sha256 {hashlib.sha256(data).hexdigest()[:16]} is not the pinned {PINS[name][:16]}')
    files = addon_files(addon)
    machos = sorted(p for p, (_, d) in files.items() if d[:4] in (b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe'))
    if machos != sorted(MACHO): fail(f'Mach-O files in the add-on: {machos}')
    want = {p: cdhash(files[p][1]) for p in MACHO}
    om, gm = modules(owner), modules(original)
    if len(om) != len(gm) + 1: fail(f'owner has {len(om)} modules, original {len(gm)}')
    if [m for m, _ in om[1:]] != [m for m, _ in gm]: fail('the original modules are not byte-for-byte the owner bundle\'s modules 2..')
    new = [e[:20] for e in om[0][1]]
    if sorted(new) != sorted(want.values()) or any(e[20] != 2 for e in om[0][1]): fail('the new module is not exactly the add-on\'s two CDHashes (type 2)')
    c = header_constants()
    if c['AG7H_VULKAN'] != want[MACHO[0]] or c['AG7H_METAL'] != want[MACHO[1]]: fail('AmethystGpuG7d.h hashes differ from the add-on')
    every = {e[:20] for _, es in om for e in es}
    if c['AG7H_APPLE'] not in {e[:20] for _, es in gm for e in es}: fail('Apple control hash not in the original modules')
    if c['AG7H_ABSENT'] in every: fail('absent control hash is in a module')
    print(f'PASS sha256: add-on {PINS["addon"][:16]}, owner bundle {PINS["owner"][:16]}, original bundle {PINS["original"][:16]}')
    print(f'PASS owner bundle = 1 new module ({len(new)} entries, type 2) + the original {len(gm)} modules byte-for-byte '
          f'({sum(len(es) for _, es in gm)} Apple entries)')
    for p in MACHO: print(f'PASS cdhash {want[p].hex()} = {p} (recomputed from the add-on)')
    print(f'PASS boot constants: AG7H_VULKAN, AG7H_METAL = the add-on; control {c["AG7H_APPLE"].hex()} in the original; absent {c["AG7H_ABSENT"].hex()} in none')


# ---- W4 (PLAN-wifi.md 40-42, owner decision W4-2): the M1 pair above plus the Wi-Fi supplicant.
W4_FILES = {'wifi-bin/wifiFirmwareLoader': 0o755, 'etc/wifi/wpa_supplicant.conf': 0o644}
# G8d boot 1 (PLAN-gpu-G8.md §13.27, owner decision 2): AMETHYST_CACHE_EXPORT=1 adds the marker that starts the plugin's cache export at
# 540 s (one line, 0644; the kernel expects one more file on amethyst-stage=g8d, AG7H_FILES_G8D).
CACHE_EXPORT = ('addons/NativeAdrenoMetal.cacheexport', 0o644, b'export at 540 s (G8d boot 1)\n')
# G8d boot 2 (PLAN-gpu-G8.md 13.29 B7, D3): the plugin (g8d2-plugin.patch) reads "at=<s>" (60-7200; else 540): export at 1560 s (26 min, inside the
# 30-minute acceptance run), its primer stops 10 s before.
if os.environ.get('AMETHYST_G8D2') == '1':
    CACHE_EXPORT = ('addons/NativeAdrenoMetal.cacheexport', 0o644, b'at=1560 (G8d boot 2: export at 1560 s)\n')
if os.environ.get('AMETHYST_CACHE_EXPORT') == '1': W4_FILES[CACHE_EXPORT[0]] = CACHE_EXPORT[1]
W4_CONF_BAD = (b'network=', b'psk', b'passphrase', b'password', b'sae_password', b'wep_key', b'ctrl_interface')


def w4_check(addon, owner, original, m1_addon, m1_owner, pinned_hex):
    """The W4 add-on is the M1 add-on's entries unchanged plus exactly the supplicant (0755) and its network-free config (0644); the W4 owner
    bundle is the M1 owner bundle with one more module, after the M1 one, holding exactly the supplicant's CDHash (type 2, as M1's entries);
    the CDHash recomputed from the add-on is the one the boot pins (amethyst-wifi-lc). Returns the CDHash."""
    for name, data in (('addon', m1_addon), ('owner', m1_owner), ('original', original)):
        if hashlib.sha256(data).hexdigest() != PINS[name]: fail(f'M1 {name} sha256 is not the pinned {PINS[name][:16]}')
    files, m1 = addon_files(addon), addon_files(m1_addon)
    extra = sorted(set(files) - set(m1))
    if extra != sorted(W4_FILES) or any(files[p] != m1[p] for p in m1): fail(f'the W4 add-on is not M1 + {sorted(W4_FILES)} (new: {extra})')
    for p, mode in W4_FILES.items():
        if files[p][0] != mode: fail(f'{p} mode {files[p][0]:o}, expected {mode:o}')
    conf = files['etc/wifi/wpa_supplicant.conf'][1].lower()
    for bad in W4_CONF_BAD:
        if bad in conf: fail(f'the supplicant config contains {bad.decode()!r}')
    sup = cdhash(files['wifi-bin/wifiFirmwareLoader'][1])
    if not re.fullmatch(r'[0-9a-f]{40}', pinned_hex or '') or sup.hex() != pinned_hex: fail(f'the supplicant CDHash {sup.hex()} is not the pinned {pinned_hex}')
    om, m1m, gm = modules(owner), modules(m1_owner), modules(original)
    if len(om) != len(m1m) + 1: fail(f'W4 owner has {len(om)} modules, M1 {len(m1m)}')
    if om[0][0] != m1m[0][0] or [m for m, _ in om[2:]] != [m for m, _ in m1m[1:]]: fail('the M1 modules are not byte-for-byte in the W4 bundle')
    wifi = om[1][1]
    if len(wifi) != 1 or wifi[0][:20] != sup or wifi[0][20:] != m1m[0][1][0][20:]: fail('the new module is not exactly the supplicant CDHash (M1 entry form)')
    if any(sup == e[:20] for _, es in gm for e in es): fail('the supplicant CDHash is an Apple entry')
    print(f'PASS W4 add-on = M1 ({len(m1)} entries unchanged) + wifi-bin/wifiFirmwareLoader (0755) + etc/wifi/wpa_supplicant.conf (0644, no network, no key)')
    print(f'PASS W4 owner bundle = M1 module + 1 module (the supplicant {sup.hex()}) + the original {len(gm)} modules byte-for-byte; = amethyst-wifi-lc')
    return sup


if __name__ == '__main__':
    if len(sys.argv) == 8 and sys.argv[1] == '--w4':
        w4_check(*(Path(p).read_bytes() for p in sys.argv[2:7]), sys.argv[7])
    else:
        main()
