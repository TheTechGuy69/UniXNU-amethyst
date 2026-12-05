#!/usr/bin/env python3
"""G7f-0 pack-time check (PLAN-gpu-G7f.md section 3; owner decision 2): the owner trust bundle may differ from the original static trust bundle
only by one new module holding exactly the CDHashes of the add-on's two Mach-O files, recomputed here from the add-on file that is packed.
Read-only; prints PASS lines (for the build log and the report) or exits 1. Never copies the inputs anywhere.

  check-owner-trust.py ADDON OWNER_BUNDLE ORIGINAL_BUNDLE

Also checks that the constants the boot reads (AmethystGpuG7d.h AG7H_*) are the same hashes, and that the two controls hold: the Apple control
hash is in the original module, the absent control is in no module."""
import hashlib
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


if __name__ == '__main__':
    main()
