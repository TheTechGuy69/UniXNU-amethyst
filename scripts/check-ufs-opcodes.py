#!/usr/bin/env python3
"""Per-opcode SCSI CDB scan of the ShengUfs code in a final kernel (T0 no-write proof, part 2). Host-only, read-only.

Two encodings carry a CDB opcode in this driver, and both are scanned:
  A. constant-pool templates (`l___const.<fn>.<var>` symbols, e.g. the SYNCHRONIZE CACHE `{0x35}` array): the template's first byte is the opcode;
  B. computed CDBs (`{0x28, 0, lba>>24, ...}`): the compiler emits `mov wN, #opcode` followed by a store of wN into the stack frame ([sp/x29]).
     A hit is a mov/movz whose value equals the opcode and which is stored (strb/strh/str/stur/stp) within 6 instructions before wN is redefined. cmp/ccmp/add immediates are not counted.
Method, so that "no hits" is not vacuous (same idea as check-ufs-readonly.py):
  1. a SYNTHETIC control, compiled here in both encodings for every scanned opcode, must be detected by the scanner for every opcode and encoding;
  2. the real CONTROL build (NATIVE_UFS_READ_ONLY=0) must show the write opcodes it really contains (0x2a, 0x35);
  3. the read-only object and the kernel's ShengUfs span are then scanned and every hit is printed with its function.
Usage: check-ufs-opcodes.py <UniXNU out/.../amethyst dir>      Exit 0 only if every forbidden opcode is absent from the kernel span."""
import json, re, subprocess, sys, tempfile, pathlib
A = pathlib.Path(sys.argv[1]).resolve()
TREE, KERNEL = A / 'tree', A / 'kernel/kernel.macho'
NM = '/opt/unixnu-linux/CommandLineTools/usr/bin/nm'
SIZE = '/opt/unixnu-linux/CommandLineTools/usr/bin/size'
CLANG = '/opt/unixnu-linux/llvm/bin/clang-24'
FORBIDDEN = {0x04: 'FORMAT UNIT', 0x35: 'SYNCHRONIZE CACHE(10)', 0x91: 'SYNCHRONIZE CACHE(16)', 0x41: 'WRITE SAME(10)', 0x93: 'WRITE SAME(16)',
             0x42: 'UNMAP', 0x8a: 'WRITE(16)', 0xaa: 'WRITE(12)', 0x2e: 'WRITE AND VERIFY(10)', 0x8e: 'WRITE AND VERIFY(16)',
             0x2a: 'WRITE(10)', 0x0a: 'WRITE(6)', 0x3b: 'WRITE BUFFER'}
ALLOWED = {0x00: 'TEST UNIT READY', 0x12: 'INQUIRY', 0x1b: 'START STOP UNIT', 0x25: 'READ CAPACITY(10)', 0x28: 'READ(10)'}
ok = True
def check(name, cond, detail=''):
    global ok; ok &= bool(cond); print(('PASS ' if cond else 'FAIL ') + name + (' : ' + str(detail) if detail else ''))
def run(*a): return subprocess.run(a, capture_output=True, text=True, check=True).stdout

STORE = re.compile(r'^(strb|strh|str|stur|sturb|sturh|stp)\s+(.*)$')
def scan_mov(dis):
    """-> list of (function, address, opcode) for computed-CDB candidates."""
    insns, func, hits = [], '?', []
    for l in dis.splitlines():
        m = re.match(r'^[0-9a-f]+ <(.+)>:$', l)
        if m: func = m.group(1); continue
        m = re.match(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$', l)
        if m: insns.append((func, int(m.group(1), 16), m.group(2), re.sub(r'\s*;.*', '', m.group(3))))
    for i, (f, a, mn, ops) in enumerate(insns):
        m = re.match(r'^([wx]\d+), #(0x[0-9a-f]+|\d+)$', ops)
        if mn not in ('mov', 'movz') or not m: continue
        v = int(m.group(2), 0)
        if v not in FORBIDDEN and v not in ALLOWED: continue
        reg = m.group(1)[1:]
        for f2, a2, mn2, ops2 in insns[i + 1:i + 7]:
            if f2 != f: break
            if STORE.match(mn2 + ' ' + ops2):
                # a CDB is a local array: the store must go to the stack frame, and the register must be the stored value
                if re.search(rf'[wx]{reg}\b', ops2.split('[')[0]) and re.search(r'\[(sp|x29)\b', ops2): hits.append((f, a, v))
                if re.search(rf'[wx]{reg}\b', ops2.split('[')[0]): break
            elif mn2 not in ('cmp', 'ccmp', 'cmn', 'tst', 'b', 'cbz', 'cbnz', 'tbz', 'tbnz') and re.match(rf'[wx]{reg}\b', ops2):
                break   # register redefined before any store
    return hits
def const_templates(obj, section_dump, syms):
    """-> list of (symbol, opcode) from `l___const.*` templates."""
    mem = {}
    for l in section_dump.splitlines():
        m = re.match(r'^ ([0-9a-f]+) ((?:[0-9a-f]{2,8} ?)+)', l)
        if not m: continue
        raw = bytes.fromhex(m.group(2).replace(' ', '')); base = int(m.group(1), 16)
        for i, b in enumerate(raw): mem[base + i] = b
    out = []
    for addr, name in syms:
        if name.startswith('l___const') and addr in mem: out.append((name, mem[addr]))
    return out
def obj_report(path):
    dis = run('llvm-objdump', '-d', '--no-show-raw-insn', str(path))
    syms = [(int(l.split()[0], 16), l.split()[2]) for l in run(NM, '-n', str(path)).splitlines() if len(l.split()) == 3]
    consts = const_templates(path, run('llvm-objdump', '-s', '-j', '__const', str(path)), syms)
    return scan_mov(dis), consts

tmp = pathlib.Path(tempfile.mkdtemp(prefix='ufs-opc-'))
# 1. synthetic control: every scanned opcode, both encodings
src = ['extern "C" void sink(const unsigned char *);', 'extern "C" unsigned lba;']
for op in list(FORBIDDEN) + list(ALLOWED):
    src.append(f'extern "C" void tmpl_{op:02x}() {{ const unsigned char cdb[10] = {{ {op:#x} }}; sink(cdb); }}')
    src.append(f'extern "C" void comp_{op:02x}() {{ unsigned char cdb[10] = {{ {op:#x}, 0, (unsigned char)(lba >> 24), (unsigned char)(lba >> 16), (unsigned char)(lba >> 8), (unsigned char)lba, 0, 0, 1, 0 }}; sink(cdb); }}')
(tmp / 'synth.cpp').write_text('\n'.join(src) + '\n')
subprocess.run([CLANG, '-target', 'arm64-apple-ios17.0', '-O2', '-c', str(tmp / 'synth.cpp'), '-o', str(tmp / 'synth.o')], check=True)
sm, sc = obj_report(tmp / 'synth.o')
for op, name in FORBIDDEN.items():
    check(f'scanner sensitivity 0x{op:02x} {name}: computed encoding', any(h[2] == op and h[0] == f'comp_{op:02x}' or h[2] == op and f'comp_{op:02x}' in h[0] for h in sm))
    check(f'scanner sensitivity 0x{op:02x} {name}: constant-template encoding', any(c[1] == op and f'tmpl_{op:02x}' in c[0] for c in sc) or any(h[2] == op and f'tmpl_{op:02x}' in h[0] for h in sm))

# 2. real control and read-only objects, built from the tree's own compile command
cc = json.load(open(TREE / 'build/sheng-ufs/compile-command.json'))
rec = json.loads((TREE / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))
def build(ro):
    cmd = [x for x in cc if 'NATIVE_UFS_READ_ONLY' not in x]; out = tmp / f'ufs{int(ro)}.o'
    cmd[cmd.index('-o') + 1] = str(out)
    if ro: cmd.append('-DNATIVE_UFS_READ_ONLY=1')
    subprocess.run(cmd + ['-w', '-Wno-error'], cwd=rec['directory'], check=True); return out
ro_o, ctl_o = build(True), build(False)
check('read-only rebuild is byte-identical to the archive object the kernel was linked from', ro_o.read_bytes() == (TREE / 'build/sheng-ufs/NativeUfs.o').read_bytes())
cm, cconst = obj_report(ctl_o)
check('real control build contains WRITE(10) 0x2a (computed encoding)', any(h[2] == 0x2a for h in cm))
check('real control build contains SYNCHRONIZE CACHE(10) 0x35 (constant template)', any(c[1] == 0x35 for c in cconst))
rm, rconst = obj_report(ro_o)

# 3. the kernel's ShengUfs span (same method as check-ufs-readonly.py)
osyms = {l.split()[-1]: int(l.split()[0], 16) for l in run(NM, str(ro_o)).splitlines() if len(l.split()) == 3 and l.split()[1] in 'Tt'}
ksyms = {}
for l in run(NM, str(KERNEL)).splitlines():
    p = l.split()
    if len(p) == 3: ksyms.setdefault(p[2], []).append(int(p[0], 16))
anchor = '_native_ufs_store_write'
base = ksyms[anchor][0] - osyms[anchor]
text = int(re.search(r'__text\): (\d+)', run(SIZE, '-m', str(ro_o))).group(1))
kd = run('llvm-objdump', '-d', '--no-show-raw-insn', f'--start-address={base:#x}', f'--stop-address={base + text:#x}', str(KERNEL))
km = scan_mov(kd)
def segments(path):
    """Mach-O 64 segment map: [(vmaddr, vmsize, fileoff, filesize)]."""
    import struct
    d = open(path, 'rb').read(); ncmds = struct.unpack_from('<I', d, 16)[0]; off = 32; segs = []
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<II', d, off)
        if cmd == 0x19: segs.append(struct.unpack_from('<QQQQ', d, off + 24))
        off += size
    return d, segs
kdata, ksegs = segments(KERNEL)
def kread(addr, n):
    for va, vs, fo, fs in ksegs:
        if va <= addr < va + min(vs, fs) and fs: return kdata[fo + addr - va: fo + addr - va + n]
    return b''
kconst = []
for name, addrs in ksyms.items():
    if name.startswith('l___const') and len(addrs) == 1:
        b0 = kread(addrs[0], 1)
        if b0: kconst.append((name, b0[0], addrs[0]))
obj_const_names = {n for n, _ in rconst}
kconst_ours = [(n, op) for n, op, a in kconst if n in obj_const_names]
check('all read-only-object CDB templates are found in the kernel with the same first byte', sorted(kconst_ours) == sorted(rconst), f'{len(kconst_ours)} of {len(rconst)}')

print('\n== Per-opcode result for the final kernel (ShengUfs span %#x..%#x)' % (base, base + text))
for op, name in FORBIDDEN.items():
    kh = [h for h in km if h[2] == op]; kc = [c for c in kconst_ours if c[1] == op]
    check(f'0x{op:02x} {name}: absent from the kernel span (mov+store hits {len(kh)}, const templates {len(kc)})', not kh and not kc, kh or kc or '')
print('\n== Every CDB opcode present in the kernel span (computed + templates):')
seen = {}
for f, a, op in km: seen.setdefault(op, []).append(f)
for n, op in kconst_ours: seen.setdefault(op, []).append(n)
for op in sorted(seen):
    print(f'  0x{op:02x} {ALLOWED.get(op, FORBIDDEN.get(op, "?"))}: ' + ', '.join(sorted(set(seen[op]))))
print('\nRESULT', 'ALL PASS' if ok else 'FAILED'); sys.exit(0 if ok else 1)
