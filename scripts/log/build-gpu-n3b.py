#!/usr/bin/env python3
"""N3b (PLAN-wifi.md section 26): W0b's probe in mode 3 (amethyst-wifi=3): the whole W0b survey first (pins, hardware reads, firmware FAT,
"w0b done"), then the first PMIC writes: PMK8550 GPIO5 (ppid 0x0bc, apid 22) 0x40=01 0x41=00 0x42=05 0x44=02 0x46=80 (asteroids 699a7b7
sleepClock order), read-back + status after each, stop and revert on any failure, 10 s hold, revert in reverse order, final read; then
"AMETHYST WIFI: n3b done ...". Host tests: check-wifi-n3b.c (model arbiter, ASan/UBSan) and its mutants (each must fail), plus W0b's tests.
Proofs: the W0 object holds exactly two device store sites (observer read command, channel write); its only UFS import is
native_ufs_lun_read; the source maps exactly three writable windows (the observer twice, the 0xc516000 channel page once) and reaches
chnWrite only through An3bIo. Then the touch archive (touch-build-n3b) and G7f-2k's GPU archive (unchanged)."""
import os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
HDR = KIT / 'AmethystSpmiWrite.h'
# (description, old, new): each mutated header must make check-wifi-n3b fail
MUTANTS = [
    ('no read-back check', 'back != value ? AN3B_READBACK : ', ''),
    ('no status-register check', 'st != 0x80 ? AN3B_READBACK : ', ''),
    ('no write status error', '(*status & 0xeu) ? AN3B_STATUS : 0', '0'),
    ('no pre-state check', 'if (rc || !an3b_eq6(v, an3b_pre)) return AN3B_PRE;', ''),
    ('no owner check', ' || owner != 0) {\n        io->log(io->ctx, "AMETHYST WIFI: n3b pre', ') {\n        io->log(io->ctx, "AMETHYST WIFI: n3b pre'),
    ('no candidate check', 'if (candidates != 1 || apid != (int)AN3B_APID || owner != 0) {\n        io->log(io->ctx, "AMETHYST WIFI: n3b pre',
     'if (apid != (int)AN3B_APID || owner != 0) {\n        io->log(io->ctx, "AMETHYST WIFI: n3b pre'),
    ('allow-list widened', 'static inline int an3b_allowed(unsigned ppid, unsigned apid, uint8_t reg, uint8_t value, unsigned keep) {',
     'static inline int an3b_allowed(unsigned ppid, unsigned apid, uint8_t reg, uint8_t value, unsigned keep) {\n    if (ppid || apid || reg || value || keep) return 1;'),
    ('no write cap', ' || io->writes >= (io->keep ? 5u : AN3B_MAX_WRITES)', ''),
    ('no revert', 'for (unsigned k = done; k-- > 0;) {', 'for (unsigned k = 0; k > 0;) {'),
    ('failed write not reverted', '{verdict = rc; ++done; break;}', '{verdict = rc; break;}'),
    ('no hold check', 'if (!ok) verdict = AN3B_HOLD;', ''),
    ('revert failure not scored', 'if ((bad || *left_set) && verdict == AN3B_OK) verdict = AN3B_REVERT;', '(void)bad;'),
    ('no set-state check', 'if (rc || !an3b_eq6(v, an3b_set)) verdict = AN3B_READBACK;', ''),
    # W1 keep mode (an3b_set_keep, PLAN-wifi.md 30)
    ('keep allow-list not narrowed', '(keep ? 5u : AN3B_ALLOW_COUNT)', '(keep ? AN3B_ALLOW_COUNT : AN3B_ALLOW_COUNT)'),
    ('keep cap not 5', '(io->keep ? 5u : AN3B_MAX_WRITES)', 'AN3B_MAX_WRITES'),
    ('keep step failure ignored', 'if ((rc = an3b_step(io, "write", k + 1, an3b_forward[k].reg, an3b_forward[k].value))) return rc;',
     'an3b_step(io, "write", k + 1, an3b_forward[k].reg, an3b_forward[k].value);'),
    ('keep pre-state not checked', '    if (!pre) return AN3B_PRE;\n', ''),
    ('keep set state not checked', 'return set ? 0 : rc ? AN3B_READ : AN3B_READBACK;', 'return 0;'),
    ('keep candidates not checked', 'if (candidates != 1 || apid != (int)AN3B_APID || owner != 0) {\n        io->log(io->ctx, "AMETHYST WIFI: w1 sleepclk pre',
     'if (apid != (int)AN3B_APID || owner != 0) {\n        io->log(io->ctx, "AMETHYST WIFI: w1 sleepclk pre'),
    ('keep owner not checked', 'if (candidates != 1 || apid != (int)AN3B_APID || owner != 0) {\n        io->log(io->ctx, "AMETHYST WIFI: w1 sleepclk pre',
     'if (candidates != 1 || apid != (int)AN3B_APID) {\n        io->log(io->ctx, "AMETHYST WIFI: w1 sleepclk pre'),
]

def compile_run(src_dir, out):
    subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', src_dir, '-I', KIT, src_dir / 'check-wifi-n3b.c', '-o', out], check=True,
                   capture_output=True, text=True)
    return subprocess.run([out], capture_output=True, text=True)

with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
    t = Path(tmp)
    r = compile_run(KIT, t / 'cwn')
    if r.returncode: print(r.stdout, r.stderr); raise SystemExit('check-wifi-n3b failed')
    print(r.stdout.strip(), flush=True)
    base = HDR.read_text()
    caught = 0
    for i, (what, old, new) in enumerate(MUTANTS):
        if base.count(old) != 1: raise SystemExit(f'mutant "{what}": anchor found {base.count(old)} times (header changed?)')
        d = t / f'm{i}'; d.mkdir()
        (d / 'AmethystSpmiWrite.h').write_text(base.replace(old, new))
        shutil.copy(KIT / 'check-wifi-n3b.c', d)
        try:
            m = compile_run(d, d / 'cwn')
            ok = m.returncode != 0
        except subprocess.CalledProcessError:
            print(f'  mutant {i + 1:2} {what}: DOES NOT COMPILE (proves nothing; fix the mutant)', flush=True)
            continue
        print(f'  mutant {i + 1:2} {what}: {"caught" if ok else "SURVIVED"}', flush=True)
        caught += ok
    if caught != len(MUTANTS): raise SystemExit(f'check-wifi-n3b: {len(MUTANTS) - caught} mutants survived')
    print(f'PASS check-wifi-n3b mutants: {caught}/{len(MUTANTS)} caught', flush=True)

src = re.sub(r'//[^\n]*', '', (KIT / 'AmethystWifiW0.cpp').read_text())
# W1 (PLAN-wifi.md 30) adds w1Sleepclk: one more observer map and one more channel page map, and one more An3bIo (keep = 1)
# W2 (PLAN-wifi.md 33) adds w2S1j: one more observer map and apid 56's channel page (AW2_S1J_CHANNEL_PA), and one Aw2S1jIo
writable = src.count('map(kIOMapAnywhere | kIOMapInhibitCache)')
if writable != 7: raise SystemExit(f'AmethystWifiW0.cpp: {writable} writable maps, expected 7 (observer x4, channel page x3)')
if src.count('withRange(AN3B_CHANNEL_PA, 0x1000)') != 2: raise SystemExit('the channel page is not AN3B_CHANNEL_PA + 0x1000 (twice)')
if src.count('withRange(AW2_S1J_CHANNEL_PA, 0x1000)') != 1: raise SystemExit('the S1J channel page is not AW2_S1J_CHANNEL_PA + 0x1000 (once)')
if src.count('chnWrite') != 4: raise SystemExit(f'chnWrite referenced {src.count("chnWrite")} times, expected 4 (definition, N3b and W1 An3bIo, W2 Aw2S1jIo)')
if src.count('"str %w0, [%1]') != 2: raise SystemExit('AmethystWifiW0.cpp: expected exactly 2 str sites')
if '0x588' in (KIT / 'AmethystSpmiWrite.h').read_text().split('#define AN3B_PPID', 1)[1]: raise SystemExit('ppid 0x588 in the write header')
print('PASS N3b source proof: 7 writable maps (observer x4, 0xc516000 page x2, 0xc538000 page x1), chnWrite only via An3bIo (N3b, W1) and Aw2S1jIo (W2), 2 str sites, no 0x588 in the write header', flush=True)

# W0b's host tests and proofs (FAT, mdt, pins header, touch checks), then the archive with a separate output folder
subprocess.run([sys.executable, KIT / 'gen-wifi-fw-pins.py', '--check'], check=True)
ufs_src = (DEV / 'drivers/ShengUfs/NativeUfs.cpp').read_text()
m = re.search(r'extern "C" int native_ufs_lun_read \(.*?\n\}\n', ufs_src, re.S)
if not m: raise SystemExit('native_ufs_lun_read missing from drivers/ShengUfs/NativeUfs.cpp')
calls = set(re.findall(r'\b([A-Za-z_]\w*)\s*\(', m.group(0))) - {'native_ufs_lun_read', 'if', 'while', 'static_cast'}
if calls != {'hostRead4k'}: raise SystemExit(f'native_ufs_lun_read calls {sorted(calls)}, expected only hostRead4k')
print('PASS native_ufs_lun_read: READ(10) only (calls hostRead4k and nothing else)', flush=True)
with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
    t = Path(tmp)
    for kind in ('fat16', 'fat32'):
        subprocess.run([sys.executable, KIT / 'make-wifi-fat-image.py', t / kind, kind], check=True, capture_output=True)
    subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', KIT, KIT / 'check-wifi-fat.c', '-lcrypto', '-o', t / 'cwf'], check=True)
    r = subprocess.run([t / 'cwf', t / 'fat16.img', t / 'fat16.manifest', t / 'fat32.img', t / 'fat32.manifest'], capture_output=True, text=True)
    print(r.stdout.strip().splitlines()[-1], flush=True)
    if r.returncode: print(r.stdout, r.stderr); raise SystemExit('check-wifi-fat failed')
    for test, args in (('check-wifi-w0', []), ('check-touch-preset', [DEV / 'package/AmethystHomeOnce.cpp'])):
        exe = t / test
        subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', KIT, KIT / f'{test}.c', '-o', exe], check=True)
        print(subprocess.run([exe, *args], check=True, capture_output=True, text=True).stdout.strip(), flush=True)
for check in ('check-touch-snapshot.py', 'check-touch-goodix.py'):
    subprocess.run([sys.executable, '-I', KIT / check], check=True, cwd=KIT)
    print(f'PASS {check}', flush=True)
TOUCH_OUT = os.environ.get('AMETHYST_TOUCH_OUT', 'touch-build-n3b')   # build-gpu-w1.py: touch-build-w1
subprocess.run([sys.executable, KIT / 'build-touch.py'], check=True, env=dict(os.environ, AMETHYST_TOUCH_OUT=TOUCH_OUT))
obj = KIT / TOUCH_OUT / 'AmethystWifiW0.touch.o'
undef = set(subprocess.run(['llvm-nm', '-u', obj], capture_output=True, text=True, check=True).stdout.split())
ufs = sorted(s for s in undef if 'native_ufs' in s)
if ufs != ['_native_ufs_lun_read']: raise SystemExit(f'W0 object UFS imports {ufs}, expected only _native_ufs_lun_read')
banned = [s for s in undef if any(k in s for k in ('smem_alloc', 'smem_write', 'qmp', 'ipcc', 'rpmh_active', 'rpmh_finish', 'scm', 'pas_'))]
if banned: raise SystemExit(f'W0 object imports {banned}')
dis = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', obj], capture_output=True, text=True, check=True).stdout
if dis.count('dsb\tsy') != 2: raise SystemExit(f'W0 object: {dis.count("dsb	sy")} dsb sy sites, expected 2 (observer read command, channel write)')
print('PASS N3b symbol/store proof: UFS import = native_ufs_lun_read only, no banned imports, two device store sites', flush=True)
sys.exit(subprocess.run([sys.executable, KIT / 'build-gpu-g7f2k.py']).returncode)
