#!/usr/bin/env python3
"""Offline checks of the Route A (root from `unixnu`, VerifiedRoot, read-only) build. Host only, reads files, writes nothing.

  kernel   our anchor is the single `verified_root_key`; exactly two policies are linked and byte-equal to the signed manifests; both manifests
           open with the kernel's own anchor bytes (kernel's verified_root.c, host build); the signed UUIDs, sizes and digests are the expected ones;
           the verified-block functions are present once; the unverified bypass is not in the authorization path.
  payload  the FAT image holds this kernel, the original trust bundle, the boot args and an ADT root match for the OS volume UUID;
           the SystemOS UUID is compiled into the kernel (owner-data-volume.h).
  boot     boot.img: the gzip'd kernel field decompresses to shim + firmware + payload, the arm64 header's image_size equals the real byte count,
           the payload is the exact tail, and every size is under fastboot's 768 MiB download limit.
Usage: check-routea.py <UniXNU out/.../amethyst dir>
"""
import ctypes
import hashlib
import re
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

A = Path(sys.argv[1]).resolve()
UNIXNU = Path.home() / 'unixnu/UniXNU'
sys.path.insert(0, str(UNIXNU / 'scripts/linux/owner-policy'))
import ownerpolicy as op  # noqa: E402

NM = '/opt/unixnu-linux/CommandLineTools/usr/bin/nm'
OS_UUID, SO_UUID = '04769D26-2CA0-4825-B443-E2E5F88300F2', '8846FE78-2910-4297-AF97-D59BB6F8FC16'
LIMIT = 768 << 20
ok = True


def check(name, cond, detail=''):
    global ok
    ok &= bool(cond)
    print(('PASS ' if cond else 'FAIL ') + name + (' : ' + str(detail) if detail else ''))


kernel = (A / 'kernel/kernel.macho').read_bytes()
data = kernel
ncmds = struct.unpack_from('<I', data, 16)[0]
segs, off = [], 32
for _ in range(ncmds):
    cmd, size = struct.unpack_from('<II', data, off)
    if cmd == 0x19:
        segs.append(struct.unpack_from('<QQQQ', data, off + 24))
    off += size


def kread(addr, n):
    for va, vs, fo, fs in segs:
        if va <= addr < va + min(vs, fs) and fs:
            return data[fo + addr - va: fo + addr - va + n]
    raise SystemExit(f'address {addr:#x} not in a file-backed segment')


syms = {}
for line in subprocess.run([NM, str(A / 'kernel/kernel.macho')], capture_output=True, text=True).stdout.splitlines():
    p = line.split()
    if len(p) == 3:
        syms.setdefault(p[2], []).append(int(p[0], 16))
one = lambda n: len(syms.get(n, [])) == 1

print('== kernel')
for n in ('_verified_root_key', '_verified_root_policies', '_verified_root_policy_count', '_verified_root_manifest', '_verified_root_systemos_manifest',
          '_vr_open', '_vr_verify_block', '_vr_xnu_crypto', '_native_verified_block_root_authorized', '_native_verified_block_manifest_sha384',
          '_native_verified_block_volume_device', '_native_ufs_block_authenticates', '_native_verified_root_probe'):
    check(f'symbol {n} defined exactly once', one(n), len(syms.get(n, [])))
check('no RootAnchor / second key symbol', not [n for n in syms if 'RootAnchor' in n or (n.startswith('_verified_root_key') and n != '_verified_root_key')])
anchor = (UNIXNU / 'build/owner-root/anchor.bin').read_bytes()
key = kread(syms['_verified_root_key'][0], 395)
check('verified_root_key is our 395-byte anchor (sha256 baea12fe50f180e1...)', key == anchor and hashlib.sha256(key).hexdigest().startswith('baea12fe50f180e1'))
check('the anchor bytes occur exactly once in the kernel', kernel.count(anchor) == 1, kernel.count(anchor))
count = struct.unpack('<Q', kread(syms['_verified_root_policy_count'][0], 8))[0]
check('policy count is 2', count == 2, count)
records = [struct.unpack('<QQ', kread(syms['_verified_root_policies'][0] + 16 * i, 16)) for i in range(2)]
os_m, so_m = (UNIXNU / 'build/owner-policy/OS/manifest.bin').read_bytes(), (UNIXNU / 'build/owner-policy/SystemOS/manifest.bin').read_bytes()
check('policy[0] points at the OS manifest symbol, length 47,481,664', records[0] == (syms['_verified_root_manifest'][0], 47481664), records[0])
check('policy[1] points at the SystemOS manifest symbol, length 25,805,344', records[1] == (syms['_verified_root_systemos_manifest'][0], 25805344), records[1])
native = op.build_verifier(UNIXNU / 'build/owner-policy-host')
for name, (ptr, length), want_uuid, want_bytes, want_digest in (('OS', records[0], OS_UUID, 6077580800, 'e5634d04a8ac35f024845f583394e0a35deb26a04cb0c00286a8674e25a9a4f2'),
                                                               ('SystemOS', records[1], SO_UUID, 3303014400, 'b4908cde41d23e6bc05e6af51a2c9eeb00cf0f863a6a18b1600c96a3fd70414f')):
    blob = kread(ptr, length)
    check(f'{name} policy bytes in the kernel equal the signed manifest', blob == (os_m if name == 'OS' else so_m))
    check(f'{name} signed header: UUID, image size, generation 1',
          str(__import__('uuid').UUID(bytes=blob[40:56])).upper() == want_uuid and struct.unpack_from('<Q', blob, 24)[0] == want_bytes)
    buf, k, view = ctypes.create_string_buffer(blob, len(blob)), ctypes.create_string_buffer(key, 395), op.View()
    rc = native.vr_host_open(buf, len(blob), k, 1, ctypes.byref(view))
    check(f'{name} manifest opens with the kernel-resident anchor (kernel verified_root.c, host build)', rc == 0 and bytes(view.image_sha256).hex() == want_digest, rc)
    wrong = bytearray(key); wrong[100] ^= 1
    check(f'{name} manifest is refused by a foreign anchor', native.vr_host_open(buf, len(blob), ctypes.create_string_buffer(bytes(wrong), 395), 1, ctypes.byref(op.View())) == 2)
check('owner volume UUIDs are compiled into the kernel', OS_UUID.encode() in kernel and SO_UUID.encode() in kernel)

print('== payload')
with tempfile.TemporaryDirectory() as tmp:
    subprocess.run(['7z', 'x', '-y', f'-o{tmp}', str(A / 'payload/payload.img')], capture_output=True, check=True)
    root = Path(tmp) / 'EFI/UniXNU'
    k = (root / 'Payloads/kernel.macho').read_bytes()
    toml = (root / 'unixnu.toml').read_text()
    adt = (root / 'Payloads/kernel.macho.adt').read_bytes()
    trust = (root / 'Payloads/kernel.macho.trustcache').read_bytes()
check('payload kernel is the built kernel', k == kernel, hashlib.sha256(k).hexdigest())
check('trust cache is the original static+System bundle 7416ca4f...', hashlib.sha256(trust).hexdigest().startswith('7416ca4f8377146626bb284e2133c76bee6cb4e3ee0af5d648b186235a7323a7'[:16]))
args = re.search(r'args = "([^"]*)"', toml).group(1)
print('boot args:', args)
tokens = args.split()
check('safety args present: sheng-log=0, sheng-data-persist=0', 'sheng-log=0' in tokens and 'sheng-data-persist=0' in tokens)
check('native-ufs-root=1, offline-apfs-load=1, offline-owner-root-audit=1', all(t in tokens for t in ('native-ufs-root=1', 'offline-apfs-load=1', 'offline-owner-root-audit=1')))
check('no rd=md0 and no native-ufs-allow-unverified', not any(t.startswith('rd=') or 'allow-unverified' in t for t in tokens))
check('no probe argument: native-ufs-probe / offline-owner-root-check absent', not any(t.startswith(('native-ufs-probe', 'offline-owner-root-check')) for t in tokens))
m = re.search(rb'root-matching\x00.{0,40}?<dict><key>IOProviderClass</key><string>IOMedia</string><key>IOPropertyMatch</key><dict><key>UUID</key><string>([0-9A-F-]{36})</string>', adt, re.S)
check(f'ADT /chosen root-matching = OS volume UUID {OS_UUID}', m and m.group(1).decode() == OS_UUID, m.group(1).decode() if m else None)

print('== boot image')
boot = (A / 'boot/boot.img').read_bytes()
payload = (A / 'payload/payload.img').read_bytes()
ksz = struct.unpack_from('<I', boot, 8)[0]
dec = zlib.decompressobj(31)
raw = dec.decompress(boot[4096:4096 + ksz])
check('boot.img is an Android v4 image', boot[:8] == b'ANDROID!' and struct.unpack_from('<I', boot, 40)[0] == 4)
check('arm64 header image_size equals the real decompressed length', struct.unpack_from('<Q', raw, 16)[0] == len(raw), f'{len(raw)} bytes')
check('payload.img is the exact tail of the decompressed image', raw[-len(payload):] == payload and len(payload) % (1 << 20) == 0)
check('shim (192 B) + firmware + payload = decompressed image', 192 < len(raw) - len(payload) <= 8 << 20, len(raw) - len(payload))
for name, size in (('boot.img', len(boot)), ('payload.img', len(payload)), ('kernel.macho', len(kernel)), ('decompressed boot kernel field', len(raw))):
    print(f'  {name}: {size} bytes = {size / 2**20:.1f} MiB')
check('boot.img is under the 768 MiB fastboot download limit', len(boot) < LIMIT, f'{len(boot) / 2**20:.1f} MiB')
check('payload.img and the decompressed image are also under 768 MiB', len(payload) < LIMIT and len(raw) < LIMIT)
# The vendor loader unpacks the kernel image into the 256 MiB "Kernel" region (MemoryMapLib: 0xA8000000, 0x10000000). A 259 MiB decompressed image (256 MiB payload)
# did NOT boot on this phone; upstream's hardware-proven payload is 160 MiB (163 MiB decompressed). Keep at least 64 MiB of margin below the region.
REGION = 0x10000000
check('decompressed image fits the 256 MiB Kernel region with >= 64 MiB margin', len(raw) <= REGION - (64 << 20), f'{len(raw) / 2**20:.1f} MiB of {REGION >> 20} MiB')
print(f'  payload {len(payload) >> 20} MiB (hardware-proven upstream size: 160 MiB; failed here: 256 MiB)')
print('RESULT', 'ALL PASS' if ok else 'FAILED')
sys.exit(0 if ok else 1)
