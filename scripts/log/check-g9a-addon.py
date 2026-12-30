#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Test of make-g9a-addon.py and check-nativemetal-imports.py without the CI's plugin: a stand-in plugin is made and signed here (a small arm64 Mach-O with
a 4 KiB SHA-256 signature), joined with today's real pair, checked, and broken in every way the checks name. Nothing leaves the temporary memory."""
import hashlib, importlib.util, plistlib, struct, sys
from pathlib import Path

KIT = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('g9a', KIT / 'make-g9a-addon.py'); g = importlib.util.module_from_spec(spec); spec.loader.exec_module(g)
src, D = g.src, f'addons/{g.src.BUNDLE}.bundle/'


def sign(body, info, resources, page=12):
    n, ident = (len(body) + 4095) // 4096, b'org.rootstockos.NativeMetal\0'
    slots = [hashlib.sha256(resources).digest(), bytes(32), hashlib.sha256(info).digest()]   # -3, -2, -1
    head = 44 + len(ident); hashes = head + 96
    cd = struct.pack('>9I4BI', 0xfade0c02, hashes + 32 * n, 0x20001, 2, hashes, 44, 3, n, len(body), 32, 2, 0, page, 0) + ident + b''.join(slots) + \
        b''.join(hashlib.sha256(body[i * 4096:(i + 1) * 4096]).digest() for i in range(n))
    return struct.pack('>5I', 0xfade0cc0, 20 + len(cd), 1, 0, 20) + cd


def plugin(minos=17 << 16, sub=0, page=12, cls=src.CLASS, plist=None, names=None):
    info = plistlib.dumps(plist or dict(CFBundleIdentifier=src.IDENTIFIER, CFBundleExecutable=src.BUNDLE, NSPrincipalClass=cls, MinimumOSVersion='17.0')); lic = b'licence\n'
    res = plistlib.dumps({'files2': {'LICENSE': {'hash2': hashlib.sha256(lic).digest()}}})
    text = (names or (src.CLASS + '\0NativeMetal.publish\0')).encode(); size = 9000
    def body(siglen):
        b = struct.pack('<8I', 0xfeedfacf, 0x0100000c, sub, 8, 2, 40, 0, 0) + struct.pack('<6I', 0x32, 24, 2, minos, 0, 0) + struct.pack('<4I', 0x1d, 16, size, siglen)
        return (b + text).ljust(size, b'\1')
    n = len(sign(body(0), info, res, page)); b = body(n)
    return {D + src.BUNDLE: b + sign(b, info, res, page), D + 'Info.plist': info, D + 'LICENSE': lic, D + '_CodeSignature/CodeResources': res}


base_addon, base_owner = g.base_pair(); good = plugin(); failed = 0
addon, owner, cd = g.build(good, base_addon, base_owner)
print(f'PASS stand-in joined: {len(g.trust.addon_files(addon))} files, {len(g.trust.modules(owner))} trust modules')


def refused(what, call):
    global failed
    try: call()
    except (g.Bad, SystemExit) as e: print(f'PASS refused, {what}: {str(e)[:90]}')
    else: failed += 1; print(f'FAIL accepted: {what}')


def swap(files, **kw): return {**files, **{D + k: v for k, v in kw.items()}}
def flip(data, at): return data[:at] + bytes([data[at] ^ 1]) + data[at + 1:]


exe = good[D + src.BUNDLE]
for what, files in {'arm64e': plugin(sub=2), 'needs iOS 27': plugin(minos=27 << 16), '16 KiB signature': plugin(page=14), 'old class name in Info.plist': plugin(cls='NativeAdrenoMetalDevice'),
                    'plugin without the new names': plugin(names='NativeAdrenoMetalDevice\0'), 'one bit of the code changed': swap(good, NativeMetal=flip(exe, 5000)), 'LICENSE changed': swap(good, LICENSE=b'x'),
                    'Info.plist changed': {**good, D + 'Info.plist': good[D + 'Info.plist'].replace(b'</dict>', b'<key>a</key><true/></dict>')},
                    'a file too many': {**good, D + 'x': b''}, 'a file missing': {k: v for k, v in good.items() if not k.endswith('LICENSE')}}.items():
    refused(what, lambda: g.build(files, base_addon, base_owner))
now, mods = g.trust.addon_files(addon), [m for m, _ in g.trust.modules(owner)]
pack = lambda files: g.w4.pack([(p, m, d) for p, (m, d) in files.items()])
turnip = 'addons/NativeAdrenoMetal.bundle/libvulkan_freedreno.dylib'
ch = lambda a, o: (lambda: g.check(a, o, base_addon, base_owner))
refused("Turnip's library changed", ch(pack({**now, turnip: (0o755, flip(now[turnip][1], 100))}), owner))
refused('no marker', ch(pack({p: v for p, v in now.items() if p != g.MARKER[0]}), owner))
refused('plugin not executable', ch(pack({**now, g.EXE: (0o644, now[g.EXE][1])}), owner))
refused("a trust module of today's list missing", ch(addon, g.w4.bundle(mods[:3] + mods[4:])))
refused('no trust module for the plugin', ch(addon, base_owner))
refused("another plugin's hash in the trust module", ch(addon, g.w4.bundle(mods[:2] + [mods[2][:24] + flip(mods[2][24:44], 3) + mods[2][44:]] + mods[3:])))

imports = g.load('check-nativemetal-imports'); cache = imports.Cache()
libs = '/usr/lib/libSystem.B.dylib (x)\n/System/Library/Frameworks/Metal.framework/Metal (x)\n/System/Library/Frameworks/Foundation.framework/Foundation (x)\n'
line = lambda name, lib, weak='': f'                 (undefined) {weak}external {name} ({lib})\n'
base = line('_CC_SHA256', 'from libSystem') + line('_OBJC_CLASS_$__MTLDevice', 'dynamically looked up') + line('_CFRelease', 'from Foundation')
for what, text, l, want in (('all there', base, libs, (3, 0, 0)), ('an unknown name', base + line('_noSuchThing17', 'from libSystem'), libs, (3, 0, 1)), ('a class of iOS 26, weak', base + line('_OBJC_CLASS_$_MTLTensorDescriptor', 'from Metal', 'weak '), libs, (3, 1, 0)),
                         ('the right name from the wrong library', base + line('_CC_SHA256', 'from Metal'), libs, (3, 0, 1)), ('a library iPadOS 17 lacks', base, libs + '/System/Library/Frameworks/No.framework/No (x)\n', (3, 0, 1)),
                         ('an unknown line', base + 'garbage\n', libs, (3, 0, 1)), ('an empty report', '', libs, (0, 0, 1))):
    a, w, b = imports.check(text, l, cache); ok = (a, len(w), len(b)) == want; failed += not ok; print(('PASS' if ok else 'FAIL') + f' imports, {what}: {a} found, {len(w)} weak missing, {len(b)} missing')
print('check-g9a-addon:', 'FAIL' if failed else 'PASS'); sys.exit(1 if failed else 0)
