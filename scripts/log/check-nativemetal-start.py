#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""PC test (PLAN-gpu-G9.md 17): builds every pipeline backboardd makes at its start, and every other one of its table, as NativeMetal would, and fails when one is refused.
The list is made fresh from the system cache (nativemetal-start-list.py). Real: Apple's descriptions, NativeMetal's shader compiler, format map, refusal code and shader linker.
Not real: Metal's classes, memory, drawing. It must fail without patch 0007, at format 550, and with planted bugs.

  check-nativemetal-start.py [--source CLONE] [--run FOLDER] [--python PYTHON]      FOLDER: the Mesa build and the metallibs of the PC shader count (PLAN-gpu-G9.md 8);
                                                                                    PYTHON: one with unicorn. Nothing Apple made leaves the temporary folder."""
import argparse, collections, os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

KIT = Path(__file__).resolve().parent; HOME = Path.home()
sys.path.insert(0, str(KIT.parent))
import nativemetal_source as src

ap = argparse.ArgumentParser(); ap.add_argument('--source', type=Path, default=HOME / 'unixnu/g9-0/NativeMetal'); ap.add_argument('--run', type=Path, default=HOME / 'unixnu/g9-0/run')
ap.add_argument('--python', type=Path, default=HOME / 'unixnu/work/num/venv/bin/python'); ap.add_argument('--workers', type=int, default=8); ap.add_argument('--keep', type=Path, help='copy the test program there'); args = ap.parse_args()
METALLIB = args.run / 'air/root/System/Library/Frameworks/QuartzCore.framework/default.metallib'; MESA = args.run / 'mesa/src'; BUILT = args.run / 'mesa-rel'
for p in (args.python, METALLIB, MESA, BUILT): p.exists() or sys.exit(f'check-nativemetal-start: {p} is missing')


def run(cmd, **kw):
    r = subprocess.run(['nice', '-n', '19', *map(str, cmd)], capture_output=True, text=True, **kw)
    if r.returncode: sys.exit(f'check-nativemetal-start: {Path(str(cmd[0])).name} failed:\n{(r.stdout + r.stderr)[-3000:]}')
    return r.stdout


def cut(tree):
    """the deciding code of the pipeline method and the maps, as C++: objects become values, the error text is kept, nothing else is changed"""
    mm = (tree / 'objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm').read_text()
    def part(a, b):
        if mm.count(a) != 1: sys.exit(f'check-nativemetal-start: {a!r} occurs {mm.count(a)} times')
        i = mm.index(a); return mm[i:mm.index(b, i)]
    maps = part('static inline uint32_t nm_v2_map_blend_factor(', 'static inline uint32_t nm_v2_map_stencil_op(')
    for a, b in (('default:                                     return NM_BLEND_ONE;', 'default: gStandIn = f + 1; return NM_BLEND_ONE;'),
                 ('default:                               return NM_BLEND_OP_ADD;', 'default: if (op != MTLBlendOperationAdd) gStandIn = op + 1; return NM_BLEND_OP_ADD;')):
        if maps.count(a) != 1: sys.exit('check-nativemetal-start: a blend map looks different')
        maps = maps.replace(a, b)
    limits = ''.join(part(f'static constexpr {t} {n} =', '\n') + '\n' for t, n in (('NSUInteger', 'kNMV2BufferLayoutStrideDynamic'), ('uint32_t', 'kNMV2MaxComputeBufferSlots'), ('uint32_t', 'kNMV2MaxVertexBindings'), ('uint32_t', 'kNMV2MaxVertexAttrs')))
    code = part('    // Parse optional MTLVertexDescriptor before allocating shader BOs', '    // #237.2: NEVER fabricate a phantom BGRA8 MRT0') \
        + part('    const uint32_t reqSampleCount = descriptor.rasterSampleCount ? (uint32_t)descriptor.rasterSampleCount', '    const uint32_t sampleCount = (uint32_t)nm_v2_effective_sample_count(reqSampleCount, nm_v2_state_chip_id(st));')
    code = re.sub(r'nm_make_error\((\w+),\s*\[NSString stringWithFormat:@("[^"]*"),\s*(.*?)\]\)', r'(say(\2, \3), nullptr)', code, flags=re.S)
    code = re.sub(r'nm_make_error\((\w+),\s*@("[^"]*")\)', r'(say(\2), nullptr)', code)
    code = re.sub(r'\b(MTL\w+Descriptor) \*(\w+) =', r'const \1 \2 =', code).replace('return nil;', 'return true;')
    left = re.findall(r'@|\bnil\b|\[NS|\[self', re.sub(r'"[^"\n]*"|//.*', '', code))
    if left or code.count('return true;') < 6: sys.exit(f'check-nativemetal-start: the cut-out code looks different ({left[:3]}, {code.count("return true;")} refusals)')
    return limits + maps, code


def rust(tree, target): return run(['cargo', 'build', '-q', '-p', 'native-metal-v2-ffi', '--features', 'ipados17'], cwd=tree, env=dict(os.environ, CARGO_TARGET_DIR=str(target), CARGO_BUILD_JOBS='6', CARGO_NET_OFFLINE='true'))


R = 'cpp/air-to-nir'
def flags(tree): return ['-std=c++20', '-O1', '-w', '-DNDEBUG', '-DNM_AIR_HAS_MESA=1', '-DHAVE_FUNC_ATTRIBUTE_PACKED=1', '-DUTIL_ARCH_LITTLE_ENDIAN=1', '-DUTIL_ARCH_BIG_ENDIAN=0', '-DHAVE_PTHREAD=1', '-DHAVE_TIMESPEC_GET=1', '-DHAVE_STRUCT_TIMESPEC=1',
    f'-I{tree / R}/include', f'-I{tree / R}/src', *(f'-isystem{MESA}/{d}' for d in ('include', 'src', 'src/compiler', 'src/compiler/nir', 'src/freedreno', 'src/freedreno/common', 'src/freedreno/ir3')),
    *(f'-isystem{BUILT}/{d}' for d in ('src', 'src/compiler', 'src/compiler/nir', 'src/freedreno/ir3', 'src/freedreno/isa'))]
LIBS = ['-Wl,--start-group', *(BUILT / 'src' / x for x in ('freedreno/ir3/libfreedreno_ir3.a', 'freedreno/isa/libir3encode.a', 'freedreno/isa/libir3decode.a', 'freedreno/common/libfreedreno_common.a', 'compiler/nir/libnir.a',
    'compiler/isaspec/libisaspec.a', 'compiler/libcompiler.a', 'util/libmesa_util.a', 'c11/impl/libmesa_util_c11.a', 'util/libmesa_util_simd.a', 'util/blake3/libblake3.a')), '-Wl,--end-group', '-lpthread', '-lm', '-ldl', '-lz']


TABLE = '#include <cstdint>\n#include <cstdio>\nextern "C" uint16_t nm_v2_map_mtl_pixel_format(uint64_t); int main() {for (int i = 0; i < 1024; ++i) printf("%u\\n", nm_v2_map_mtl_pixel_format(i));}\n'
# (file, old, new): each one must make pipelines fail
BUGS = {'vertex': (0, 'case MTLVertexFormatFloat2: ', 'case 9999: '), 'blend': (0, 'case MTLBlendFactorOneMinusSourceAlpha: ', 'case 9999: '), 'slots': (0, 'kNMV2MaxComputeBufferSlots = 31', 'kNMV2MaxComputeBufferSlots = 1'),
        'step': (1, 'ld.stepFunction != MTLVertexStepFunctionPerVertex &&', 'true &&')}


def variant(name, parts, table, changed=False):
    maps, code = parts
    return f'''namespace {name}_ {{
static uint16_t nm_v2_map_mtl_pixel_format(uint64_t f) {{return known({table}, f);}}
{maps}
static bool refused(const Descriptor &descriptor, Function *vsFn, Function *fsFn, NmV2RenderPipelineMrtExt *made) {{
    const bool synthesizedEmptyDepthFs = false; void *errorPlace = nullptr, **error = &errorPlace;
{code}
    (void)parsedAttrMetalLoc; (void)bindingStrides; (void)bindingPerInstance; (void)bindingDynamicStrideMask; (void)bindingSlotMap; (void)error;
    *made = mrtExt; return false;
}}}}
''', f'{{"{name}", {name}_::refused, {name}_::nm_v2_map_mtl_pixel_format, {name}_::nm_v2_map_vertex_format, {str(changed).lower()}}},'


failed = []
def say(ok, what):
    print(('PASS ' if ok else 'FAIL ') + what, flush=True)
    if not ok: failed.append(what)


with tempfile.TemporaryDirectory(prefix='nm-start-') as tmp, ThreadPoolExecutor(8) as pool:
    tmp = Path(tmp); listing = tmp / 'list.txt'; made = pool.submit(run, [args.python, KIT / 'nativemetal-start-list.py', listing])
    new, old = tmp / 'new', tmp / 'old'; src.export(args.source, new); src.export(args.source, old, without='0007'); (tmp / 'table.cpp').write_text(TABLE)

    def table(tree, name):
        rust(tree, tmp / f'rust-{name}'); run(['g++', tmp / 'table.cpp', tmp / f'rust-{name}/debug/libnative_metal_v2_ffi.a', '-lpthread', '-lm', '-ldl', '-o', tmp / f'table-{name}'])
        (tmp / f'{name}.txt').write_text(run([tmp / f'table-{name}'])); return tmp / f'{name}.txt'
    tables = [pool.submit(table, new, 'new'), pool.submit(table, old, 'old')]
    good = cut(new); made_of = [variant('with', good, 0), variant('without', cut(old), 1), variant('control', good, 0, True)]
    for name, (which, a, b) in BUGS.items():
        parts = list(good)
        if parts[which].count(a) != 1: sys.exit(f'check-nativemetal-start: planted bug does not fit: {a!r}')
        parts[which] = parts[which].replace(a, b); made_of.append(variant(name, parts, 0))
    (tmp / 'variants.inc').write_text(''.join(x for x, _ in made_of) + 'static const Variant kVariants[] = {' + ' '.join(x for _, x in made_of) + '};\n')

    def compiled(source): run(['g++', *flags(new), f'-I{tmp}', f'-I{new}/objc/NativeAdrenoMetalV2', f'-I{new}/schema/include', '-c', source, '-o', tmp / f'{source.stem}.o']); return tmp / f'{source.stem}.o'
    objects = [f.result() for f in [pool.submit(compiled, x) for x in (KIT / 'check-nativemetal-start.cpp', *(new / R / f'src/{f}.cpp' for f in ('mtlb_parser', 'bitcode_reader', 'air_metadata', 'air_to_nir', 'ir3_pipeline', 'air_to_nir_cabi')))]]
    run(['g++', *objects, *LIBS, '-o', tmp / 'start']); print(made.result().strip(), flush=True)
    if args.keep: subprocess.run(['cp', tmp / 'start', listing, *(f.result() for f in tables), args.keep], check=True)
    want = sum(x.startswith('P ') for x in listing.read_text().splitlines())
    r = subprocess.run(['nice', '-n', '19', tmp / 'start', listing, METALLIB, str(args.workers), *(f.result() for f in tables)], capture_output=True, text=True); rows = collections.defaultdict(list)
    for x in r.stdout.splitlines():
        if x.startswith(('OK ', 'BAD ')): ok, who, when, name, why = x.split(' ', 4); rows[who].append((ok == 'OK', when, name, why))
    say(not r.returncode and f'DONE {want}' in r.stdout and len(rows) == len(made_of) and all(len(x) == want for x in rows.values()), f'every variant answered for all {want} pipelines' + ('' if not r.returncode else ': ' + (r.stdout + r.stderr)[-400:]))
    bad = {k: [x[1:] for x in v if not x[0]] for k, v in rows.items()}; count = collections.Counter(x[1] for x in rows['with'])
    say(want > 300 and count['start'] > 20 and not bad['with'], f'with patch 0007: {count["start"]} pipelines at the start and {count["later"]} later ones, {len(bad["with"])} refused')
    for x in bad['with'][:12]: print('   ', *x)
    times = sorted(((int(x[1]), x[2] == 'start', x[3], x[4]) for x in (x.split() for x in r.stdout.splitlines() if x.startswith('TIME '))), reverse=True)
    print(f'     compile time on this PC: {len(times)} different shaders, {sum(x[0] for x in times)} ms; for the start {sum(x[0] for x in times if x[1])} ms; longest ' + ', '.join(f'{x[2]} {x[0]} ms{" (start)" if x[1] else ""}' for x in times[:4]))
    first = sum(x[0] == 'start' for x in bad['without']); seen, asked = set(), None                    # the start ones are first in the list, in their order
    for block in listing.read_text().split('\nE\n'):
        shaders = re.findall(r'^F .*(?:\nC .*)*', block, re.M); seen.update(shaders)
        if block.split()[1:2] and block.split()[1] in {x[1] for x in bad['without'] if x[0] == 'start'}: asked = len(seen); break
    say(asked == 12, f'the list agrees with the phone: g9a compiled 12 shaders and was refused then; here the first refused one comes with shader {asked}')
    say(first > 0 and all(re.search(r'unsupported colorAttachments\[\d\] pixelFormat 550 \| row: why 1 value 550 where \d$', x[2]) for x in bad['without']), f'without it: {first} at the start and {len(bad["without"]) - first} later refused, each at format 550')
    caught = [k for k in BUGS if bad[k]]; say(len(caught) == len(BUGS), f'planted bugs caught {len(caught)} of {len(BUGS)}')
    say(len(bad['control']) == 1 and 'value 549' in bad['control'][0][2], 'control: one unknown format in the list is found, and only that one')
print('check-nativemetal-start:', 'FAIL' if failed else 'PASS'); sys.exit(bool(failed))
