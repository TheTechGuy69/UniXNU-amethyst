#!/usr/bin/env python3
"""W1 (PLAN-wifi.md sections 29-30): amethyst-wifi=4 = the W0b survey, then AmethystWifiW1.cpp: firmware read once + pins/SHA-256, the
read-only gates, the sleep clock (kept), WL_EN, SMEM 616, SMP2P, IPCC, QMP load_state, ARC cx/mx 384 (TCS 1), PAS 6 init/setup/load/auth,
ready <= 5 s, GLINK IPCRTR + QRTR, WLFW 69, a 60 s watch, "AMETHYST WIFI: w1 done ...". No shutdown, no undo, no retries.
Host tests: check-wifi-w1.c (engine faults at every step, gates, SCM table, SMEM/SMP2P, QMP model AOP, GLINK/QRTR loopback, firmware
layout from the pinned sizes; ASan/UBSan) and its mutants (each must fail); then build-gpu-n3b.py with the touch output touch-build-w1
(N3b + keep-mode tests and mutants, W0b tests, touch checks, the touch archive, the N3b object proof, the G7f-2k GPU archive).
Proofs here: W1 source (no PAS shutdown anywhere, x0 only from aw1_scm_fn, one SMC call, TLMM = pin 44's page, no load_state off, no
un-vote, no retry in the firmware read), W1 object (one branch to sheng_smc_call, inside scmCall; 0x42000206 nowhere; the three table ids
present; exactly 4 guarded store sites, in tlmmStore/mutexStore/ipccStore/rscStore; no UFS or SPMI imports), and the link (sheng_smc_call
undefined in the touch archive, defined in the G7f-2k GPU archive)."""
import os, re, struct, subprocess, sys, tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
HDR = KIT / 'AmethystWifiW1.h'
LIBS = ['QcomSmem.c', 'QcomSmp2p.c', 'QcomQmp.c', 'QcomGlink.c', 'QcomQrtr.c', 'QcomMdt.c']
TOUCH_OUT = os.environ.get('AMETHYST_W1_TOUCH_OUT', 'touch-build-w1')   # build-gpu-w2.py: touch-build-w2
# (description, old, new): each mutated header must make check-wifi-w1 fail
MUTANTS = [
    ('engine continues after a failure', 'if (rc == 0) continue;', 'if (rc == 0 || s < 16) continue;'),
    ('DSP STATE UNKNOWN from a later step', '#define AW1_FIRST_PAS 9u', '#define AW1_FIRST_PAS 10u'),
    ('crash reason from a later step', 'if (s >= 12 && io->crash)', 'if (s >= 13 && io->crash)'),
    ('unknown flag never set', 'r->unknown = 1;', ''),
    ('carveout gate open', 'return base + bytes <= phys_base || base >= phys_base + phys_size;', 'return 1;'),
    ('carveout edge off by one', 'return base + bytes <= phys_base ||', 'return base + bytes < phys_base ||'),
    ('TLMM pre level not checked', 'return (cfg & 0x7ffu) == 0x001u && !(io & 2u);', 'return (cfg & 0x7ffu) == 0x001u;'),
    ('TLMM post level not checked', 'return (cfg & 0x7ffu) == 0x200u && (io & 2u);', 'return (cfg & 0x7ffu) == 0x200u;'),
    ('TLMM store offsets widened', 'return off == 0u || off == 4u;', 'return off < 0x10u;'),
    ('RSC IRQ_CLEAR any bit', 'return value == (1u << AW1_TCS);', 'return 1;'),
    ('RSC window two TCSs', 'off < lo + tcs_stride &&', 'off < lo + 2 * tcs_stride &&'),
    ('IPCC RECV_DISABLE allowed', 'return off == 0x0cu || off == 0x14u || off == 0x1cu;', 'return off == 0x0cu || off == 0x14u || off == 0x18u || off == 0x1cu;'),
    ('doorbell signals not checked', '(signal == AW1_SIGNAL_GLINK || signal == AW1_SIGNAL_SMP2P)', '1'),
    ('running WPSS not refused', 'return !have_in || slave == 0u;', 'return 1;'),
    ('piece size not checked', '(uint64_t)file_size[i] != piece_size[i] || ', ''),
    ('piece pin not checked', ' || pin_size[i] != file_size[i]', ''),
    ('file for an empty header accepted', 'if (file_size[i] >= 0) return -(1 + (int)i); ', ''),
    ('SHA compare always equal', 'return d == 0;}', 'return 1;}'),
    ('SCM table holds the shutdown', '0x42000205u};', '0x42000206u};'),
    ('SCM PAS id not checked', ' && pas == AW1_PAS;', ';'),
    ('SCM call index not checked', 'return call < AW1_SCM_COUNT && pas', 'return pas'),
    ('init_image argument types wrong', '{0x82u, 0x03u, 0x01u}', '{0x22u, 0x03u, 0x01u}'),
    ('WLFW instance 0 not found', 'if (s == 15 && rc >= 0)', 'if (s == 15 && rc > 0)'),
]


def compile_run(src_dir, out):
    # a mutant that drops a check leaves a parameter unused: not an error here (the base must still pass -Wall -Wextra -Werror)
    relax = [] if src_dir == KIT else ['-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-unused-but-set-variable']
    subprocess.run(['clang', '-Wall', '-Wextra', '-Werror', *relax, *SAN, '-I', src_dir, '-I', KIT, src_dir / 'check-wifi-w1.c',
                    *[KIT / l for l in LIBS], '-o', out], check=True, capture_output=True, text=True)
    return subprocess.run([out], capture_output=True, text=True)


with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
    t = Path(tmp)
    r = compile_run(KIT, t / 'cw1')
    if r.returncode: print(r.stdout, r.stderr); raise SystemExit('check-wifi-w1 failed')
    print(r.stdout.strip(), flush=True)
    base = HDR.read_text()
    caught = 0
    for i, (what, old, new) in enumerate(MUTANTS):
        if base.count(old) != 1: raise SystemExit(f'mutant "{what}": anchor found {base.count(old)} times (header changed?)')
        d = t / f'm{i}'; d.mkdir()
        (d / 'AmethystWifiW1.h').write_text(base.replace(old, new))
        (d / 'check-wifi-w1.c').write_text((KIT / 'check-wifi-w1.c').read_text())
        try:
            m = compile_run(d, d / 'cw1')
            ok = m.returncode != 0
        except subprocess.CalledProcessError:
            print(f'  mutant {i + 1:2} {what}: DOES NOT COMPILE (proves nothing; fix the mutant)', flush=True)
            continue
        print(f'  mutant {i + 1:2} {what}: {"caught" if ok else "SURVIVED"}', flush=True)
        caught += ok
    if caught != len(MUTANTS): raise SystemExit(f'check-wifi-w1: {len(MUTANTS) - caught} mutants survived or did not compile')
    print(f'PASS check-wifi-w1 mutants: {caught}/{len(MUTANTS)} caught', flush=True)

# ---- W1 source proof
def strip(path):
    text = path.read_text()
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    return re.sub(r'//[^\n]*', '', text)
w1 = strip(KIT / 'AmethystWifiW1.cpp')
w1h = strip(HDR)
for bad in ('SHUTDOWN', '0x42000206', 'qcom_scm_fn(', 'smc #', 'smc\t', 'val: off', 'IOSleep(pauses'):
    if bad in w1 or bad in w1h: raise SystemExit(f'W1 source contains "{bad}"')
if w1.count('sheng_smc_call(') != 2: raise SystemExit('sheng_smc_call: expected the declaration and one call')
if 'uint64_t fn = aw1_scm_fn[call]' not in w1: raise SystemExit('x0 is not taken from aw1_scm_fn')
if not re.search(r'if \(!aw1_scm_allowed\(call, pas\)\) \{\+\+gRefused; return o;\}', w1): raise SystemExit('scmCall does not check aw1_scm_allowed first')
if w1.count('gTlmmW.open(AW1_TLMM_PIN44, 0x1000,') != 1: raise SystemExit('TLMM window is not exactly pin 44 page')
opens = re.findall(r'\.open\((AW[0-9A-Z_]+)', w1)
if sorted(opens) != sorted(['AW1_SMEM', 'AW1_MUTEX', 'AW1_IPCC', 'AW1_AOSS', 'AW1_RSC', 'AW1_TLMM_PIN44', 'AW0_CMD_DB_BASE', 'AW1_CARVEOUT']):
    raise SystemExit(f'W1 windows {opens}')
if 'db.open(AW0_CMD_DB_BASE, AW0_CMD_DB_BYTES, kIOMapInhibitCache | kIOMapReadOnly)' not in w1: raise SystemExit('cmd-db window is not read-only')
if re.search(r'qcom_rpmh_active_request\([^;]*\b0\s*,\s*0\b', w1) or 'values[2] = {0' in w1: raise SystemExit('an un-vote in W1')
w0 = strip(KIT / 'AmethystWifiW0.cpp')
fw = w0.split('int w1Firmware(Aw1Fw *fw) {', 1)[1].split('\nconst Aw1Hooks gW1Hooks', 1)[0]
if 'IOSleep' in fw or 'for (unsigned attempt' in fw: raise SystemExit('w1Firmware retries or sleeps')
rp = w0.split('int w1ReadPinned(', 1)[1].split('\n}\n', 1)[0]
if 'aw1_sha_eq(digest, p->sha256)' not in rp or 'e->size != p->size' not in rp: raise SystemExit('w1ReadPinned does not check size and SHA-256')
if not re.search(r'if \(gMode == 4\) \{\n\s+if \(pv != 1 \|\| fv != 1\)', w0): raise SystemExit('W1 does not require pin_verdict=1 and fw_verdict=1')
print('PASS W1 source proof: no PAS shutdown, x0 only from aw1_scm_fn after aw1_scm_allowed, 1 SMC call, 8 windows (cmd-db read-only, TLMM = pin 44 page), '
      'no load_state off, no un-vote, firmware read once (no retry), size + SHA-256 per file, W1 only after pin_verdict=1 fw_verdict=1', flush=True)

# ---- N3b's chain with the W1 touch output (N3b + keep tests/mutants, W0b tests, touch checks, touch archive, N3b object proof, GPU archive)
rc = subprocess.run([sys.executable, KIT / 'build-gpu-n3b.py'], env=dict(os.environ, AMETHYST_TOUCH_OUT=TOUCH_OUT)).returncode
if rc: raise SystemExit(f'build-gpu-n3b.py (touch {TOUCH_OUT}) failed: {rc}')

# ---- W1 object proof
obj = KIT / TOUCH_OUT / 'AmethystWifiW1.touch.o'
def run(*cmd): return subprocess.run([str(c) for c in cmd], capture_output=True, text=True, check=True).stdout
undef = set(run('llvm-nm', '-u', obj).split())
bad = [s for s in undef if any(k in s for k in ('native_ufs', 'spmi', 'pasShutdown', 'armcpu_spi_attach'))]
if bad: raise SystemExit(f'W1 object imports {bad}')
if '_sheng_smc_call' not in undef: raise SystemExit('W1 object does not import sheng_smc_call')
syms = {}
for line in run('llvm-objdump', '-t', obj).splitlines():
    f = line.split()
    if len(f) >= 5 and 'F' in f[1:3] and '__text' in line: syms[f[-1]] = int(f[0], 16)
starts = sorted(syms.values())
def range_of(name):
    k = [n for n in syms if name in n]
    if len(k) != 1: raise SystemExit(f'symbol {name}: {k}')
    a = syms[k[0]]; later = [s for s in starts if s > a]
    return a, later[0] if later else 1 << 40
dis = run('llvm-objdump', '-d', '-r', '--no-show-raw-insn', obj)
smc = [int(m.group(1), 16) for m in re.finditer(r'^\s*([0-9a-f]+):\s+ARM64_RELOC_BRANCH26\s+_sheng_smc_call', dis, re.M)]
lo, hi = range_of('scmCall')
if len(smc) != 1 or not lo <= smc[0] < hi: raise SystemExit(f'sheng_smc_call branches {smc}, expected one inside scmCall {lo:x}-{hi:x}')
raw = obj.read_bytes()
if raw.count(struct.pack('<I', 0x42000206)): raise SystemExit('0x42000206 (PAS shutdown) occurs in the W1 object')
if re.search(r'#0x4200, lsl #16', dis): raise SystemExit('a 0x4200xxxx immediate is built in code')
for v in (0x42000201, 0x42000202, 0x42000205):
    if raw.count(struct.pack('<I', v)) != 1: raise SystemExit(f'SCM id {v:#x} not exactly once in the W1 object')
lines = dis.splitlines()
sites = []
for i, l in enumerate(lines):
    if re.search(r'\bdsb\s+sy\b', l) and i and re.search(r'\bstr\s', lines[i - 1]):
        sites.append(int(lines[i - 1].split(':')[0], 16))
names = []
for a in sites:
    owner = max((s for s in syms.items() if s[1] <= a), key=lambda kv: kv[1])[0]
    names.append(re.sub(r'.*N_1?\d*', '', owner))
want = {'tlmmStore', 'mutexStore', 'ipccStore', 'rscStore'}
got = {next((w for w in want if w in n), n) for n in names}
if len(sites) != 4 or got != want: raise SystemExit(f'W1 store sites {names} at {[hex(s) for s in sites]}, expected one each in {sorted(want)}')
_gs = os.environ.get('AMETHYST_GPU_OUT_STAGE', 'g7f2k')   # W3: gpu-w3-build
gpu = KIT / f'gpu-{_gs}-build/libAmethystGpu{_gs.capitalize()}.a'
if not re.search(r'^[0-9a-f]+ T _sheng_smc_call$', run('llvm-nm', '--defined-only', gpu), re.M): raise SystemExit('sheng_smc_call not defined in the G7f-2k archive')
print('PASS W1 object proof: 1 branch to sheng_smc_call (in scmCall), 0x42000206 absent, the 3 SCM ids once each, 4 guarded store sites '
      '(tlmm/mutex/ipcc/rsc), no UFS/SPMI imports; sheng_smc_call defined in the G7f-2k archive', flush=True)
