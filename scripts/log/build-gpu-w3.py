#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""W3 (PLAN-wifi.md sections 38-39): amethyst-wifi=6 = the W0b survey, then AmethystWifiW1.cpp's amethyst_wifi_w3_run: W1's steps to the GLINK
channel (no router of ours), W2's rails and S1J, then AmethystWifiW3.cpp's module thread: the DMA window, the WLAN streams into the UFS
pass-through bank, ath11k (vendor/asteroids-wifi drivers/Ath11kWifi, branch amethyst-w3) with the WLFW session its own, the self-test scan
(SSIDs as length + hash), 300 s soak with no WPSS fatal. With it, in the GPU archive: the log diet (amethyst-gpu-logdbg) and the thermal guard
(70 C -> 510 MHz, below 65 C -> 763 MHz).
Gate, in order:
 1. check-gpu-thermal.c (fake sensor 69/70/66/64 C, edges, failures, the guard's armed level) and its mutants;
 2. check-wifi-w3.c (engine, window, firmware names, redaction, SMMU route model, ring, judge; ASan/UBSan) and its mutants;
 3. the module: build-ath11k-wifi.py (fetch + sha256 source lock, the kernel target) into wifi-w3-module-build, its Linux-runnable fixture
    (test-control.py), the link check (every undefined symbol is the kernel's) and the export check (only nw_* entry points);
 4. the W3 source proofs;
 5. W2's chain (build-gpu-w2.py: W2 tests + mutants and proofs, W1's, N3b's, the touch archive) into touch-build-w3 with the module objects,
    and the GPU archive from these sources into gpu-w3-build (the GPU chain itself is unixnu_build.py test, the gate before boot-cmd);
 6. the W3 object facts."""
import json, os, re, subprocess, sys, tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
HOME = Path.home()
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
TOUCH_OUT = os.environ.get('AMETHYST_W3_TOUCH_OUT', 'touch-build-w3')   # build-gpu-w4.py: touch-build-w4 (AMETHYST_W4=1 adds W4 + WifiNet)
MODULE_SRC = DEV / 'vendor/asteroids-wifi'
MODULE_OUT = KIT / 'wifi-w3-module-build'
CLANG24 = Path('/opt/unixnu-linux/llvm/bin/clang-24')
KERNEL = DEV.parent / 'UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/mach.development.bcm2837.unstripped'
GPU = [DEV.parent / '.scratch/sm7635-reference/kits/Sm7635Platform', DEV.parent / '.scratch/gmu-gen/build/sheng-gmu', DEV / 'kits/AdrenoFirmware']

THERMAL_MUTANTS = [
    ('AmethystGpuThermal.h', 'hot threshold 70.1 C', '#define AGT_HOT_DECI 700 ', '#define AGT_HOT_DECI 701 '),
    ('AmethystGpuThermal.h', 'return threshold 66 C', '#define AGT_COOL_DECI 650 ', '#define AGT_COOL_DECI 670 '),
    ('AmethystGpuThermal.h', 'return at 65.0 C', 'if (!t->stuck && hottest_deci < AGT_COOL_DECI)', 'if (!t->stuck && hottest_deci <= AGT_COOL_DECI)'),
    ('AmethystGpuThermal.h', 'hand-over at 76 C', '#define AGT_LIMIT_DECI 750 ', '#define AGT_LIMIT_DECI 760 '),
    ('AmethystGpuThermal.h', 'guard on at any boot level', 't->on = boot_khz == AGT_TOP_KHZ;', 't->on = 1;'),
    ('AmethystGpuThermal.h', 'retries a failed return', 'if (!t->stuck && hottest_deci', 'if (hottest_deci'),
    ('AmethystGpuThermal.h', 'failed drop not handed over', '++t->failed_drops; t->limited = 1; return 1;', '++t->failed_drops; return 1;'),
    ('AmethystGpuThermal.h', 'acts after the hand-over', 'if (!t->on || t->limited) return AGT_NONE;', 'if (!t->on) return AGT_NONE;'),
    ('AmethystGpuThermal.h', 'returns to 510', 'return action == AGT_DROP ? AGT_LOW_LEVEL : AGT_TOP_LEVEL;', 'return AGT_LOW_LEVEL;'),
    ('AmethystGpuThermal.h', 'drops to 264', '#define AGT_LOW_LEVEL 1u', '#define AGT_LOW_LEVEL 0u'),
    ('AmethystGpuThermal.h', 'first sensor decides', 'if (!any || d > best) best = d;', 'if (!any) best = d;'),
    ('AmethystGpuThermal.h', 'invalid reading counted', '        if (!decode(raw[i], &d)) continue;\n', '        decode(raw[i], &d);\n'),
    ('AmethystGpuThermal.h', 'limit not latched', 'if (action == AGT_LIMIT) {agt_done(t, action, 1); return AGT_LIMIT;}', 'if (action == AGT_LIMIT) return AGT_LIMIT;'),
    ('AmethystGpuThermal.h', 'state kept on a failed vote', '    agt_done(t, action, ok);\n', '    agt_done(t, action, 1);\n'),
    ('AmethystGpuG5.h', 'guard level unbounded', '    if (g->revote_level >= AG4F_LEVELS) return 4;\n', ''),
    ('AmethystGpuG5.h', 'guard ignores the armed level', 'const struct ag4f_level *lv = &ag4f_levels[g->revote_level];', 'const struct ag4f_level *lv = &ag4f_levels[0];'),
    ('AmethystGpuG5.h', 'guard ignores bandwidth', ' || w2 != lv->perf || w3 != lv->bw) return 3;', ' || w2 != lv->perf) return 3;'),
]
W3_MUTANTS = [
    ('engine continues after a failure', 'if (rc == 0) continue;', 'if (rc == 0 || s < 16) continue;'),
    ('DSP STATE UNKNOWN from a later step', '#define AW3_FIRST_PAS 9u', '#define AW3_FIRST_PAS 10u'),
    ('crash reason from a later step', 'if (s >= 12 && io->crash)', 'if (s >= 13 && io->crash)'),
    ('unknown flag never set', 'r->unknown = 1;', ''),
    ('empty map allowed', 'return n && pa >= AW3_BAR_PA', 'return pa >= AW3_BAR_PA'),
    ('map past the window', 'pa - AW3_BAR_PA <= AW3_BAR_BYTES - n', 'pa - AW3_BAR_PA <= AW3_BAR_BYTES'),
    ('board name one digit', 'if (n < 2 || n > 3) return -1;', 'if (n > 3) return -1;'),
    ('board name any character', "            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return -1;\n", ''),
    ('board.bin not mapped to bdwlan.elf', 'if (!strcmp(base, "board.bin")) name = "bdwlan.elf";', 'if (!strcmp(base, "board.bin")) name = "board.bin";'),
    ('name capacity off by one', 'if (!name || strlen(name) + 1 > cap) return -1;', 'if (!name || strlen(name) > cap) return -1;'),
    ('MAC inside a longer group', " || line[i - 1] == ':')) ||", ')) ||'),
    ('MAC followed by an octet', "(aw3_hex(line[i + 17]) || line[i + 17] == ':')", 'aw3_hex(line[i + 17])'),
    ('MAC hash case-sensitive', "        for (unsigned k = 0; k < 17; ++k) if (raw[k] >= 'A' && raw[k] <= 'F') raw[k] = (uint8_t)(raw[k] + 32);\n", ''),
    ('hash prime wrong', 'h = (h ^ d[i]) * 16777619u;', 'h = (h ^ d[i]) * 16777618u;'),
    ('stream mask ignored', '((smr ^ stream) & 0xffffu & ~((smr >> 16) & 0x7fffu)) == 0', '((smr ^ stream) & 0xffffu) == 0'),
    ('UFS entry need not be exact', 'if (smr != AW3_UFS_SMR || ++ufs != 1)', 'if (++ufs != 1)'),
    ('UFS route type ignored', 'if ((route >> 16) & 3) {', 'if (0) {'),
    ('bank SCTLR ignored', 'if (read(c, (pages + p.bank) * 4096u) != 0 || ', 'if ('),
    ('stream entry need not be exact', 'if (smr != (0x80000000u | stream) || ++mine != 1)', 'if (++mine != 1)'),
    ('stream in another bank reused', 'if (mineRoute != p.bank) {', 'if (0) {'),
    ('no stream matching accepted', 'if (!(id0 & (1u << 27)) || ', 'if ('),
    ('address width ignored', 'if (!bits || dma >= (1ull << bits) || bytes > (1ull << bits) - dma)', 'if (!bits)'),
    ('match published before the route', 'write(c, s2cr, plan->bank);\n        if (read(c, s2cr) != plan->bank) return -5;\n        write(c, smr, 0x80000000u | stream);',
     'write(c, smr, 0x80000000u | stream);\n        write(c, s2cr, plan->bank);\n        if (read(c, s2cr) != plan->bank) return -5;'),
    ('stale plan committed', 'if (!now.valid || now.slot != plan->slot || now.bank != plan->bank || now.reuse != plan->reuse) return -22;', 'if (!now.valid) return -22;'),
    ('route read-back ignored', '        if (read(c, s2cr) != plan->bank) return -5;\n', ''),
    ('touch route any entry', 'if (read(c, 0x800 + 4 * i) == AW3_TOUCH_SMR) return 1;', 'if (read(c, 0x800 + 4 * i)) return 1;'),
    ('ring one past full', 'r->count >= AW3_RING) {++r->dropped; return -11;}', 'r->count > AW3_RING) {++r->dropped; return -11;}'),
    ('fatal ignored', '    if (p->fatal) return AW3_E_FATAL;\n', ''),
    ('SMMU fault ignored', '    if (p->gfsr) return AW3_E_SMMU_FAULT;\n', ''),
    ('empty scan passes', '    if (!p->networks) return AW3_E_SCAN_EMPTY;\n', ''),
    ('no soak', 'return now - p->scan_done_at >= AW3_SOAK_MS ? 1 : 0;', 'return 1;'),
    ('soak 30 s', '#define AW3_SOAK_MS 300000u', '#define AW3_SOAK_MS 30000u'),
    ('no interface timeout', 'now - p->start_at >= AW3_UP_MS ? AW3_E_UP : 0', '0'),
    ('scan never times out', 'now - p->scan_at >= AW3_SCAN_MS ? AW3_E_SCAN_TIMEOUT : 0', '0'),
]


def sh(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=True, **kw).stdout


def mutate(test, header_files, mutants, compile_run, label):
    with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
        t = Path(tmp)
        r = compile_run(KIT, t / 'base')
        if r.returncode: print(r.stdout, r.stderr); raise SystemExit(f'{label} failed')
        print(r.stdout.strip(), flush=True)
        caught = 0
        for i, m in enumerate(mutants):
            header, what, old, new = m if len(m) == 4 else (header_files[0], *m)
            base = (KIT / header).read_text()
            if base.count(old) != 1: raise SystemExit(f'{label} mutant "{what}": anchor found {base.count(old)} times')
            d = t / f'm{i}'; d.mkdir()
            (d / header).write_text(base.replace(old, new))
            (d / test).write_text((KIT / test).read_text())
            try:
                ok = compile_run(d, d / 'x').returncode != 0
            except subprocess.CalledProcessError:
                print(f'  mutant {i + 1:2} {what}: DOES NOT COMPILE (proves nothing; fix the mutant)', flush=True)
                continue
            except subprocess.TimeoutExpired:
                ok = True
            print(f'  mutant {i + 1:2} {what}: {"caught" if ok else "SURVIVED"}', flush=True)
            caught += ok
        if caught != len(mutants): raise SystemExit(f'{label}: {len(mutants) - caught} mutants survived or did not compile')
        print(f'PASS {label} mutants: {caught}/{len(mutants)} caught', flush=True)


# ---- 1. thermal guard
def thermal_run(src, out):
    relax = [] if src == KIT else ['-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-unused-but-set-variable']
    subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-sign-compare', *relax, *SAN,
                    '-DSHENG_GMU_HOST_TEST=1', '-I', src, '-I', KIT, *[a for g in GPU for a in ('-I', g)], src / 'check-gpu-thermal.c', '-o', out],
                   check=True, capture_output=True, text=True)
    return subprocess.run([out], capture_output=True, text=True, timeout=60)
mutate('check-gpu-thermal.c', ['AmethystGpuThermal.h'], THERMAL_MUTANTS, thermal_run, 'check-gpu-thermal')

# ---- 2. W3 logic
def w3_run(src, out):
    relax = [] if src == KIT else ['-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-unused-function']
    subprocess.run(['clang', '-Wall', '-Wextra', '-Werror', *relax, *SAN, '-I', src, '-I', KIT, src / 'check-wifi-w3.c', '-o', out], check=True, capture_output=True, text=True)
    return subprocess.run([out], capture_output=True, text=True, timeout=120)
mutate('check-wifi-w3.c', ['AmethystWifiW3.h'], W3_MUTANTS, w3_run, 'check-wifi-w3')

# ---- 3. the module
head = sh(['git', '-C', MODULE_SRC, 'rev-parse', 'HEAD']).strip()
pinned = sh(['git', '-C', DEV, 'ls-tree', 'HEAD', 'vendor/asteroids-wifi']).split()
staged = sh(['git', '-C', DEV, 'ls-files', '-s', 'vendor/asteroids-wifi']).split()
if head not in (pinned[2] if len(pinned) > 2 else '', staged[1] if len(staged) > 1 else ''): raise SystemExit(f'vendor/asteroids-wifi at {head[:7]}: not the recorded pin')
if sh(['git', '-C', MODULE_SRC, 'status', '--porcelain', '--untracked-files=no']).strip(): raise SystemExit('vendor/asteroids-wifi has local changes')
env = dict(os.environ, NW_KERNEL_TRIPLE='arm64-apple-ios17.0', NW_CLANG=str(CLANG24), NW_LLVM_BIN='/usr/bin', NW_JOBS=os.environ.get('NW_JOBS', '8'))
# W5 boot 2 (PLAN-wifi.md 48; AMETHYST_W5B=1): the module's join trace (supplicant control requests and module events, numbers only)
if os.environ.get('AMETHYST_W5B') == '1': env['NW_EXTRA_DEFINES'] = '-DNW_JOIN_TRACE'
r = subprocess.run([sys.executable, MODULE_SRC / 'scripts/build-ath11k-wifi.py', MODULE_SRC / 'drivers/Ath11kWifi', MODULE_OUT], env=env, capture_output=True, text=True)
if r.returncode: print(r.stdout[-2000:], r.stderr[-4000:]); raise SystemExit('module build failed')
report = json.loads((MODULE_OUT / 'build-report.json').read_text())
objs = [Path(o['path']) for o in report['objects']]
print(f'PASS module: {len(objs)} objects from {head[:7]} (sources fetched by sha256 lock: tools/source-lock.json), target arm64-apple-ios17.0, clang 24', flush=True)
with tempfile.TemporaryDirectory() as tmp:
    r = subprocess.run([sys.executable, '-I', MODULE_SRC / 'drivers/Ath11kWifi/tools/test-control.py'], cwd=tmp, capture_output=True, text=True, timeout=900)
    if r.returncode: print(r.stdout[-2000:], r.stderr[-2000:]); raise SystemExit('module fixture test-control.py failed')
    print('PASS module fixture test-control.py:', r.stdout.strip().splitlines()[-1][:160], flush=True)
undef, defined = set(), set()
for o in objs:
    undef |= {l.split()[-1] for l in sh(['llvm-nm', '-u', o]).splitlines() if l.strip()}
    defined |= {l.split()[-1] for l in sh(['llvm-nm', '-g', '--defined-only', o]).splitlines() if len(l.split()) == 3}
kernel = {l.split()[-1] for l in sh(['llvm-nm', '--defined-only', KERNEL]).splitlines() if l.strip()}
missing = sorted(undef - defined - kernel)
if missing: raise SystemExit(f'module imports not in the kernel: {missing}')
loose = sorted(s for s in defined if not s.startswith(('_nwk', '_nw_wifi_', '_nw_fw_diag_dump')))
if loose: raise SystemExit(f'module globals outside its prefix: {loose}')
print(f'PASS module link: {len(undef - defined)} imports, all defined by the kernel ({", ".join(sorted(undef - defined))}); exports only nw_*', flush=True)

# ---- 4. W3 source proofs
def strip(path):
    text = path.read_text()
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    return re.sub(r'//[^\n]*', '', text)
w3 = strip(KIT / 'AmethystWifiW3.cpp')
w1 = strip(KIT / 'AmethystWifiW1.cpp')
w0 = strip(KIT / 'AmethystWifiW0.cpp')
if w3.count('withRange(') != 3: raise SystemExit('AmethystWifiW3.cpp: expected 3 windows (DMA, SMMU, the register window)')
mp = w3.split('void *pMapPhys(uint64_t pa, size_t n) {', 1)[1].split('\n}\n', 1)[0]
if mp.index('if (!aw3_map_ok(pa, n))') > mp.index('withRange('): raise SystemExit('pMapPhys maps before aw3_map_ok')
ai = w3.split('int arenaInit() {', 1)[1].split('\n}\n', 1)[0]
if not (ai.index('pmap_valid_address(pa)') < ai.index('withRange(AW3_DMA_PA') < ai.index('if (!ok) return AW3_E_DMA_ATTR;') < ai.index('bzero(gArena.va, AW3_DMA_BYTES)')):
    raise SystemExit('arenaInit: not XNU-memory check -> map -> attribute check -> zero')
if 'attrA == 0x44 && attrB == 0x44' not in ai: raise SystemExit('arenaInit does not require Normal non-cacheable at both ends')
for bad in ('spmi', 'Spmi', 'SPMI', 'pmic', 'Pmic', '0x588', 'enablePaSupply', 'sleepClock', 'qcom_scm', 'sheng_smc_call', 'IOMapper'):
    if bad in w3: raise SystemExit(f'AmethystWifiW3.cpp contains "{bad}" (W3-4: no PMIC write; no SMC)')
if w3.count('smmuWr') != 2 or 'aw3_route_commit(smmuRd, smmuWr, c, stream, &plan' not in w3: raise SystemExit('SMMU stores outside aw3_route_commit')
ssid = [m.start() for m in re.finditer(r'bss->ssid\b(?!_len)', w3)]
if not ssid or any(not w3[:s].endswith('aw3_hash(') for s in ssid): raise SystemExit('an SSID used outside aw3_hash (W3-5)')
if 'bss->bssid' in w3.replace('aw3_hash(bss->bssid', ''): raise SystemExit('a BSSID used outside aw3_hash (W3-5)')
if not (0 < w3.index('nw_wifi_control_transport_set(real ? real : &transport)') < w3.index('nw_wifi_start(&plat, &board)')) or 'return NW_CONTROL_SEND_CLOSED;}' not in w3 \
        or 'const struct nw_control_transport *real = gW4 ? amethyst_wifi_w4_transport() : nullptr;' not in w3:
    raise SystemExit('W3: no closed control transport before nw_wifi_start (W3 boot 1: nl80211_init -16)')
if 'aw3_redact(text);' not in w3.split('void pLog(int level, const char *line) {', 1)[1].split('\n}\n', 1)[0]: raise SystemExit('module lines not redacted')
if not re.search(r'if \(gMode == 6 \|\| gMode == 7\) \{[^\n]*\n\s+if \(pv != 1 \|\| fv != 1\)', w0): raise SystemExit('W3 does not require pin_verdict=1 and fw_verdict=1')
if 'if (entry < 1 || entry > 3)' not in w1: raise SystemExit('the module may update SMP2P entries other than wlan/soc_wake/ep_power_save')
svc = w1.split('void w3ServiceForever() {', 1)[1].split('\n}\n', 1)[0]
if 'const int rc = aw2_step_cpr(&gQ, &gW2s);' not in svc or svc.count('aw2_step_cpr(') != 1: raise SystemExit('the module\'s CPR not voted through W2\'s CPR step once')
if 'if (gW3) {w3Forward(data, length); return;}' not in w1 or 'if (gW3) {w3Pump(); return;}' not in w1: raise SystemExit('W3: our router still on the channel')
if 'if (gW3) {if (gW3State) gW3State(up); return;}' not in w1: raise SystemExit('W3: our router says hello')
print('PASS W3 source proof: 3 windows (register window only through aw3_map_ok; DMA window: no XNU page, Normal non-cacheable at both ends before '
      'it is zeroed), no PMIC/SPMI/SMC/IOMapper in the glue (W3-4), SMMU stores only in aw3_route_commit, SSIDs/BSSIDs only hashed and module lines '
      'redacted (W3-5), W3 only after pin_verdict=1 fw_verdict=1, SMP2P entries 1..3 only, CPR through W2\'s step once, our router off the channel', flush=True)

# ---- 5. W2's chain into touch-build-w3 with the module, GPU archive gpu-w3-build
rc = subprocess.run([sys.executable, KIT / 'build-gpu-w2.py'], env=dict(os.environ, AMETHYST_W2_TOUCH_OUT=TOUCH_OUT, AMETHYST_W3_MODULE=str(MODULE_OUT),
                                                                        AMETHYST_GPU_OUT_STAGE='w3')).returncode
if rc: raise SystemExit(f'build-gpu-w2.py (touch {TOUCH_OUT}, GPU w3) failed: {rc}')

# ---- 6. W3 object facts
touch = KIT / TOUCH_OUT / 'libAmethystTouch.a'
gpu = KIT / 'gpu-w3-build/libAmethystGpuW3.a'
members = sh(['llvm-ar', 't', touch]).split()
if 'AmethystWifiW3.touch.o' not in members or sum(1 for m in members if not m.endswith('.touch.o')) != len(objs):
    raise SystemExit(f'{touch.name}: W3 object or the {len(objs)} module objects missing')
tnm = sh(['llvm-nm', '-g', '--defined-only', '-j', touch]).split()
if not {'_nw_wifi_start', '_nw_wifi_self_scan', '_nw_wifi_qrtr_rx', '_amethyst_touch_snapshot'} <= set(tnm):
    raise SystemExit('touch archive: module entry points not defined')
if b'AMETHYST WIFI: w3 %s\n' not in (KIT / TOUCH_OUT / 'AmethystWifiW3.touch.o').read_bytes(): raise SystemExit('the W3 log line is not in the object')
gnm = set(sh(['llvm-nm', '-g', '--defined-only', '-j', gpu]).split())
if '_amethyst_gpu_log_debug' not in gnm or '_amethyst_gpu_g7e_drop' not in gnm: raise SystemExit(f'{gpu.name}: no log switch or re-vote counters')
gbytes = b''.join(p.read_bytes() for p in (KIT / 'gpu-w3-build/obj').glob('AmethystGpuCxProbe*.o'))
for s in (b'thermal WARNING t=%u s uptime %llu ms', b'thermal cooled t=%u s', b'amethyst-gpu-logdbg'):
    if s not in gbytes: raise SystemExit(f'GPU probe object lacks {s!r}')
print(f'PASS W3 object facts: {touch.name} holds AmethystWifiW3 + {len(objs)} module objects (entry points defined); {gpu.name} has the log switch, '
      'the thermal WARNING/cooled lines and the re-vote', flush=True)
