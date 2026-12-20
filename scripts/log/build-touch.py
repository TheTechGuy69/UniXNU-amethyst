#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Route A touch archive (touch stage 1a): scripts/log/touch-build/libAmethystTouch.a + build-report.json. BUILD ONLY.

The V60 hardware producer (Goodix frame mode on GENI SE0), compiled for Route A with the kernel's own recipes (as
compile-touch.py did for the V series): C sources with osfmk startup.c's recipe, C++ with IOPlatformExpert's, both with
-mgeneral-regs-only -Wall -Wextra -Werror and -DAMETHYST_TOUCH_ROUTEA=1. Route A differences from the V series:
 - AMETHYST_TOUCH_ROUTEA drops the V-series hub from amethyst_touch_snapshot() (status rows 48/49, the cpufreq, buttons,
   panel, keystore and GPU probes, the SPMI buttons survey), so its first action is the amethyst-touch-snapshot=1|2 gate;
 - no CpuFreqProbe, AmethystButtonsHid, AmethystPanel or AmethystBacklight (V-series board files);
 - the HID side (NativeHidInput, the touch sink, the Built-In checkpoint) lives in the display archive.
The only entry point is amethyst_touch_snapshot(), which BootLog.c calls once per durable log round (sheng-log=1) through a
weak reference that BootLogStubsGenerated.o otherwise fills with an empty weak function. The kernel force-loads this archive
(configs/touch.overlay), so its strong definition replaces that stub.
"""
import hashlib
import importlib.util
import json
import re
import subprocess
from pathlib import Path

KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
TREE = DEV.parent / 'UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree'
OBJ = TREE / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'
RECIPE_C = OBJ / 'osfmk/DEVELOPMENT/startup.o.json'
RECIPE_CPP = OBJ / 'iokit/DEVELOPMENT/IOPlatformExpert.cpo.json'
GENI = DEV.parent / 'UniXNU/drivers/QcomGeniSpi'
import os
# AMETHYST_TOUCH_OUT: another output folder (G7f-2t builds touch-build-g7f2t so the Nov 20 archive older stages link stays as it is)
OUT = KIT / os.environ.get('AMETHYST_TOUCH_OUT', 'touch-build')
NW_ABI = DEV / 'vendor/asteroids-wifi/drivers/Ath11kWifi/include'
FLAGS = ['-mgeneral-regs-only', '-Wall', '-Wextra', '-Werror', '-DAMETHYST_TOUCH_ROUTEA=1',
         '-I', str(TREE / '.cache/xnu-work/osfmk'), '-I', str(KIT), '-I', str(GENI), '-I', str(NW_ABI)]
SOURCES = [KIT / n for n in ('AmethystTouchSnapshot.cpp', 'AmethystTouchDma.cpp', 'AmethystTouchLoopbackStage.cpp',
                             'AmethystTouchLoopback.c', 'GoodixBerlinGeni.c', 'AmethystTouchGoodixStage.cpp',
                             'AmethystTouchEvents.cpp', 'QcomRpmh.c', 'AmethystWifiW0.cpp',   # W0a: gated by amethyst-wifi=1
                             # W1 (PLAN-wifi.md 29-30): run by AmethystWifiW0.cpp only with amethyst-wifi=4; the Qcom C files are
                             # filipnavara/UniXNU-asteroids 699a7b7 package/, unchanged
                             'AmethystWifiW1.cpp', 'QcomSmem.c', 'QcomSmp2p.c', 'QcomQmp.c', 'QcomGlink.c', 'QcomQrtr.c',
                             'QcomMdt.c',
                             # W3 (PLAN-wifi.md 38-39): the ath11k board glue, run by AmethystWifiW1.cpp only with amethyst-wifi=6; the module's
                             # entry points are weak imports, so an archive without the module objects (AMETHYST_W3_MODULE unset) still links
                             'AmethystWifiW3.cpp')] + [GENI / 'GeniSpi.c']
# W4 (PLAN-wifi.md 40-42): AMETHYST_W4=1 adds the W4 glue and sheng's WifiNet.cpp (vendor/asteroids-wifi amethyst-w4: en0, the
# Apple80211 requests), the latter with its static initializer staged out of __mod_init_func and made callable (the W4 glue runs it inside
# an OSMetaClass window once the scan is done), as build-gpu-g7d3.py does for the accelerator.
W4 = os.environ.get('AMETHYST_W4') == '1'
WIFINET = DEV / 'vendor/asteroids-wifi/package/WifiNet.cpp'
WIFINET_INIT = '__GLOBAL__sub_I_WifiNet.cpp'
WIFINET_FLAGS = ['-DNW_LOG_HASHED', '-DNW_NO_AUTOJOIN', '-DNW_REQUEST_LOG_LIMIT=64', '-DNW_NETWORK_CONTROLLER_SHELL']
if os.environ.get('AMETHYST_W5') == '1': WIFINET_FLAGS = WIFINET_FLAGS + ['-DNW_LAYER_LOG']   # W5: WifiNet's layer log (PLAN-wifi.md 45)
if W4:
    SOURCES.append(KIT / 'AmethystWifiW4.cpp')
# H1 (PLAN-h1.md; AMETHYST_H1=1): the SPMI-polled power / volume buttons (AmethystButtons.cpp, amethyst-buttons=1), the HID sink
# native_buttons_set_sink that NativeHidInput (display archive) imports weakly.
if os.environ.get('AMETHYST_H1') == '1':
    SOURCES.append(KIT / 'AmethystButtons.cpp')
# G8d boot 2 (PLAN-gpu-G8 13.29 B1/B2; AMETHYST_G8D2=1): the panel's DCS path and the iOS brightness service (AmethystPanel.cpp,
# AmethystBacklight.cpp; started by the GPU archive on amethyst-stage=g8d2). AmethystBacklight's class registers late: its static
# initializer is staged out of __mod_init_func, as WifiNet's.
G8D2 = os.environ.get('AMETHYST_G8D2') == '1'
BACKLIGHT = KIT / 'AmethystBacklight.cpp'
BACKLIGHT_INIT = '__GLOBAL__sub_I_AmethystBacklight.cpp'
if G8D2:
    SOURCES.append(KIT / 'AmethystPanel.cpp')
    SOURCES.append(KIT / 'AmethystLookupWatch.c')   # G8d boot 2 (13.28 K1): namei's failed keyboard lookups (amethyst-lookup-watch.patch)
# W3: the ath11k module's objects (vendor/asteroids-wifi scripts/build-ath11k-wifi.py output, globals renamed _nwk* but the entry points)
W3_MODULE = os.environ.get('AMETHYST_W3_MODULE')
# The one symbol the rest of the kernel may call into this archive (BootLog.c); everything else is internal or data.
ENTRY = '_amethyst_touch_snapshot'

spec = importlib.util.spec_from_file_location('build_log', KIT / 'build-log.py')
build_log = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build_log)


def require(value, why):
    if not value:
        raise SystemExit('build-touch: ' + why)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def run(cmd):
    return subprocess.check_output([str(c) for c in cmd], text=True, timeout=300)


def recipe(path):
    record = json.loads(path.read_text().strip().rstrip(','))
    return record['jobs'][0] if 'jobs' in record else record


def main():
    OUT.mkdir(exist_ok=True)
    objects = []
    for src in SOURCES:
        require(src.is_file(), f'missing {src}')
        record = recipe(RECIPE_C if src.suffix == '.c' else RECIPE_CPP)
        kept = [a for a in record['arguments'] if a.startswith('-Wno-')]   # XNU's own header suppressions (compile-touch.py)
        obj = OUT / (src.stem + '.touch.o')
        build_log.compile_command(record, src, obj, FLAGS + kept, False)
        objects.append(obj)
        print('PASS: compiled', src.name)
    # No static initializers: nothing in the archive may run at load time, only from its entry point.
    for obj in objects:
        sections = run(['llvm-objdump', '-h', obj])
        require('__mod_init_func' not in sections and '__mod_term_func' not in sections, f'{obj.name} has a static initializer')
    # Route A really dropped the hub: the snapshot object references none of the V-series probes.
    snap_refs = run(['llvm-nm', '-u', OUT / 'AmethystTouchSnapshot.touch.o']).split()
    hub = [n for n in snap_refs if re.search(r'cpufreq|buttons_hid_start|panel_probe|keystore_probe|gpu_power_probe|spmi_read', n)]
    require(not hub, f'Route A snapshot still references the V-series hub: {hub}')
    late = []
    if W4:
        require(W3_MODULE, 'AMETHYST_W4=1 needs the module (AMETHYST_W3_MODULE)')
        record = recipe(RECIPE_CPP)
        kept = [a for a in record['arguments'] if a.startswith('-Wno-')]
        full = OUT / 'WifiNet.full.o'
        build_log.compile_command(record, WIFINET, full, FLAGS + WIFINET_FLAGS + ['-Wno-unused-function'] + kept, False)   # log_busy: only the compiled-out join test calls it
        sections = run(['llvm-objdump', '-h', full])
        require('__mod_init_func' in sections and '__mod_term_func' not in sections, 'WifiNet.o: expected exactly a __mod_init_func')
        require(WIFINET_INIT in run(['llvm-nm', full]), f'WifiNet.o: no {WIFINET_INIT}')
        obj = OUT / 'WifiNet.touch.o'
        run(['llvm-objcopy', '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={WIFINET_INIT}', full, obj]); full.unlink()
        require('__mod_init_func' not in run(['llvm-objdump', '-h', obj]), 'WifiNet.touch.o still has a static initializer')
        strings = obj.read_bytes()
        for bad in (b'auto join of a network', b'join.txt', b'network stack command %s', b'scan result %u: %u MHz, %d dBm, %.*s'):
            require(bad not in strings, f'WifiNet.touch.o contains {bad!r} (the W4 macros did not apply)')
        late.append(obj)
        print('PASS: compiled WifiNet.cpp (W4 macros; static initializer staged for the OSMetaClass window)')
    if G8D2:
        record = recipe(RECIPE_CPP)
        kept = [a for a in record['arguments'] if a.startswith('-Wno-')]
        full = OUT / 'AmethystBacklight.full.o'
        build_log.compile_command(record, BACKLIGHT, full, FLAGS + kept, False)
        sections = run(['llvm-objdump', '-h', full])
        require('__mod_init_func' in sections and '__mod_term_func' not in sections, 'AmethystBacklight.o: expected exactly a __mod_init_func')
        require(BACKLIGHT_INIT in run(['llvm-nm', full]), f'AmethystBacklight.o: no {BACKLIGHT_INIT}')
        obj = OUT / 'AmethystBacklight.touch.o'
        run(['llvm-objcopy', '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={BACKLIGHT_INIT}', full, obj]); full.unlink()
        require('__mod_init_func' not in run(['llvm-objdump', '-h', obj]), 'AmethystBacklight.touch.o still has a static initializer')
        late.append(obj)
        print('PASS: compiled AmethystBacklight.cpp (static initializer staged for the OSMetaClass window)')
    module = []
    if W3_MODULE:   # W3: the module's objects as built (no initializers; every global renamed _nwk* except the module's entry points)
        report = json.loads((Path(W3_MODULE) / 'build-report.json').read_text())
        module = [Path(o['path']) for o in report['objects']]
        for o in report['objects']:
            require(sha(o['path']) == o['object_sha256'], f"{o['path']} differs from its build report")
        for obj in module:
            sections = run(['llvm-objdump', '-h', obj])
            require('__mod_init_func' not in sections and '__mod_term_func' not in sections, f'{obj.name} has a static initializer')
            loose = [l.split()[-1] for l in run(['llvm-nm', '-g', '--defined-only', obj]).splitlines()
                     if len(l.split()) == 3 and not l.split()[-1].startswith(('_nwk', '_nw_wifi_', '_nw_fw_diag_dump'))]
            require(not loose, f'{obj.name} defines globals outside the module prefix: {loose}')
        print(f'PASS: {len(module)} module objects from {W3_MODULE}')
    archive = OUT / 'libAmethystTouch.a'
    archive.unlink(missing_ok=True)
    run(['llvm-ar', 'rcs', archive] + objects + late + module)
    defined = sorted({l.split()[-1] for l in run(['llvm-nm', '-g', '--defined-only', archive]).splitlines() if len(l.split()) == 3})
    require(ENTRY in defined, 'entry point defined')
    (OUT / 'build-report.json').write_text(json.dumps(dict(
        source_sha256={str(p): sha(p) for p in SOURCES + ([BACKLIGHT] if G8D2 else []) + [Path(__file__), KIT / 'AmethystTouchPreset.h', KIT / 'AmethystWifiW0.h', KIT / 'AmethystWifiFat.h', KIT / 'AmethystWifiFwSurvey.h', KIT / 'AmethystWifiFwPins.h', KIT / 'AmethystSpmiWrite.h', KIT / 'AmethystWifiW1.h', KIT / 'AmethystWifiW1Glue.h', KIT / 'AmethystWifiW2.h', KIT / 'AmethystWifiW3.h', NW_ABI / 'nw_abi.h']
                      + ([KIT / 'AmethystWifiW4.h', WIFINET] if W4 else [])
                      + [KIT / f'Qcom{n}.h' for n in ('Smem', 'Smp2p', 'Qmp', 'Glink', 'Qrtr', 'Mdt', 'Scm')]},
        object_sha256={o.name: sha(o) for o in objects + late}, w4=W4, wifinet_flags=WIFINET_FLAGS if W4 else [], module_object_sha256={o.name: sha(o) for o in module}, archive_sha256=sha(archive), defines=['AMETHYST_TOUCH_ROUTEA=1'],
        entry_point=ENTRY, defined_globals=defined, static_initializers=False), indent=2) + '\n')
    print(f'PASS build-touch: {archive} {sha(archive)[:16]}, {len(objects)} objects, {len(defined)} globals')


if __name__ == '__main__':
    main()
