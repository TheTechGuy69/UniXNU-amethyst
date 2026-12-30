#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9a (PLAN-gpu-G9.md 13.4): the add-on with both Metal plugins and its trust bundle, put together on this PC from two parts:
 - today's pair ~/unixnu/gpu-addon-gr2d-w7 (Turnip's plugin, the Wi-Fi supplicant): every file and every trust module byte for byte;
 - the signed NativeMetal.bundle of the owner's nativemetal-addon.yml run (what = signed), decrypted and unpacked into CI_DIR.

  make-g9a-addon.py CI_DIR OUT_DIR
  make-g9a-addon.py --check OUT_DIR     the pair in OUT_DIR against today's (the image script)

OUT_DIR gets asteroids-metal-w4.addon, owner-trust-w4.bundle, supplicant.cdhash (the names the image script expects) and inputs.txt. Nothing is written
when a check fails, and nothing is overwritten. The trust bundle holds Apple's list: it stays on this PC. No network."""
import hashlib, importlib.util, plistlib, re, struct, sys
from pathlib import Path

KIT = Path(__file__).resolve().parent
sys.path.insert(0, str(KIT.parent))
import nativemetal_source as src


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), KIT / f'{name}.py'); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); return m


trust, w4 = load('check-owner-trust'), load('make-w4-addon')
BASE = Path.home() / 'unixnu/gpu-addon-gr2d-w7'
BASE_PINS = {'asteroids-metal-w4.addon': '2281e3fd3acac2a4d738c85db9e969018d8d5fb5fb8e0019adc3ed452d61c708',
             'owner-trust-w4.bundle': '3d1fcc53a93d2a133918c30b69661d4aad9ee293799a44daa12bcf34795b4e05',
             'supplicant.cdhash': '20d1c00a2cbc45bbd46cffc2d241aa6f67e7f5b3dc0e893117265613a5c3f813'}
NEW = {f'addons/{src.BUNDLE}.bundle/{f}': mode for f, mode in ((src.BUNDLE, 0o755), ('Info.plist', 0o644), ('LICENSE', 0o644), ('_CodeSignature/CodeResources', 0o644))}
MARKER = (f'addons/{src.BUNDLE}.publish', 0o644, b'published\n')
EXE = f'addons/{src.BUNDLE}.bundle/{src.BUNDLE}'


class Bad(Exception): pass


def need(ok, why):
    if not ok: raise Bad(why)


def check_plugin(files):
    """The signed bundle's own files {add-on path: bytes}: names, plain arm64, iOS 17.0, 4 KiB signature that covers the other files."""
    need(set(files) == set(NEW), f'files in the bundle: {sorted(files)}')
    exe = files[EXE]; info = plistlib.loads(files[f'addons/{src.BUNDLE}.bundle/Info.plist'])
    need((info.get('NSPrincipalClass'), info.get('CFBundleExecutable'), info.get('CFBundleIdentifier'), info.get('MinimumOSVersion')) == (src.CLASS, src.BUNDLE, src.IDENTIFIER, '17.0'), f'Info.plist: {info}')
    magic, cpu, sub, kind, ncmds = struct.unpack_from('<5I', exe)
    need((magic, cpu, sub & 0xffffff, kind) == (0xfeedfacf, 0x0100000c, 0, 8), 'the plugin is not a plain arm64 bundle')
    at, version, sig = 32, None, None
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<II', exe, at)
        if cmd == 0x32: version = struct.unpack_from('<II', exe, at + 8)
        if cmd == 0x1d: sig = struct.unpack_from('<II', exe, at + 8)
        at += size
    need(version == (2, 17 << 16), f'platform and minimum version {version}, not iOS 17.0')
    need(src.CLASS.encode() + b'\0' in exe and b'NativeMetal.publish\0' in exe, 'the class name or the marker name is not in the plugin (patch 0001 missing?)')
    need(sig, 'the plugin is not signed')
    blob, found = exe[sig[0]:sig[0] + sig[1]], []
    for i in range(struct.unpack_from('>I', blob, 8)[0]):
        slot, off = struct.unpack_from('>II', blob, 12 + 8 * i)
        if slot == 0 or 0x1000 <= slot < 0x1005: found.append(off)
    need(len(found) == 1, f'{len(found)} code directories'); cd = blob[found[0]:]
    _, length, _, _, hashes, ident, special, count, limit, hsize, htype, _, page = struct.unpack_from('>9I4B', cd)
    need((hsize, htype, page) == (32, 2, 12), 'the signature is not SHA-256 with 4 KiB pages')
    need(limit == sig[0] and count == (limit + 4095) // 4096, 'the signature does not cover the whole plugin')
    for i in range(count): need(hashlib.sha256(exe[i * 4096:min((i + 1) * 4096, limit)]).digest() == cd[hashes + 32 * i:hashes + 32 * i + 32], f'page {i} differs from the signature')
    for slot, name in ((1, 'Info.plist'), (3, '_CodeSignature/CodeResources')):
        need(special >= slot and hashlib.sha256(files[f'addons/{src.BUNDLE}.bundle/{name}']).digest() == cd[hashes - 32 * slot:hashes - 32 * slot + 32], f'{name} differs from the signature')
    seal = plistlib.loads(files[f'addons/{src.BUNDLE}.bundle/_CodeSignature/CodeResources'])['files2']['LICENSE']
    need((seal if isinstance(seal, bytes) else seal['hash2']) == hashlib.sha256(files[f'addons/{src.BUNDLE}.bundle/LICENSE']).digest(), 'LICENSE differs from the signature')
    return trust.cdhash(exe)


def check(addon, owner, base_addon, base_owner):
    """The finished pair against today's: only the plugin is new."""
    files, base = trust.addon_files(addon), trust.addon_files(base_addon)
    need(set(files) == set(base) | set(NEW) | {MARKER[0]}, f'files: {sorted(set(files) ^ set(base))}')
    need(all(files[p] == base[p] for p in base), 'a file of today\'s add-on changed')
    need(files[MARKER[0]] == MARKER[1:] and all(files[p][0] == m for p, m in NEW.items()), 'marker or modes')
    cd = check_plugin({p: files[p][1] for p in NEW})
    om, bm = trust.modules(owner), trust.modules(base_owner)
    need(len(om) == len(bm) + 1 and [m for m, _ in om[:2] + om[3:]] == [m for m, _ in bm], 'today\'s trust modules are not all there, unchanged')
    need(len(om[2][1]) == 1 and om[2][1][0] == cd + bm[0][1][0][20:], 'the new trust module is not exactly the plugin\'s hash')
    need(all(cd != e[:20] for _, es in bm for e in es), 'the plugin\'s hash is already in today\'s list')
    return cd


def build(files, base_addon, base_owner):
    cd = check_plugin(files); base = trust.addon_files(base_addon); mods = [m for m, _ in trust.modules(base_owner)]
    addon = w4.pack([(p, mode, data) for p, (mode, data) in base.items()] + [(p, NEW[p], files[p]) for p in NEW] + [MARKER])
    module = struct.pack('<I', 2) + hashlib.sha256(b'amethyst g9a NativeMetal trust module ' + cd).digest()[:16] + struct.pack('<I', 1) + cd + trust.modules(base_owner)[0][1][0][20:]
    owner = w4.bundle(mods[:2] + [module] + mods[2:])
    need(check(addon, owner, base_addon, base_owner) == cd, 'check')
    return addon, owner, cd


def base_pair():
    for name, pin in BASE_PINS.items(): need(hashlib.sha256((BASE / name).read_bytes()).hexdigest() == pin, f'{BASE / name} is not the pinned one')
    return (BASE / 'asteroids-metal-w4.addon').read_bytes(), (BASE / 'owner-trust-w4.bundle').read_bytes()


def main():
    if len(sys.argv) != 3: sys.exit(__doc__)
    if sys.argv[1] == '--check':
        out = Path(sys.argv[2])
        try: cd = check((out / 'asteroids-metal-w4.addon').read_bytes(), (out / 'owner-trust-w4.bundle').read_bytes(), *base_pair())
        except (Bad, OSError) as e: sys.exit(f'FAIL make-g9a-addon --check: {e}')
        print(f'PASS g9a add-on: today\'s files and trust modules unchanged, NativeMetal {cd.hex()}'); return
    ci, out = Path(sys.argv[1]), Path(sys.argv[2])
    try:
        base_addon, base_owner = base_pair()
        inputs = (ci / 'inputs.txt').read_text()
        want = [f'nativemetal {src.COMMIT}', f'mesa {src.MESA_COMMIT}', *(f'patch {hashlib.sha256(p.read_bytes()).hexdigest()} {p.name}' for p in src.patches())]
        need(all(l in inputs.splitlines() for l in want), 'the CI run used other sources or patches than this tree')
        folder = ci / f'{src.BUNDLE}.bundle'; files = {f'addons/{src.BUNDLE}.bundle/{p.relative_to(folder).as_posix()}': p.read_bytes() for p in folder.rglob('*') if p.is_file()}
        for p, data in files.items(): need(f'{hashlib.sha256(data).hexdigest()}  {p[len("addons/"):]}' in inputs.splitlines(), f'{p} differs from the CI run\'s own list')
        imports = load('check-nativemetal-imports'); need(imports.report(*imports.macho(folder / src.BUNDLE)), 'iPadOS 17.7.11 lacks something the plugin asks for')
        addon, owner, cd = build(files, base_addon, base_owner)
        targets = {'asteroids-metal-w4.addon': addon, 'owner-trust-w4.bundle': owner, 'supplicant.cdhash': (BASE / 'supplicant.cdhash').read_bytes()}
        need(not any((out / n).exists() for n in [*targets, 'inputs.txt']), f'{out} has such files already: move them aside first')
    except Bad as e: sys.exit(f'FAIL make-g9a-addon: {e}. Nothing written.')
    out.mkdir(parents=True, exist_ok=True)
    for name, data in targets.items(): (out / name).write_bytes(data)
    (out / 'inputs.txt').write_text(inputs.rstrip('\n') + '\n' + ''.join(f'{hashlib.sha256(d).hexdigest()}  {n}\n' for n, d in targets.items()))
    print(f'PASS g9a add-on: {len(trust.addon_files(addon))} files, {len(addon)} bytes; today\'s {len(trust.addon_files(base_addon))} files and trust modules unchanged; NativeMetal {cd.hex()} -> {out}')


if __name__ == '__main__': main()
