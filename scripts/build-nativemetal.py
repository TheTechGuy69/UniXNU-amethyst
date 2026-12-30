#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""NativeMetal for iPadOS 17 as a plain arm64 Metal plugin bundle (PLAN-gpu-G9.md 13). macOS with Xcode's iPhoneOS SDK; no secrets, nothing from an IPSW.

  build-nativemetal.py --work DIR            compile and link, write DIR/report (what the PC compares with iPadOS 17.7.11's exports)
  build-nativemetal.py --work DIR --sign     the same, then DIR/signed/NativeMetal.bundle, signed ad hoc with 4 KiB pages
  build-nativemetal.py --work DIR --only-mesa   only Mesa's compiler libraries (the CI caches DIR/mesa-build and DIR/mesa-src after it)

Sources by commit (nativemetal_source.py): NativeMetal + patches/nativemetal, Mesa unpatched (only its shader compiler; no Vulkan driver is built or
linked). Messages carry no source lines (-fno-caret-diagnostics): the log of a public run must not quote Apple's headers."""
import argparse
import concurrent.futures
import hashlib
import os
import plistlib
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

import nativemetal_source as src

DEVICE = Path(__file__).resolve().parents[1]
MIN = '17.0'
TRIPLE = f'arm64-apple-ios{MIN}'
RUST = '1.100.1'   # the version the PC's tests ran with
SPARSE = ('bin include build-support subprojects src/compiler src/freedreno src/util src/c11 src/getopt src/gtest src/gallium/include src/gallium/auxiliary '
          'src/loader src/mesa/main src/mesa/program src/android_stub src/tool src/virtio/virtio-gpu src/gallium/frontends src/amd/common src/amd/vulkan/bvh '
          'src/amd/vulkan/tools src/gallium/drivers/llvmpipe src/vulkan src/gbm').split()
MESA_LIBS = [f'src/{p}' for p in ('freedreno/ir3/libfreedreno_ir3.a', 'freedreno/isa/libir3encode.a', 'freedreno/isa/libir3decode.a', 'freedreno/common/libfreedreno_common.a',
             'compiler/nir/libnir.a', 'compiler/isaspec/libisaspec.a', 'compiler/libcompiler.a', 'util/libmesa_util.a', 'c11/impl/libmesa_util_c11.a',
             'util/libmesa_util_simd.a', 'util/blake3/libblake3.a')]
# Tried on the PC through Mesa's Darwin rules (13.4): no platform, so no window code and none of its frameworks.
MESA_OPTIONS = ('-Dbuildtype=release -Db_ndebug=true -Dgallium-drivers= -Dvulkan-drivers=freedreno -Dfreedreno-kmds=msm -Dplatforms= -Dglx=disabled -Degl=disabled '
                '-Dgbm=disabled -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Dllvm=disabled -Dxmlconfig=disabled -Dshader-cache=disabled -Dtools= '
                '-Dbuild-tests=false -Dvideo-codecs= -Dvulkan-layers= -Dlibunwind=disabled -Dlmsensors=disabled -Dvalgrind=disabled -Dexpat=disabled '
                '-Dzstd=disabled').split()
AIR = ('mtlb_parser', 'bitcode_reader', 'air_metadata', 'air_to_nir', 'ir3_pipeline', 'air_to_nir_cabi', 'air_cache')
FRAMEWORKS = ('Foundation', 'Metal', 'IOSurface', 'IOKit')


def run(cmd, **kw):
    print('+', ' '.join(str(c) for c in cmd)[:400], flush=True)
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def read(cmd): return subprocess.check_output([str(c) for c in cmd], text=True).strip()


def fetch(url, commit, target, tree=None, sparse=None):
    """The commit itself, nothing else; a tree that is already there is kept when it is that commit."""
    have = subprocess.run(['git', '-C', str(target), 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip() if (target / '.git').exists() else ''
    if have != commit:
        shutil.rmtree(target, ignore_errors=True); target.mkdir(parents=True)
        run(['git', 'init', '-q', target]); run(['git', '-C', target, 'remote', 'add', 'origin', url])
        if sparse: run(['git', '-C', target, 'sparse-checkout', 'set', '--cone', *sparse])
        run(['git', '-C', target, 'fetch', '-q', '--depth', '1', '--filter=blob:none', 'origin', commit])
        run(['git', '-C', target, '-c', 'advice.detachedHead=false', 'checkout', '-q', '--detach', 'FETCH_HEAD'])
    if read(['git', '-C', target, 'rev-parse', 'HEAD']) != commit: sys.exit(f'{target} is not at {commit}')
    if tree and read(['git', '-C', target, 'rev-parse', 'HEAD^{tree}']) != tree: sys.exit(f'{target}: another tree than the pinned one')
    if read(['git', '-C', target, 'status', '--porcelain', '--untracked-files=no']): sys.exit(f'{target}: changed files')


def mesa(work, sdk):
    source, build, venv = work / 'mesa-src', work / 'mesa-build', work / 'mesa-venv'
    fetch('https://gitlab.freedesktop.org/mesa/mesa.git', src.MESA_COMMIT, source, src.MESA_TREE, SPARSE)
    if all((build / lib).is_file() for lib in MESA_LIBS): print('Mesa: the libraries are there already', flush=True); return source, build
    if not (venv / 'bin/meson').exists():
        run([sys.executable, '-m', 'venv', venv]); run([venv / 'bin/pip', 'install', '-q', 'meson', 'mako', 'PyYAML', 'packaging', 'ninja'])
    find = lambda tool: read(['xcrun', '--sdk', 'iphoneos', '--find', tool])
    flags = ['-target', TRIPLE, '-isysroot', sdk, '-fstack-protector-strong', '-fno-caret-diagnostics']
    cross = work / 'mesa.cross'
    cross.write_text('[binaries]\n' + ''.join(f'{k} = {find(v)!r}\n' for k, v in (('c', 'clang'), ('cpp', 'clang++'), ('objc', 'clang'), ('ar', 'ar'), ('strip', 'strip'))) +
                     "pkg-config = '/usr/bin/false'\n[host_machine]\nsystem = 'darwin'\ncpu_family = 'aarch64'\ncpu = 'arm64'\nendian = 'little'\n"
                     '[properties]\nneeds_exe_wrapper = true\n[built-in options]\n' +
                     ''.join(f'{k} = {flags!r}\n' for k in ('c_args', 'cpp_args', 'objc_args', 'c_link_args', 'cpp_link_args', 'objc_link_args')))
    env = {k: v for k, v in os.environ.items() if not k.startswith(('IR3_', 'FD_MESA_', 'NIR_', 'MESA_', 'TU_', 'CFLAGS', 'CXXFLAGS', 'CPPFLAGS', 'LDFLAGS'))}
    env['PATH'] = f'{venv}/bin:' + env['PATH']
    shutil.rmtree(build, ignore_errors=True)
    run([venv / 'bin/meson', 'setup', build, source, '--wrap-mode=nodownload', '--cross-file', cross, *MESA_OPTIONS], env=env)
    run([venv / 'bin/ninja', '-C', build, *MESA_LIBS], env=env)
    return source, build


def undefined(text):
    """The names in a linker's list of undefined symbols:   "_name", referenced from:"""
    return sorted(set(re.findall(r'^\s+"([^"]+)", referenced from:', text, re.M)))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--work', type=Path, required=True); ap.add_argument('--sign', action='store_true'); ap.add_argument('--only-mesa', action='store_true')
    args = ap.parse_args(); work = args.work.resolve(); work.mkdir(parents=True, exist_ok=True)
    sdk = read(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'])
    msrc, mbuild = mesa(work, sdk)
    if args.only_mesa: return
    for d in ('nativemetal', 'obj', 'report', 'signed'): shutil.rmtree(work / d, ignore_errors=True)
    obj, report = work / 'obj', work / 'report'; obj.mkdir(); report.mkdir()
    fetch(src.REPOSITORY, src.COMMIT, work / 'nativemetal-git')
    tree = src.export(work / 'nativemetal-git', work / 'nativemetal')
    base = ['xcrun', '--sdk', 'iphoneos', 'clang++', '-target', TRIPLE, '-isysroot', sdk]
    clang = [*base, '-std=c++20', '-O2', '-fno-caret-diagnostics', '-fstack-protector-strong']

    # Rust: one static library.
    env = dict(os.environ, CARGO_TARGET_DIR=str(work / 'cargo'), IPHONEOS_DEPLOYMENT_TARGET=MIN)
    run(['cargo', f'+{RUST}', 'build', '--release', '--locked', '--target', 'aarch64-apple-ios', '-p', 'native-metal-v2-ffi', '--features', 'native-metal-v2-ffi/ipados17'], cwd=tree, env=env)
    ffi = work / 'cargo/aarch64-apple-ios/release/libnative_metal_v2_ffi.a'

    # C++ and Objective-C++.
    pm4, air, objc = tree / 'cpp/pm4-a740', tree / 'cpp/air-to-nir', tree / 'objc/NativeAdrenoMetalV2'
    plain = ['-Wall', '-Wextra', '-Wno-missing-field-initializers', '-I', tree / 'schema/include', '-I', pm4 / 'include', '-I', pm4 / 'third_party/mesa-registers/generated', '-I', objc, '-I', air / 'include']
    withmesa = ['-DNM_AIR_HAS_MESA=1', '-DNDEBUG', '-DHAVE_FUNC_ATTRIBUTE_PACKED=1', '-DUTIL_ARCH_LITTLE_ENDIAN=1', '-DUTIL_ARCH_BIG_ENDIAN=0', '-DHAVE_PTHREAD=1', '-DHAVE_TIMESPEC_GET=1',
                '-DHAVE_STRUCT_TIMESPEC=1', '-I', air / 'include', '-I', air / 'src']
    for d in ('include', 'src', 'src/compiler', 'src/compiler/nir', 'src/freedreno', 'src/freedreno/common', 'src/freedreno/ir3'): withmesa += ['-isystem', msrc / d]
    for d in ('src', 'src/compiler', 'src/compiler/nir', 'src/freedreno/ir3', 'src/freedreno/isa'): withmesa += ['-isystem', mbuild / d]
    jobs = [(pm4 / line, plain, 'pm4_') for line in (l.strip() for l in (pm4 / 'sources.txt').read_text().splitlines()) if line and not line.startswith('#')]
    jobs += [(air / 'src' / f'{n}.cpp', withmesa, 'air_') for n in AIR]
    jobs.append((objc / 'NativeAdrenoMetalV2.mm', [*plain, '-DNM_V2_IPADOS17=1', '-fobjc-arc', '-Wno-deprecated-declarations', '-Wunguarded-availability', '-ferror-limit=0'], 'objc_'))

    def compile_one(job):
        file, flags, prefix = job; out = obj / (prefix + file.stem + '.o')
        r = subprocess.run([str(c) for c in [*clang, *flags, '-c', file, '-o', out]], capture_output=True, text=True)
        return file, out, r.returncode, r.stderr.replace(str(work), 'WORK').replace(sdk, 'SDK')
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool: done = list(pool.map(compile_one, jobs))   # every file, so that one run shows every error
    (report / 'compile.txt').write_text('\n'.join(f'{f.relative_to(tree)}: {"ok" if not rc else "FAILED"}\n{err}' for f, _, rc, err in done))
    for f, _, rc, err in done:
        print(('ok     ' if not rc else 'FAILED ') + str(f.relative_to(tree)), flush=True)
        if rc: print('\n'.join(l for l in err.splitlines() if 'error:' in l)[:20000], flush=True)
    # Calls of something newer than iPadOS 17 without a check: a crash when they are reached.
    newer = sorted({re.sub(r'^\S+?:(\d+):\d+: warning: ', r'line \1: ', l) for *_, err in done for l in err.splitlines() if 'is only available on iOS' in l})
    (report / 'newer-than-17.txt').write_text('\n'.join(newer) + '\n'); print(f'calls newer than iPadOS {MIN} without a check: {len(newer)}', flush=True)
    if any(rc for *_, rc, _ in done): sys.exit('compile: FAILED (report/compile.txt)')

    # Link. Only the class is exported, so that everything unused goes. A name the SDK does not list is looked up when the bundle loads; the
    # PC decides from the report whether iPadOS 17.7.11 has it.
    unstripped, late = work / 'NativeMetal.unstripped', []
    link = [*base, '-bundle', *(o for _, o, _, _ in done), ffi, *(mbuild / l for l in MESA_LIBS), '-lz', '-lobjc', *(x for f in FRAMEWORKS for x in ('-framework', f)),
            '-Wl,-dead_strip', f'-Wl,-exported_symbol,_OBJC_CLASS_$_{src.CLASS}', '-o', unstripped]
    r = subprocess.run([str(c) for c in link], capture_output=True, text=True)
    if r.returncode:
        late = undefined(r.stderr)
        if not late: print(r.stderr.replace(sdk, 'SDK')[-6000:]); sys.exit('link: FAILED')
        print('not in the SDK, looked up at load:', *late, sep='\n  ', flush=True)
        r = subprocess.run([str(c) for c in [*link, *(f'-Wl,-U,{s}' for s in late)]], capture_output=True, text=True)
        if r.returncode: print(r.stderr.replace(sdk, 'SDK')[-6000:]); sys.exit('link: FAILED')
    (report / 'late.txt').write_text(''.join(s + '\n' for s in late))
    head = struct.unpack('<4I', unstripped.read_bytes()[:16])
    if head[:2] != (0xfeedfacf, 0x0100000c) or head[2] & 0xffffff or head[3] != 8: sys.exit(f'not a plain arm64 bundle: {head}')
    (report / 'imports.txt').write_text(read(['xcrun', 'nm', '-mu', unstripped]) + '\n')
    libraries = read(['xcrun', 'otool', '-L', unstripped]).splitlines()[1:]
    (report / 'libraries.txt').write_text('\n'.join(l.strip() for l in libraries) + '\n')
    load = read(['xcrun', 'otool', '-l', unstripped]); block = load.split('LC_BUILD_VERSION')[1:2]; got = [re.search(rf'^\s*{k} (\S+)', block[0], re.M) for k in ('platform', 'minos')] if block else []
    if not all(got) or not got or got[0][1] not in ('2', 'IOS') or got[1][1] != MIN: sys.exit(f'platform / minimum version: {[g and g[1] for g in got]}')
    if re.search(r'vulkan|turnip|llvm', ' '.join(libraries), re.I): sys.exit('links a library it must not')
    if re.search(r'\bmrs\b.*ctr_el0', read(['xcrun', 'otool', '-tv', unstripped]), re.I): sys.exit('reads CTR_EL0: Apple\'s system ends the process for that')
    names = read(['xcrun', 'nm', '-gU', unstripped])
    if [l.split()[-1] for l in names.splitlines() if not l.endswith(' __mh_bundle_header')] != [f'_OBJC_CLASS_$_{src.CLASS}']: sys.exit('exports: ' + names[:500])
    inputs = [f'nativemetal {src.COMMIT}', f'mesa {src.MESA_COMMIT}', f'rust {RUST}', f'sdk {read(["xcrun", "--sdk", "iphoneos", "--show-sdk-version"])}',
              f'xcode {read(["xcodebuild", "-version"]).splitlines()[-1]}', *(f'patch {hashlib.sha256(p.read_bytes()).hexdigest()} {p.name}' for p in src.patches())]
    (report / 'inputs.txt').write_text('\n'.join(inputs) + '\n')
    print(f'PASS compile and link: {unstripped.stat().st_size} bytes, plain arm64, iOS {MIN}, {len(libraries)} libraries, exports only {src.CLASS}', flush=True)
    if not args.sign: return

    signed = work / 'signed'; bundle = signed / f'{src.BUNDLE}.bundle'; bundle.mkdir(parents=True)
    exe = bundle / src.BUNDLE; shutil.copyfile(unstripped, exe); exe.chmod(0o755); run(['xcrun', 'strip', '-x', exe])
    shutil.copyfile(tree / 'LICENSE', bundle / 'LICENSE')
    (bundle / 'Info.plist').write_bytes(plistlib.dumps(dict(CFBundleIdentifier=src.IDENTIFIER, CFBundleExecutable=src.BUNDLE, CFBundlePackageType='BNDL', CFBundleVersion='1',
        CFBundleShortVersionString='1', NSPrincipalClass=src.CLASS, MinimumOSVersion=MIN), fmt=plistlib.FMT_XML))
    run(['codesign', '--force', '--sign', '-', '--pagesize', '4096', '--identifier', src.IDENTIFIER, bundle]); run(['codesign', '--verify', '--strict', bundle])
    files = sorted(p for p in bundle.rglob('*') if p.is_file())
    want = {src.BUNDLE, 'Info.plist', 'LICENSE', '_CodeSignature/CodeResources'}
    if {p.relative_to(bundle).as_posix() for p in files} != want: sys.exit(f'files in the bundle: {files}')
    (signed / 'inputs.txt').write_text('\n'.join(inputs) + '\n' + ''.join(f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(signed).as_posix()}\n' for p in files))
    print('PASS signed bundle:', exe.stat().st_size, 'bytes', flush=True)


if __name__ == '__main__': main()
