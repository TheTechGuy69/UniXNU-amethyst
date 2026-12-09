#!/usr/bin/env python3
"""W0 (PLAN-wifi.md section 21, Wi-Fi W0a): G7f-2t's archives with AmethystWifiW0.cpp added to the touch archive (touch-build-w0,
configs/w0.overlay; gated by amethyst-wifi=1). Host tests check-wifi-w0.c and check-touch-preset.c, the touch source checks, then the
touch archive and G7f-2k's GPU archive (unchanged). Symbol proof: the W0 object imports no UFS, SMEM-allocation, RPMh-send or IPCC
symbol, and holds exactly one device store site (the SPMI observer read command)."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
with tempfile.TemporaryDirectory() as tmp:
    for test, args in (('check-wifi-w0', []), ('check-touch-preset', [DEV / 'package/AmethystHomeOnce.cpp'])):
        exe = Path(tmp) / test
        subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', '-I', KIT, KIT / f'{test}.c', '-o', exe], check=True)
        print(subprocess.run([exe, *args], check=True, capture_output=True, text=True).stdout.strip(), flush=True)
for check in ('check-touch-snapshot.py', 'check-touch-goodix.py'):
    subprocess.run([sys.executable, '-I', KIT / check], check=True, cwd=KIT)
    print(f'PASS {check}', flush=True)
subprocess.run([sys.executable, KIT / 'build-touch.py'], check=True, env=dict(os.environ, AMETHYST_TOUCH_OUT='touch-build-w0'))
obj = KIT / 'touch-build-w0/AmethystWifiW0.touch.o'
undef = set(subprocess.run(['llvm-nm', '-u', obj], capture_output=True, text=True, check=True).stdout.split())
banned = [s for s in undef if any(k in s for k in ('native_ufs', 'smem_alloc', 'smem_write', 'qmp', 'ipcc', 'rpmh_active', 'rpmh_finish', 'scm', 'pas_'))]
if banned: raise SystemExit(f'W0 object imports {banned}')
dis = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', obj], capture_output=True, text=True, check=True).stdout
if dis.count('dsb\tsy') != 1: raise SystemExit(f'W0 object: {dis.count("dsb	sy")} dsb sy sites, expected 1 (the SPMI observer read command)')
print('PASS W0 symbol/store proof: no banned imports, one device store site', flush=True)
sys.exit(subprocess.run([sys.executable, KIT / 'build-gpu-g7f2k.py']).returncode)
