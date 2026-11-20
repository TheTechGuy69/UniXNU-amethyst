#!/usr/bin/env python3
"""G2 (PLAN-gpu-G2.md): build scripts/log/gpu-cx-build/libAmethystGpuCx.a from AmethystGpuCxProbe.cpp alone.

Compiled with the touch pipeline's recorded XNU C++ recipe (compile-touch.py). Checks, all fatal:
  * no static initializer (__mod_init_func / __mod_term_func);
  * every undefined symbol is on the allow-list below (IODeviceMemory map/release, IOLog, IOSleep, IODelay, PE_parse_boot_argn,
    kernel_thread_start, thread_deallocate, stack protector): nothing that writes device memory, storage or SPMI;
  * the host test check-gpu-cx.c passes.
The store/load proof on the object is done separately (verify-g1.py)."""
import hashlib, json, re, subprocess
from pathlib import Path

KIT = Path(__file__).resolve().parent
PROJECT = KIT.parents[2]
spec = __import__('importlib.util').util.spec_from_file_location('compile_touch', KIT / 'compile-touch.py')
ct = __import__('importlib.util').util.module_from_spec(spec); spec.loader.exec_module(ct)
SRC = KIT / 'AmethystGpuCxProbe.cpp'
OUT = KIT / 'gpu-cx-build'
OBJ = OUT / 'AmethystGpuCxProbe.o'
ARCHIVE = OUT / 'libAmethystGpuCx.a'
ALLOWED = re.compile(r'^(__ZN14IODeviceMemory9withRangeEyy|__ZN18IOMemoryDescriptor3mapEj|__ZN11IOMemoryMap17getVirtualAddressEv'
                     r'|__ZNK8OSObject7releaseEv|__ZNK15OSMetaClassBase7releaseEv|_IOLog|_IOSleep|_IODelay|_PE_parse_boot_argn'
                     r'|_kernel_thread_start|_thread_deallocate|___stack_chk_(fail|guard))$')


def run(cmd):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=True).stdout


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def main():
    OUT.mkdir(exist_ok=True)
    host = PROJECT / 'UniXNU-amethyst/.scratch-host-gpu-read'
    run(['cc', '-Wall', '-Wextra', '-I', KIT, '-I', PROJECT / '.scratch/gpu-src/NativeAdreno', '-I', PROJECT / '.scratch/gmu-gen/build/sheng-gmu', KIT / 'check-gpu-cx.c', '-o', host])
    print(run([host]).strip()); host.unlink()
    ct.compile_with(ct.RECIPE_CPP, SRC, OBJ)
    sections = run(['llvm-objdump', '-h', OBJ])
    if '__mod_init_func' in sections or '__mod_term_func' in sections:
        raise SystemExit('static initializer in AmethystGpuCxProbe.o')
    undefined = run(['llvm-nm', '-u', OBJ]).split()
    bad = [n for n in undefined if not ALLOWED.match(n)]
    if bad:
        raise SystemExit(f'unexpected imports: {bad}')
    ARCHIVE.unlink(missing_ok=True)
    run(['llvm-ar', 'rcs', ARCHIVE, OBJ])
    defined = sorted(l.split()[-1] for l in run(['llvm-nm', '-g', '--defined-only', ARCHIVE]).splitlines() if len(l.split()) == 3)
    (OUT / 'build-report.json').write_text(json.dumps(dict(source_sha256={p.name: sha(p) for p in (SRC, KIT / 'AmethystGpuCx.h', KIT / 'AmethystGpuRead.h',
        KIT / 'GpuPowerMode.h', Path(__file__))}, object_sha256=sha(OBJ), archive_sha256=sha(ARCHIVE), imports=undefined,
        globals=defined), indent=2) + '\n')
    print(f'PASS build-gpu-read: {ARCHIVE} {sha(ARCHIVE)[:16]}, imports {len(undefined)}, globals {defined}')


main()
