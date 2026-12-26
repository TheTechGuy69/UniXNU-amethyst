#!/usr/bin/env python3
"""gr2d: host checks of patches/mesa/gr2d-a810-sysmem-vpc.patch and mesa_overlay.py. No network, no GPU.

  check-mesa-a810.py                             the patch's text, the layout in tile memory, gr2b's captured registers, the overlay, mutants
  check-mesa-a810.py --mesa DIR --unixnu DIR     also: Mesa at its pin in DIR (a git clone, not changed) with UniXNU's recorded patches and ours:
                                                 UniXNU's own patch check, Mesa's generated tables (only the A810's row, only three values), and
                                                 Mesa's own fd6_gmem_cache.h compiled for old and new. Needs mako and lxml in this Python."""
import argparse, importlib.util, json, re, subprocess, sys, tempfile
from pathlib import Path
import mesa_overlay

PATCH = mesa_overlay.PATCHES / 'gr2d-a810-sysmem-vpc.patch'
TABLE = 'src/freedreno/common/freedreno_devices.py'
K, GMEM = 1024, 576 * 1024
WANT = dict(sysmem_vpc_attr_buf_size=32 * K, sysmem_vpc_pos_buf_size=12 * K, sysmem_vpc_bv_pos_buf_size=20 * K)
# Turnip's present A810: a8xx_gen1 + UniXNU's turnip-a810-sysmem-ccu.patch. attr, pos, bv, color, depth
OLD = (128 * K, 64 * K, 32 * K, 64 * K, 256 * K)
NEW = (32 * K, 12 * K, 20 * K, 64 * K, 256 * K)
TILE = (16 * K, 12 * K, 20 * K, 16 * K, 256 * K)
# gr2b's three hang captures, the same words each time: 9315 9314 9317 9316 9319 9318 and RB_CCU_CACHE_CNTL (88e5)
CAPTURED = dict(attr=(0x68000, 0x20000), pos=(0x58000, 0x10000), bv=(0x88000, 0x8000), ccu=0x00084048)


def check(ok, what):
    if not ok:
        raise AssertionError(what)


def layout(sizes, gmem=GMEM):
    """fd6_gmem_cache.h's __calc_gmem_cache_offsets for one CCU: from the top down bv, attr, pos, color, depth."""
    attr, pos, bv, color, depth = sizes
    at, out = gmem, {}
    for name, size in (('bv', bv), ('attr', attr), ('pos', pos), ('color', color), ('depth', depth)):
        at -= size
        out[name] = (at, size)
    return out


def ccu(l, color_fraction):   # RB_CCU_CACHE_CNTL, A8XX: color offset 13:0 and depth offset 29:16 in 4K, color size 15:14, depth size full
    return l['color'][0] >> 12 | color_fraction << 14 | (l['depth'][0] >> 12) << 16


def added(text):
    return [l[1:].strip() for l in text.split('\n') if l.startswith('+') and not l.startswith('+++')]


def patch_text(text):
    check(re.findall(r'^diff --git a/(\S+) b/\1$', text, re.M) == [TABLE], 'one file, the device table')
    check(text.count('\n@@ ') == 1 and not [l for l in text.split('\n') if l.startswith('-') and not l.startswith('---')], 'one place, nothing removed')
    values = {}
    for l in added(text):
        if l.startswith('#'):
            continue
        m = re.fullmatch(r'(\w+) = (\d+) \* 1024,', l)
        check(m, f'only sizes: {l}')
        values[m[1]] = int(m[2]) * K
    check(values == WANT, f'the three sizes of d60076223315: {values}')
    check('sysmem_per_ccu_color_cache_size = 64 * 1024' in text, "beside UniXNU's A810 colour cache lines")


def layouts(new=NEW):
    old, now, tile = layout(OLD), layout(new), layout(TILE)
    for name in ('attr', 'pos', 'bv'):
        check(old[name] == CAPTURED[name], f'the old layout is what the phone ran: {name}')
    check(ccu(old, 1) == CAPTURED['ccu'], 'the old CCU word is what the phone ran')
    check(all(at >= 0 and at % 4096 == 0 for at, _ in now.values()) and sum(new) <= GMEM, 'the new layout fits, on whole 4K')
    check(ccu(now, 1) == 0x00304070, f'the new CCU word {ccu(now, 1):08x}')
    check(now['bv'] == tile['bv'] and old['bv'] != tile['bv'], "BV's position buffer: moved between the modes before, not now")
    check(now['pos'][1] == tile['pos'][1], 'the position buffer has one size in both modes')


def fake_unixnu(root, names=('patches/mesa/one.patch', 'patches/mesa/two.patch')):
    (root / 'scripts/data').mkdir(parents=True); (root / 'patches/mesa').mkdir(parents=True)
    for n in names:
        (root / n).write_text(n)
    (root / 'scripts/data/adreno-compiler-inputs.json').write_text(json.dumps(dict(mesa=dict(commit='x'), patches=list(names))))
    return root


def stops(f, *a):
    try:
        f(*a)
    except SystemExit:
        return True
    return False


def overlay():
    pins = lambda r: json.loads((r / 'scripts/data/adreno-compiler-inputs.json').read_text())
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        a = fake_unixnu(t / 'a'); mesa_overlay.record(a)
        name = f'patches/mesa/{PATCH.name}'
        check(pins(a)['patches'] == ['patches/mesa/one.patch', 'patches/mesa/two.patch', name] and pins(a)['mesa'] == dict(commit='x'), 'recorded last')
        check((a / name).read_bytes() == PATCH.read_bytes(), 'copied whole')
        before = (a / 'scripts/data/adreno-compiler-inputs.json').read_bytes(); mesa_overlay.record(a)
        check((a / 'scripts/data/adreno-compiler-inputs.json').read_bytes() == before, 'a second run changes nothing')
        b = fake_unixnu(t / 'b'); (b / name).write_text('other')
        check(stops(mesa_overlay.record, b) and len(pins(b)['patches']) == 2, 'other contents under our name stop it')
        c = fake_unixnu(t / 'c', (name, 'patches/mesa/one.patch')); (c / name).write_bytes(PATCH.read_bytes())
        check(stops(mesa_overlay.record, c), 'recorded, but not last: stops')
        (t / 'empty').mkdir()
        check(stops(mesa_overlay.record, fake_unixnu(t / 'd'), t / 'empty'), 'no patch: stops')


def workflow():
    w = (mesa_overlay.PATCHES.parents[1] / '.github/workflows/gpu-addon.yml').read_text()
    step, key, build = (w.index(s) for s in ('device/scripts/mesa_overlay.py unixnu', 'id: keys', 'prepare-asteroids-turnip.py --unixnu unixnu'))
    check(step < key < build, "CI records our patch before the cache key is made")
    check('mesa-patch $(shasum' in w, 'inputs.txt names the Mesa patches')


def mutants(text):
    def caught(f, *a):
        try:
            f(*a)
        except AssertionError:
            return True
        return False
    bad = [text.replace('+            sysmem_vpc_pos_buf_size = 12 *', '+            sysmem_vpc_pos_buf_size = 65 *'), text.replace('+            sysmem_vpc_bv_pos_buf_size = 20 * 1024,\n', ''),
           text.replace('+            sysmem_vpc_attr', '+            gmem_vpc_attr'), text.replace(' 1024,\n             # This', ' 1024,\n+            has_sel_b_fneg = False,\n             # This')]
    check(all(b != text for b in bad), 'every mutant changes something')
    n = sum(caught(patch_text, b) for b in bad)
    more = [(128 * K, 64 * K, 32 * K, 128 * K, 256 * K), (32 * K, 12 * K, 32 * K, 64 * K, 256 * K), (32 * K, 12 * K + 512, 20 * K, 64 * K, 256 * K)]
    n += sum(caught(layouts, m) for m in more)
    check(n == len(bad) + len(more), f'mutants caught {n}/{len(bad) + len(more)}')
    return n


STUB = '''#include <stdint.h>
#include <stdio.h>
struct fd_dev_info {uint32_t num_ccu, chip; struct {uint32_t sysmem_per_ccu_depth_cache_size, sysmem_per_ccu_color_cache_size, gmem_ccu_color_cache_fraction,
 gmem_ccu_depth_cache_fraction, gmem_per_ccu_depth_cache_size, gmem_per_ccu_color_cache_size, gmem_vpc_attr_buf_size, gmem_vpc_pos_buf_size, gmem_vpc_bv_pos_buf_size,
 sysmem_ccu_depth_cache_fraction, sysmem_ccu_color_cache_fraction, sysmem_vpc_attr_buf_size, sysmem_vpc_pos_buf_size, sysmem_vpc_bv_pos_buf_size, has_gmem_vpc_attr_buf;} props;};
'''


def with_mesa(mesa, unixnu, ref):
    git = lambda *a, cwd=mesa, **kw: subprocess.run(['git', *map(str, a)], cwd=cwd, check=True, capture_output=True, **kw).stdout
    show = lambda path: git('show', f'{ref}:{path}', cwd=unixnu)
    with tempfile.TemporaryDirectory() as t:
        t = Path(t); u = t / 'unixnu'; (u / 'scripts/data').mkdir(parents=True); (u / 'patches/mesa').mkdir(parents=True); (u / '.cache').mkdir()
        (u / 'scripts/data/adreno-compiler-inputs.json').write_bytes(show('scripts/data/adreno-compiler-inputs.json'))
        (t / 'mesa_patch_identity.py').write_bytes(show('scripts/mesa_patch_identity.py'))
        pins = json.loads((u / 'scripts/data/adreno-compiler-inputs.json').read_text())
        for p in pins['patches']:
            (u / p).write_bytes(show(p))
        src = t / 'src'
        git('worktree', 'add', '-q', '--detach', '--no-checkout', src, pins['mesa']['commit'])
        try:
            touched = {m for p in pins['patches'] for m in re.findall(r'^diff --git a/(\S+) b/', (u / p).read_text(), re.M)}
            git('sparse-checkout', 'set', '--no-cone', '/src/freedreno/', *('/' + x for x in sorted(touched)), cwd=src)
            git('checkout', '-q', '--detach', pins['mesa']['commit'], cwd=src)
            tables = {}
            def table(which):
                regs = t / ('regs-' + which); regs.mkdir()
                for x in sorted((src / 'src/freedreno/registers/adreno').glob('*.xml')):
                    r = subprocess.run([sys.executable, src / 'src/freedreno/registers/gen_header.py', '--rnn', src / 'src/freedreno/registers', '--xml', x, 'py-defines'], capture_output=True)
                    (regs / (x.stem + '.py')).write_bytes(r.stdout)
                tables[which] = subprocess.run([sys.executable, src / TABLE, '-p', regs], check=True, capture_output=True, text=True).stdout.split('\n')
            for p in pins['patches']:
                git('apply', '--whitespace=nowarn', u / p, cwd=src)
            table('old')
            names = mesa_overlay.record(u)
            pins = json.loads((u / 'scripts/data/adreno-compiler-inputs.json').read_text())
            spec = importlib.util.spec_from_file_location('mesa_patch_identity', t / 'mesa_patch_identity.py')
            identity = importlib.util.module_from_spec(spec); spec.loader.exec_module(identity)
            check(stops(identity.validate_recorded_patches, u, src, pins), "UniXNU's check refuses a tree without our patch")
            for n in names:
                git('apply', '--whitespace=nowarn', u / n, cwd=src)
            identity.validate_recorded_patches(u, src, pins)
            table('new')
            diff = [(a, b) for a, b in zip(tables['old'], tables['new']) if a != b]
            check(len(tables['old']) == len(tables['new']) and len(diff) == 1, f'one row changes: {len(diff)}')
            props = [dict(re.findall(r'\.(\w+)=([^,{}]+)', row)) for row in diff[0]]
            check({k: int(v) for k, v in props[1].items() if props[0][k] != v} == WANT and props[0].keys() == props[1].keys(), 'three values change')
            index = re.search(r'__info(\d+) ', diff[0][0])[1]
            users = [l for l in tables['new'] if re.search(rf'&__info{index}\b', l)]
            check(len(users) == 1 and 'Adreno (TM) 810' in users[0], f'the row is the A810 alone: {users}')
            fields = re.findall(r'(\w+)[,;]', STUB[STUB.index('struct {uint32_t'):STUB.index('} props')].replace('struct {uint32_t', ''))
            words = []
            for name, p in zip(('old', 'new'), props):
                init = ', '.join(f'.{f} = {1 if p[f] == "True" else p[f]}' for f in fields)
                c = t / 'a.c'
                c.write_text(STUB + '#include "fd6_gmem_cache.h"\nint main(void) {struct fd_dev_info i = {.num_ccu = %s, .chip = %s, .props = {%s}}; struct fd6_gmem_config g, s;\n'
                             'unsigned left = fd6_calc_gmem_cache_offsets(&i, %d, &g, &s);\n'
                             'printf("%%u %%u %%u %%u %%u %%u %%u %%u %%u %%u %%u\\n", s.vpc_attr_buf_offset, s.vpc_attr_buf_size, s.vpc_pos_buf_offset, s.vpc_pos_buf_size, s.vpc_bv_pos_buf_offset,'
                             's.vpc_bv_pos_buf_size, s.color_ccu_offset, s.color_cache_size, s.depth_ccu_offset, s.depth_cache_size, left); return 0;}\n' % (p['num_ccu'], p['chip'], init, GMEM))
                (t / 'inc/common').mkdir(parents=True, exist_ok=True); (t / 'inc/common/freedreno_dev_info.h').write_text('')
                subprocess.run(['cc', '-Wall', '-Werror', '-I', t / 'inc', '-I', src / 'src/freedreno/common', c, '-o', t / 'a'], check=True)
                got = list(map(int, subprocess.check_output([t / 'a']).split()))
                l = layout(OLD if name == 'old' else NEW)
                check(got[:10] == [v for k in ('attr', 'pos', 'bv', 'color', 'depth') for v in l[k]], f"Mesa's own calculation, {name}: {got}")
                words.append(got[10])
            check(words[0] == words[1] == layout(TILE)['depth'][0], 'the room left for tiles is the same')
        finally:
            subprocess.run(['git', 'worktree', 'remove', '--force', str(src)], cwd=mesa, capture_output=True)
    print("PASS with Mesa: applies after UniXNU's 19 patches, UniXNU's own check takes it (and refuses a tree without it), only the A810's row changes, "
          "only the three sizes; Mesa's own calculation gives the same places; the room for tiles is unchanged")


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--mesa', type=Path); ap.add_argument('--unixnu', type=Path); ap.add_argument('--ref', default='bd4766ae2cc27035a4c0f96360a5dd74a2e5b858')
    a = ap.parse_args()
    text = PATCH.read_text()
    patch_text(text); layouts(); overlay(); workflow(); n = mutants(text)
    print(f"PASS gr2d patch: the A810's three sysmem sizes only; the old layout is gr2b's captured registers, the new one fits; overlay; CI order; mutants {n}/{n} caught")
    if a.mesa:
        with_mesa(a.mesa.resolve(), a.unixnu.resolve(), a.ref)
