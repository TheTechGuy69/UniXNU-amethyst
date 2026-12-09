#!/usr/bin/env python3
"""Host-test helper for W0b (PLAN-wifi.md section 24): builds FAT images with mtools (an independent FAT writer) holding every pinned
file name and size under image/qca6750, with dummy deterministic contents, and a valid ELF32 wpss.mdt whose program headers match the
pinned wpss.bNN sizes (b11 absent: p_filesz 0; b01 the hash segment). Writes <out>.img and <out>.manifest (sha256 size name).
Usage: make-wifi-fat-image.py <out-prefix> fat16|fat32"""
import hashlib, struct, subprocess, sys
from pathlib import Path
KIT = Path(__file__).resolve().parent
pins = [l.split() for l in (KIT.parents[1] / 'configs/wifi-fw-pins.txt').read_text().splitlines() if l.strip() and not l.startswith('#')]
sizes = {n: int(s) for _, s, n in pins}
out, kind = Path(sys.argv[1]), sys.argv[2]
def dummy(name, size):
    b = bytearray(); i = 0
    while len(b) < size: b += hashlib.sha256(f'{name}:{i}'.encode()).digest(); i += 1
    return bytes(b[:size])
def mdt(size):
    segs = sorted(int(n[6:]) for n in sizes if n.startswith('wpss.b'))
    ph = []
    for i in range(max(segs) + 1):
        fs = sizes.get(f'wpss.b{i:02d}', 0)
        typ = 0 if i == 0 else 1                       # 0: the header segment (PT_NULL), loads after
        flags = (2 << 24) if i == 1 else 0x7           # b01 = hash segment
        ph.append(struct.pack('<8I', typ, 0, 0x8a000000 + i * 0x100000, 0x8a000000 + i * 0x100000, fs, fs, flags, 0x1000))
    eh = b'\x7fELF' + bytes([1, 1, 1, 0]) + bytes(8) + struct.pack('<HHIIIIIHHHHHH', 2, 164, 1, 0, 52, 0, 0, 52, 32, len(ph), 0, 0, 0)
    body = eh + b''.join(ph)
    return (body + dummy('wpss.mdt', size))[:size]
img = out.with_suffix('.img')
img.write_bytes(bytes(64 << 20 if kind == 'fat16' else 300 << 20))
fmt = ['mformat', '-i', str(img)] + (['-F', '-S', '5', '-c', '1', '-T', str((300 << 20) // 4096)] if kind == 'fat32' else ['-c', '8']) + ['::']
subprocess.run(fmt, check=True)
for d in ('::image', '::image/qca6750', '::verinfo'): subprocess.run(['mmd', '-i', str(img), d], check=True)
tmp = out.with_suffix('.d'); tmp.mkdir(exist_ok=True)
man = []
for name in sorted(sizes):
    data = mdt(sizes[name]) if name == 'wpss.mdt' else dummy(name, sizes[name])
    (tmp / name).write_bytes(data)
    man.append(f'{hashlib.sha256(data).hexdigest()} {len(data)} {name}')
subprocess.run(['mcopy', '-i', str(img), '-o'] + [str(tmp / n) for n in sorted(sizes)] + ['::image/qca6750/'], check=True)
(tmp / 'extra_not_pinned.bin').write_bytes(b'x' * 100)
subprocess.run(['mcopy', '-i', str(img), str(tmp / 'extra_not_pinned.bin'), '::image/qca6750/'], check=True)
out.with_suffix('.manifest').write_text('\n'.join(man) + '\n')
print(f'{img} {kind}: {len(man)} pinned files + 1 extra')
