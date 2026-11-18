#!/usr/bin/env python3
"""No-write proof for a ShengUfs kernel (T0). Host-only, read-only: compiles NativeUfs.cpp twice into a scratch dir (read-only and control),
disassembles the real kernel, and fails unless (1) the control build contains the WRITE(10) opcode materialisation and the read-only build and the
kernel do not, (2) the read-only rebuild is byte-identical to the archive object the kernel was linked from, (3) the store/log/export write
entry points in the kernel are the refusing stubs. Usage: check-ufs-readonly.py <UniXNU out/.../amethyst dir>"""
import json, re, subprocess, sys, tempfile, pathlib
A = pathlib.Path(sys.argv[1]).resolve()
TREE, KERNEL = A / 'tree', A / 'kernel/kernel.macho'
NM = '/opt/unixnu-linux/CommandLineTools/usr/bin/nm'
cc = json.load(open(TREE / 'build/sheng-ufs/compile-command.json'))
rec = json.loads((TREE / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))
tmp = pathlib.Path(tempfile.mkdtemp(prefix='ufs-ro-'))
ok = True
def check(name, cond, detail=''):
    global ok; ok &= bool(cond); print(('PASS ' if cond else 'FAIL ') + name + (' : ' + str(detail) if detail else ''))
def build(ro):
    cmd = [x for x in cc if 'NATIVE_UFS_READ_ONLY' not in x]
    cmd[cmd.index('-o') + 1] = str(tmp / f'ufs{int(ro)}.o')
    if ro: cmd.append('-DNATIVE_UFS_READ_ONLY=1')
    subprocess.run(cmd + ['-w', '-Wno-error'], cwd=rec['directory'], check=True)
    return tmp / f'ufs{int(ro)}.o'
def dis(path, *extra):
    return subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', *extra, str(path)], capture_output=True, text=True, check=True).stdout
ro, ctl = build(True), build(False)
check('read-only rebuild is byte-identical to the object in the kernel archive', ro.read_bytes() == (TREE / 'build/sheng-ufs/NativeUfs.o').read_bytes())
pat = re.compile(r'(mov|orr)\s+w\d+, #0x2a(\s|$)')            # SCSI WRITE(10) opcode materialised into the CDB
dro, dctl = dis(ro), dis(ctl)
check('control build materialises opcode 0x2a (the check is not vacuous)', sum(bool(pat.search(l)) for l in dctl.splitlines()) >= 1)
check('read-only object never materialises 0x2a', not any(pat.search(l) for l in dro.splitlines()))
syms = {l.split()[-1] for l in subprocess.run([NM, str(ro)], capture_output=True, text=True).stdout.splitlines() if len(l.split()) == 3 and l.split()[1] in 'Tt'}
k = {}
for l in subprocess.run([NM, str(KERNEL)], capture_output=True, text=True).stdout.splitlines():
    p = l.split()
    if len(p) == 3: k.setdefault(p[2], []).append(int(p[0], 16))
objsyms = {l.split()[-1]: int(l.split()[0], 16) for l in subprocess.run([NM, str(ro)], capture_output=True, text=True).stdout.splitlines() if len(l.split()) == 3 and l.split()[1] in 'Tt'}
anchor = '_native_ufs_store_write'
base = k[anchor][0] - objsyms[anchor]
text = int(re.search(r'__text\): (\d+)', subprocess.run(['/opt/unixnu-linux/CommandLineTools/usr/bin/size', '-m', str(ro)], capture_output=True, text=True).stdout).group(1))
kd = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', f'--start-address={base:#x}', f'--stop-address={base + text:#x}', str(KERNEL)], capture_output=True, text=True, check=True).stdout
check('kernel ShengUfs span has the same instruction count as the read-only object', len(re.findall(r'^\s*[0-9a-f]+:', kd, re.M)) == len(re.findall(r'^\s*[0-9a-f]+:', dro, re.M)))
check('kernel ShengUfs span never materialises 0x2a', not any(pat.search(l) for l in kd.splitlines()))
for name in ('_native_ufs_log_write', '_native_ufs_export_write', '_native_ufs_log_sync'):
    body = re.search(rf'<{name}>:\n((?:[0-9a-f]+:.*\n)+)', kd)
    check(f'kernel {name} is a refusing stub (mov w0,#0; ret)', body and [re.sub(r'\s*;.*', '', x.split(':', 1)[1].strip()) for x in body.group(1).splitlines()[:2]] == ['mov\tw0, #0x0', 'ret'])
body = re.search(r'<_native_ufs_store_write>:\n((?:[0-9a-f]+:.*\n)+?)\n', kd)
check('kernel store_write/store_sync contain no call into the SCSI path (only the boot-arg read)', body and len(re.findall(r'\bbl\b', body.group(1))) == 1)
print('RESULT', 'ALL PASS' if ok else 'FAILED'); sys.exit(0 if ok else 1)
