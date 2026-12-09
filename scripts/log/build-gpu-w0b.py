#!/usr/bin/env python3
"""W0b (PLAN-wifi.md section 24): W0a's probe in mode 2 (amethyst-wifi=2): the two N3b pins first (APID by the ownership table, 12 SPMI
read commands, pin_verdict), the W0a hardware reads, then the firmware FAT on LUN 4 GPT entry 6 (sde6) read-only through
native_ufs_lun_read (new READ(10)-only export in drivers/ShengUfs/NativeUfs.cpp), SHA-256 against configs/wifi-fw-pins.txt, and the
wpss.mdt program headers (fw_verdict, separate). Host tests: check-wifi-w0.c, check-wifi-fat.c under ASan/UBSan on mtools FAT16 and
FAT32 images of the pinned file list, check-touch-preset.c, the touch source checks. Proofs: the pins header is current; the W0 object
imports no UFS symbol but native_ufs_lun_read and holds exactly one device store site (the SPMI read command); native_ufs_lun_read's body
calls only hostRead4k. Then the touch archive (touch-build-w0b) and G7f-2k's GPU archive (unchanged)."""
import os, re, subprocess, sys, tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
subprocess.run([sys.executable, KIT / 'gen-wifi-fw-pins.py', '--check'], check=True)
src = (DEV / 'drivers/ShengUfs/NativeUfs.cpp').read_text()
m = re.search(r'extern "C" int native_ufs_lun_read \(.*?\n\}\n', src, re.S)
if not m: raise SystemExit('native_ufs_lun_read missing from drivers/ShengUfs/NativeUfs.cpp')
calls = set(re.findall(r'\b([A-Za-z_]\w*)\s*\(', m.group(0))) - {'native_ufs_lun_read', 'if', 'while', 'static_cast'}
if calls != {'hostRead4k'}: raise SystemExit(f'native_ufs_lun_read calls {sorted(calls)}, expected only hostRead4k')
print('PASS native_ufs_lun_read: READ(10) only (calls hostRead4k and nothing else)', flush=True)
with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
    t = Path(tmp)
    for kind in ('fat16', 'fat32'):
        subprocess.run([sys.executable, KIT / 'make-wifi-fat-image.py', t / kind, kind], check=True, capture_output=True)
    san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
    subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', *san, '-I', KIT, KIT / 'check-wifi-fat.c', '-lcrypto', '-o', t / 'cwf'], check=True)
    r = subprocess.run([t / 'cwf', t / 'fat16.img', t / 'fat16.manifest', t / 'fat32.img', t / 'fat32.manifest'], capture_output=True, text=True)
    print(r.stdout.strip().splitlines()[-1], flush=True)
    if r.returncode: print(r.stdout, r.stderr); raise SystemExit('check-wifi-fat failed')
    for test, args in (('check-wifi-w0', []), ('check-touch-preset', [DEV / 'package/AmethystHomeOnce.cpp'])):
        exe = t / test
        subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', *san, '-I', KIT, KIT / f'{test}.c', '-o', exe], check=True)
        print(subprocess.run([exe, *args], check=True, capture_output=True, text=True).stdout.strip(), flush=True)
for check in ('check-touch-snapshot.py', 'check-touch-goodix.py'):
    subprocess.run([sys.executable, '-I', KIT / check], check=True, cwd=KIT)
    print(f'PASS {check}', flush=True)
subprocess.run([sys.executable, KIT / 'build-touch.py'], check=True, env=dict(os.environ, AMETHYST_TOUCH_OUT='touch-build-w0b'))
obj = KIT / 'touch-build-w0b/AmethystWifiW0.touch.o'
undef = set(subprocess.run(['llvm-nm', '-u', obj], capture_output=True, text=True, check=True).stdout.split())
ufs = sorted(s for s in undef if 'native_ufs' in s)
if ufs != ['_native_ufs_lun_read']: raise SystemExit(f'W0 object UFS imports {ufs}, expected only _native_ufs_lun_read')
banned = [s for s in undef if any(k in s for k in ('smem_alloc', 'smem_write', 'qmp', 'ipcc', 'rpmh_active', 'rpmh_finish', 'scm', 'pas_'))]
if banned: raise SystemExit(f'W0 object imports {banned}')
dis = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', obj], capture_output=True, text=True, check=True).stdout
if dis.count('dsb\tsy') != 1: raise SystemExit(f'W0 object: {dis.count("dsb	sy")} dsb sy sites, expected 1 (the SPMI observer read command)')
print('PASS W0b symbol/store proof: UFS import = native_ufs_lun_read only, no banned imports, one device store site', flush=True)
sys.exit(subprocess.run([sys.executable, KIT / 'build-gpu-g7f2k.py']).returncode)
