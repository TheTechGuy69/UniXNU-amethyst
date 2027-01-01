#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Test of patch 0009 (NativeMetal, the RGB copy of a video surface) on the PC.
1. check-video-copy.cpp runs the plugin's own functions: when a copy is made, that it is finished before anybody has the texture, that it goes with the texture,
   the limit, and that every failure leaves the raw texture.
2. The GPU program that Mesa made for the Adreno 810 (check-video-copy-ir3.txt) runs instruction by instruction on a small 4:2:0 picture, through the descriptors the
   plugin packed: red, orange, white, grey and more must come out as themselves. An instruction this script does not know stops the test.
3. Planted bugs in both must be seen.
  check-video-copy.py [--source CLONE] [--tree PATCHED_TREE]"""
import argparse, hashlib, os, re, struct, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent; sys.path.insert(0, str(KIT.parent))
import nativemetal_source as src
ap = argparse.ArgumentParser(); ap.add_argument('--source', type=Path, default=Path.home() / 'unixnu/g9-0/NativeMetal'); ap.add_argument('--tree', type=Path); args = ap.parse_args()
failed = []
def say(ok, what):
    print(('PASS ' if ok else 'FAIL ') + what, flush=True)
    if not ok: failed.append(what)
os.environ['ASAN_OPTIONS'] = 'detect_leaks=0'      # the stand-ins never free
def run(cmd): return subprocess.run([str(c) for c in cmd], capture_output=True, text=True)
bits = lambda f: struct.unpack('<I', struct.pack('<f', f))[0]
real = lambda b: struct.unpack('<f', struct.pack('<I', b & 0xffffffff))[0]


def gpu(program, planes, pool, head, size, ten):
    """One compute job: every group and every invocation. planes: luma[y][x], chroma[y][x] = (Cb, Cr), as stored numbers. Returns the written words by byte offset."""
    w, h = size; top = 1023 if ten else 255; out = {}
    imm = {int(m[1]): int(m[2], 16) for m in re.finditer(r'^IMM (\d+) ([0-9a-f]{8})$', program, re.M)}; at = 4 * int(re.search(r'imm@(\d+)', program)[1])
    lines = [x for x in program.split('\n') if x and not x.startswith(('IMM', 'bytes'))]
    # descriptors, A8XX_TEX_MEMOBJ (Mesa 85fda3b3 a8xx_descriptors.xml): address in words 0 and 1, channel order in word 3, the chroma plane in 4 and 5
    tex = pool[0:16]; p0, p1, copy, where = (int(head[k], 16) for k in ('p0', 'p1', 'copy', 'pool')); va = lambda lo, hi: lo & ~63 | (hi & 0x1ffff) << 32
    if va(tex[0], tex[1]) != p0: raise SystemExit('the luma plane is not where the descriptor points')
    if va(tex[4], tex[5]) != p1: raise SystemExit('the chroma plane is not where the descriptor points')
    if tex[6] & 0xffffff != int(head['line']) * 8 or tex[9] >> 17 & 1023 != int(head['line']) // 64: raise SystemExit('a row of the surface is not as long as the descriptor says')
    if (pool[32] | (pool[33] & 0x1ffff) << 32) != copy: raise SystemExit('the copy is not where the buffer descriptor points')
    if (pool[48] | (pool[49] & 0x1ffff) << 32) != where + 256: raise SystemExit('the sizes are not where the descriptor points')
    swiz = [(tex[3] >> s) & 7 for s in head['swizAt']]
    def texel(u, v):
        fx, fy = u * w, v * h; x, y = min(w - 1, max(0, int(fx))), min(h - 1, max(0, int(fy))); assert abs(fx - x - .5) < 1e-3 and abs(fy - y - .5) < 1e-3, 'not the middle of a pixel'
        cx, cy = fx / 2 - .5, fy / 2 - .5; x0, y0 = int(cx // 1), int(cy // 1); ax, ay = cx - x0, cy - y0; cw, ch = w // 2, h // 2
        c = lambda i, j: planes[1][min(ch - 1, max(0, j))][min(cw - 1, max(0, i))]
        uv = [((c(x0, y0)[k] * (1 - ax) + c(x0 + 1, y0)[k] * ax) * (1 - ay) + (c(x0, y0 + 1)[k] * (1 - ax) + c(x0 + 1, y0 + 1)[k] * ax) * ay) / top for k in (0, 1)]
        raw = [planes[0][y][x] / top, uv[0], uv[1], 1.0]                                          # G8_B8R8: Y, Cb, Cr (Mesa fd6_view.cc fdl6_format_swiz)
        return [{head['ids'][k]: raw[k] for k in range(4)}.get(s, {head['zero']: 0.0, head['one']: 1.0}.get(s)) if s != head['same'] else raw[i] for i, s in enumerate(swiz)]
    def reg(t): m = re.fullmatch(r'([rcp])(\d+)\.([xyzw])', t); return m[1], int(m[2]) * 4 + 'xyzw'.index(m[3])
    def one(gx, gy, lx, ly):
        r = {192: gx, 193: gy, 194: 0, 0: lx, 1: ly, 2: 0}; c = {at + k: v for k, v in imm.items()}; p = {}; skip = None
        for full in lines:
            line = full.strip()
            if line.endswith(':'):
                if skip == line[:-1]: skip = None
                continue
            if skip: continue
            rpt = 0
            while (m := re.match(r'\((sy|ss|jp|eogm|nop\d|rpt(\d))\)\s*', line)): rpt = int(m[2] or rpt); line = line[m.end():]
            op, _, rest = line.partition(' '); rest = rest.replace('(last)', ''); sat = '(sat)' in rest; rest = rest.replace('(sat)', ''); a = [x.strip() for x in rest.split(',')]
            if op in ('nop', 'end', 'shps', 'getone', 'shpe', 'sam.base0', 'mova1.u', 'alias.tex.b32.0'):
                if op == 'mova1.u': a1 = int(a[1])
                if op == 'alias.tex.b32.0' and a[1] != '(0x0)': raise SystemExit('unknown instruction: ' + full)
                continue
            for k in range(rpt + 1):
                def src(t):
                    step = k if t.startswith('(r)') else 0; t = t.replace('(r)', '')
                    if re.fullmatch(r'\(-?[\d.]+\)', t): return bits(float(t[1:-1]))
                    if re.fullmatch(r'-?\d+|0x[0-9a-f]+', t): return int(t, 0) & 0xffffffff
                    kind, n = reg(t); return (r if kind == 'r' else c)[n + step]
                d = reg(a[0])[1] + k if re.fullmatch(r'[rp]\d+\.[xyzw]', a[0]) else None; s = lambda n: src(a[n]); v = None
                f = lambda x: real(bits(min(1.0, max(0.0, x)) if sat else x))
                if op == 'ldc.u.offset0.2.imm.base0' and a[1:] == ['0', '3']: r[d], r[d + 1] = pool[64], pool[65]
                elif op == 'ldc.4.k.imm.base0' and a == ['c[a1.x]', '0', '3']:
                    for n in range(4): c[a1 + n] = pool[64 + n]
                elif op == 'stc.u32': c[int(re.fullmatch(r'c\[(\d+)\]', a[0])[1])] = r[reg(a[1])[1]]
                elif op == 'rcp': v = bits(1 / real(s(1)))
                elif op == 'cov.u32f32': v = bits(float(s(1)))
                elif op == 'cov.f32u32': v = int(max(0, real(s(1))))
                elif op in ('mov.f32f32', 'mov.u32u32'): v = s(1)
                elif op == 'shl.b': v = s(1) << s(2)
                elif op == 'shr.b': v = s(1) >> s(2)
                elif op == 'or.b': v = s(1) | s(2)
                elif op == 'shlg': v = (s(2) << s(1)) | s(3)
                elif op == 'add.u': v = s(1) + s(2)
                elif op == 'mull.u': v = (s(1) & 0xffff) * (s(2) & 0xffff)
                elif op == 'madsh.m16': v = (((s(1) >> 16) * (s(2) & 0xffff)) << 16) + s(3)
                elif op == 'add.f': v = bits(f(real(s(1)) + real(s(2))))
                elif op == 'mul.f': v = bits(f(real(s(1)) * real(s(2))))
                elif op == 'mad.f32': v = bits(f(real(s(1)) * real(s(2)) + real(s(3))))
                elif op == 'rndne.f': v = bits(float(round(real(s(1)))))
                elif op == 'cmps.u.lt': p[a[0]] = s(1) < s(2)
                elif op == 'brao':                                                                   # jumps when one of the two is true
                    if any(p[x.lstrip('!')] != x.startswith('!') for x in a[:2]): skip = a[2].lstrip('#')
                elif op == 'saml.base0' and a[0].startswith('(f32)(') and a[3:] == ['s#1', 't#0']:
                    m = re.fullmatch(r'\(f32\)\(([xyzw]+)\)(r\d+\.[xyzw])', a[0]); n = reg(a[1])[1]; got = texel(real(r[n]), real(r[n + 1]))
                    for i, ch in enumerate(m[1]): r[reg(m[2])[1] + i] = bits(got['xyzw'.index(ch)])
                elif op == 'stib.b.untyped.1d.u32.1.imm.base0' and a[2] == '2':
                    off = s(1) * 4
                    if off in out: raise SystemExit('one pixel written twice')
                    out[off] = s(0)
                else: raise SystemExit('unknown instruction: ' + full)
                if v is not None: r[d] = v & 0xffffffff
    for gy in range(int(head['gy'])):
        for gx in range(int(head['gx'])):
            for ly in range(8):
                for lx in range(8): one(gx, gy, lx, ly)
    return out


K = {0: (.299, .114), 1: (.2126, .0722), 2: (.2627, .0593), 3: (.212, .087)}     # Kr, Kb: BT.601, BT.709, BT.2020, SMPTE 240M
def encode(rgb, matrix, full, ten):
    kr, kb = K[matrix]; r, g, b = (x / 255 for x in rgb); y = kr * r + (1 - kr - kb) * g + kb * b; cb, cr = (b - y) / (2 - 2 * kb), (r - y) / (2 - 2 * kr); n = 4 if ten else 1; top = 1023 if ten else 255
    return tuple(round(x) for x in ((y * top, cb * top + 128 * n, cr * top + 128 * n) if full else (16 * n + 219 * n * y, 128 * n + 224 * n * cb, 128 * n + 224 * n * cr)))
COLOURS = {'red': (220, 53, 60), 'orange': (240, 140, 30), 'white': (255, 255, 255), 'grey': (128, 128, 128), 'black': (0, 0, 0), 'green': (40, 180, 90), 'blue': (30, 60, 200), 'skin': (224, 172, 140)}


with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp); tree = args.tree
    if not tree: tree = tmp / 'nm'; src.export(args.source, tree)
    objc = tree / 'objc/NativeAdrenoMetalV2'; mm = (objc / 'NativeAdrenoMetalV2.mm').read_text(); header = (objc / 'NMV2VideoCopy.h').read_text()
    i = mm.index('static BOOL nm_v2_refresh_ycbcr_raw_shadow_plane('); j = mm.index('static void nm_v2_make_video_copy('); body = mm[i:mm.index('\n}\n', j) + 3]
    k = mm.index('        if (!_parentTexture && _plane1Res.token_id != 0 && _plane1Res.token_id != _res.token_id) {\n            nm_v2_resource_destroy('); gone = mm[k:mm.index('        if (_smallSlab) {', k)]
    k = mm.index('            if (_iosurfaceShadowRoot) [st _releaseShadowRoot:', k); roots = mm[k:mm.index('        }\n        _ownsShadowRootRef = NO;', k)]
    def plain(body, gone=gone, roots=roots):
        t = body + 'void NMV2Texture::dealloc(NMV2DeviceState *st) {\n    NmV2Device *dev = st->_dev;\n' + gone + '        nm_v2_resource_destroy(dev, _res.token_id, 0, 0, 0);\n        if (_ownsShadowRootRef) {\n' + roots + '        }\n}\n'
        t = re.sub(r'\[st->_shadowCond (un)?lock\]', r'st->_shadowCond->\1lock()', t); t = re.sub(r'\[st _releaseShadowRoot:(\w+)\]', r'st->_releaseShadowRoot(\1)', t)
        t = re.sub(r'\[st _ycbcrCscPipelineForMatrix:((?:.|\n)+?)\s+fullRange:((?:.|\n)+?)\s+isP010:((?:.|\n)+?)\s+outPipe:&pipe\]', r'st->pipeline(\1, \2, \3, &pipe)', t)
        return t.replace('tex->_desc.', 'tex->_desc->').replace('[rawDesc copy]', 'rawDesc->copy()').replace('rgb.', 'rgb->')
    pm4 = tree / 'cpp/pm4-a740'; objects = tmp / 'pm4'; objects.mkdir(); flags = ['-std=c++20', '-w', '-O1', '-I', pm4 / 'include', '-I', pm4 / 'src', '-I', pm4 / 'third_party/mesa-registers/generated', '-I', tree / 'schema/include', '-I', tree]
    units = [x for x in (pm4 / 'sources.txt').read_text().split('\n') if x and not x.startswith('#')]
    with ThreadPoolExecutor(6) as pool: built = list(pool.map(lambda x: run(['clang++', *flags, '-c', pm4 / x, '-o', objects / (Path(x).stem + '.o')]), units))
    if any(r.returncode for r in built): sys.exit('the plugin\'s descriptor code does not build: ' + next(r.stderr for r in built if r.returncode)[:1500])
    def build(x):
        n, text, head, strict = x; d = tmp / f'v{n}'; d.mkdir(); (d / 'copy.inc').write_text(text); (d / 'NMV2VideoCopy.h').write_text(head)
        r = run(['clang++', '-std=c++20', '-O1', '-g1', *(['-Wall', '-Werror', '-Wno-unused-function', '-Wno-unused-private-field'] if strict else ['-w']), '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', d, '-I', objc, *flags[3:], '-I', tree / 'cpp/air-to-nir/include',
                 KIT / 'check-video-copy.cpp', *objects.glob('*.o'), '-o', d / 'copy'])
        if r.returncode: return 2, 'does not compile: ' + r.stderr[:1500], d
        q = run([d / 'copy']); z = run([d / 'copy', 'nocall']); return q.returncode or z.returncode, q.stdout[:1500] + q.stderr[:600] + z.stdout[:300] + z.stderr[:300], d
    rc, text, good = build((0, plain(body), header, True)); say(rc == 0, 'the copy: finished before the texture is handed out, one job per picture, gone with the texture, at most two wallpapers, every failure = the raw texture' + ('' if rc == 0 else ': ' + text))

    # the GPU program on real colours
    a8 = ''.join(p.read_text() for p in sorted((pm4 / 'third_party/mesa-registers/generated').glob('a*xx*.h'))); num = lambda n: int(re.search(rf'\b{n}\b\s*=?\s*(0x[0-9a-fA-F]+|\d+)', a8)[1], 0)
    layout = {'swizAt': [num(f'A8XX_TEX_MEMOBJ_3_SWIZ_{x}__SHIFT') for x in 'XYZW'], 'ids': [num('A8XX_SWIZ_' + x) for x in 'XYZW'], 'zero': num('A8XX_SWIZ_ZERO'), 'one': num('A8XX_SWIZ_ONE'), 'same': num('A8XX_SWIZ_IDENTITY')}
    listing = (KIT / 'check-video-copy-ir3.txt').read_text(); pipe = (tree / 'cpp/air-to-nir/src/ir3_pipeline.cpp').read_text(); i = pipe.index('LoweringResult compile_ycbcr_csc_cs(')
    say(hashlib.sha256(pipe[i:pipe.index('\n}\n', i) + 3].encode()).hexdigest() in listing.split('\n')[1], 'the listed GPU programs are made from this patch\'s shader')
    programs = {tuple(map(int, x.split('\n', 1)[0].split())): x.split('\n', 1)[1] for x in listing.split('\n== ')[1:]}
    say(len(programs) == 16, '16 GPU programs: 4 matrices, 2 ranges, 8 and 10 bits')
    W, H = 16, 8; names = list(COLOURS); blocks = [[COLOURS[names[(y // 4) * 4 + x // 4]] for x in range(W)] for y in range(H)]
    FOUR = {'420f': ('34323066', 1, 0), '420v': ('34323076', 0, 0), 'x420': ('78343230', 0, 1), 'xf20': ('78663230', 1, 1)}
    def picture(exe, four, attribute, truth, change=lambda p: p, direct=1, feed=lambda t: t):
        code, full, ten = FOUR[four]; r = run([exe, 'pool', code, attribute, direct])
        if r.returncode: raise SystemExit('no copy made: ' + r.stdout + r.stderr[:500])
        m = re.match(r'planes (?P<p0>\w+) (?P<p1>\w+) copy (?P<copy>\w+) pool (?P<pool>\w+) groups (?P<gx>\d+) (?P<gy>\d+) matrix (?P<matrix>\d+) full (?P<full>\d) ten (?P<ten>\d) stride (?P<stride>\d+) line (?P<line>\d+)\n', r.stdout); head = {**m.groupdict(), **layout}
        pool = [int(x, 16) for x in r.stdout[m.end():].split()]; yuv = [[feed(encode(c, truth, full, ten)) for c in row] for row in blocks]
        planes = [[y[0] for y in row] for row in yuv], [[yuv[2 * y][2 * x][1:] for x in range(W // 2)] for y in range(H // 2)]
        out = gpu(change(programs[int(head['matrix']), int(head['full']), int(head['ten'])]), planes, pool, head, (W, H), ten); stride = int(head['stride'])
        if sorted(out) != [y * stride + 4 * x for y in range(H) for x in range(W)]: raise SystemExit('not every pixel once')
        got = {}
        for y in (1, 2, 5, 6):
            for x in range(W):
                if x % 4 in (1, 2): v = out[y * stride + 4 * x]; assert v >> 24 == 255, 'not opaque'; got.setdefault(names[(y // 4) * 4 + x // 4], set()).add(((v >> 16) & 255, (v >> 8) & 255, v & 255))    # BGRA8: blue first in memory
        return got
    def right(got, far=2): return all(len(v) == 1 and max(abs(a - b) for a, b in zip(next(iter(v)), COLOURS[n])) <= far for n, v in got.items())
    wall = picture(good / 'copy', '420f', 6, 0); say(right(wall), 'the wallpaper\'s kind (420f, matrix 6): ' + ', '.join(f'{n} {COLOURS[n]} -> {sorted(v)[0]}' for n, v in wall.items() if n in ('red', 'orange', 'white', 'grey')))
    say(right(picture(good / 'copy', '420f', -1, 0)), 'a surface that names no matrix: BT.601, as QuartzCore 21H461'); say(right(picture(good / 'copy', '420f', 6, 0, direct=0)), 'the same through a copied plane')
    todo = [(f, a, t) for f in FOUR for a, t in ((6, 0), (1, 1), (9, 2), (7, 3))]
    with ThreadPoolExecutor(6) as pool: say(all(pool.map(lambda x: right(picture(good / 'copy', *x)), todo)), f'{len(todo)} more kinds: 8 and 10 bits, both ranges, BT.601, BT.709, BT.2020, SMPTE 240M; 8 colours each')
    wrong = {'BT.709 numbers for a BT.601 picture': lambda: picture(good / 'copy', '420f', 1, 0), 'a 420v picture read as 420f': lambda: picture(good / 'copy', '420f', 6, 0, feed=lambda t: (16 + round(t[0] * 219 / 255), 128 + round((t[1] - 128) * 224 / 255), 128 + round((t[2] - 128) * 224 / 255))),
             'Cb and Cr exchanged': lambda: picture(good / 'copy', '420f', 6, 0, feed=lambda t: (t[0], t[2], t[1])), 'one number of the matrix without its sign': lambda: picture(good / 'copy', '420f', 6, 0, lambda p: p.replace('bf36d1a2', '3f36d1a2')),
             'red and blue exchanged': lambda: picture(good / 'copy', '420f', 6, 0, lambda p: p.replace('shlg r4.w, 16,', 'shlg r4.w, 99,').replace('(last)r4.z\n', '(last)r4.w\n').replace('shlg r4.w, 99, r4.w', 'shlg r4.w, 16, r4.z'))}
    seen = [n for n, f in wrong.items() if not right(f())]; say(len(seen) == len(wrong), f'wrong colours seen: {len(seen)} of {len(wrong)}' + ''.join('; NOT: ' + n for n in wrong if n not in seen))

    # planted bugs in the plugin's own code
    HEAD = [('mtlPixelFormat >= 500', 'mtlPixelFormat >= 499'), ('mtlPixelFormat <= 505', 'mtlPixelFormat <= 549'), ('if (!known) return kBt601;', ''), ('attribute == 1 ?', 'attribute == 6 ?'), ('kBt2020 : kBt601', 'kBt2020 : kBt709'), ('return fourcc == 0x34323066u', 'return fourcc == 0x34323076u'),
            ('96ull << 20', '900ull << 20'), ('96ull << 20', '60ull << 20'), ('now_.fetch_sub(bytes, std::memory_order_relaxed);', '(void)bytes;')]
    BODY = [('nm_v2_dispatch_ycbcr_csc_if_needed(st, tex, YES)', 'nm_v2_dispatch_ycbcr_csc_if_needed(st, tex, NO)'), ('!= NM_V2_OK) return NO;   // not finished: not shown', '== 12345) return NO;'), ('            tex->_ycbcrCscLastSeed = curSeed;\n            tex->_ycbcrCscValid = YES;', ''),
            ('tex->_ycbcrCscValid && tex->_ycbcrCscLastSeed == curSeed', 'tex->_ycbcrCscValid'), ('            tex->_plane1Res = raw1;\n', ''), ('            tex->_desc = rawDesc;\n', ''), ('            tex->_nmPixelFormat = rawFormat;\n', ''), ('            tex->_gpuReadOnly = rawRo;\n', ''), ('            tex->_plane1ShadowRoot = shadow1;\n', ''),
            ('            tex->_bufferOffset = rawOffset;\n', ''), ('            tex->_ycbcrCscFmt = 0u;\n', ''), ('            tex->_physRange = range0;\n', ''), ('        tex->_bufferOffset = 0u;\n', ''), ('        tex->_plane1Res = NmV2ResourceInfo{};\n', ''), ('        tex->_isImmutableGpuRo = YES;\n', ''), ('        tex->_ycbcrCscBytes = allocBytes;\n', ''),
            ('            nm_v2_resource_destroy(st->_dev, copy.token_id, copy.token_generation, copy.token_kind, copy.token_flags);\n            budget.give(allocBytes);\n            result = nm_v2_video_copy::kGpu;', '            budget.give(allocBytes);\n            result = nm_v2_video_copy::kGpu;'),
            ('            budget.give(allocBytes);\n            result = nm_v2_video_copy::kGpu;', '            result = nm_v2_video_copy::kGpu;'), ('            budget.give(allocBytes);\n            result = nm_v2_video_copy::kNoMemory;', '            result = nm_v2_video_copy::kNoMemory;'), ('MTLTextureUsageRenderTarget | MTLTextureUsageShaderWrite', 'MTLTextureUsageRenderTarget'),
            ('memcpy(dstRow, srcBase + y * sr->_origBpr, rowCopy);', 'memcpy(dstRow, srcBase + y * sr->_shadowBpr, rowCopy);'), ('sr->_lastSyncedSeed = curSeed;', ''), ('(h + 7u) / 8u', 'h / 16u'), ('rc = nm_v2_batch_barrier(cscBatch, 1u, 1u);', 'rc = nm_v2_batch_barrier(cscBatch, 0u, 1u);'),
            ('const bool known = sGet && ', 'const bool known = ')]
    PACK = [('tp.plane1_gpu_va = tex->_ycbcrCscSrcPlane1.gpu_va;', 'tp.plane1_gpu_va = tex->_ycbcrCscSrcPlane0.gpu_va;'), ('{NM_A740_SWIZ_BLUE, NM_A740_SWIZ_RED, NM_A740_SWIZ_GREEN, NM_A740_SWIZ_ALPHA}', '{0, 0, 0, 0}'), ('tp.gpu_va = tex->_ycbcrCscSrcPlane0.gpu_va;', 'tp.gpu_va = tex->_ycbcrCscSrcPlane1.gpu_va;'), ('nm_a740_pack_buffer_descriptor(tex->_res.gpu_va,', 'nm_a740_pack_buffer_descriptor(tex->_res.gpu_va + 4096,'),
            ('tp.plane1_stride_bytes = tex->_ycbcrCscPlane1Stride;', 'tp.plane1_stride_bytes = tex->_ycbcrCscPlane1Stride * 2u;'), ('uboParams[2] = dstBpr;', 'uboParams[2] = w * 4u + 4u;'), ('descPool.gpu_va + 256ULL', 'descPool.gpu_va + 320ULL')]
    GONE = [('gNmV2VideoCopies.give(_ycbcrCscBytes);', ''), ('_ycbcrCscSrcPlane1.token_id != 0 &&', '_ycbcrCscSrcPlane1.token_id == 1 &&'), ('_ycbcrCscSrcPlane0.token_id != 0 &&', '_ycbcrCscSrcPlane0.token_id == 1 &&')]; ROOTS = [('if (_ycbcrCscP1ShadowRoot) [st _releaseShadowRoot:_ycbcrCscP1ShadowRoot];', '')]
    jobs = []
    for group, text in ((HEAD, header), (BODY + PACK, body), (GONE, gone), (ROOTS, roots)):
        for old, new in group:
            if text.count(old) != 1: say(False, f'planted bug does not fit ({text.count(old)}): {old[:60]!r}'); continue
            t = text.replace(old, new); jobs.append((old, (old, new) in PACK, (len(jobs) + 1, plain(t if text is body else body, t if text is gone else gone, t if text is roots else roots), t if text is header else header, False)))
    def caught(x):
        old, pack, job = x; rc, text, d = build(job)
        if 'does not compile' in text: return False, text
        if rc: return True, ''
        if not pack: return False, 'not seen'
        try: return not right(picture(d / 'copy', '420f', 6, 0)), 'the picture is right'
        except (SystemExit, AssertionError, KeyError): return True, ''
    with ThreadPoolExecutor(6) as pool: answers = list(pool.map(caught, jobs))
    for (old, _, _), (ok, why) in zip(jobs, answers):
        if not ok: print('  NOT caught:', repr(old[:70]), why[:300])
    say(all(ok for ok, _ in answers), f'planted bugs in the plugin\'s code caught {sum(ok for ok, _ in answers)} of {len(answers)}')

    # the same code read as Objective-C++ with ARC, with stand-ins for Apple's classes: spelling, types, ownership; not Apple's headers
    def cut(a, b, last=True): i = mm.index(a); j = mm.index(b, i); return mm[i:j + (len(b) if last else 0)]
    text = '#include "check-video-copy-objc.h"\n' + cut('struct NMV2YCbCrCscPipeline {', '\n};\n') + '@interface NMV2DeviceState : NSObject {\n@public\n    NmV2Device *_dev; NmV2DeviceInfo _devInfo; NSCondition *_shadowCond; std::atomic<uint64_t> _diagShadowUploadCount; std::mutex _airCompilerLock;\n' \
        + cut('    NmAirCompiler *_airCompiler;\n', '_ycbcrCscPipelines[16];\n') + '}\n- (BOOL)_allocShaderBinaryBytes:(uint64_t)n bytes:(const void *)b outSlab:(NMV2ShaderBinarySlab *__strong *)s outInfo:(NmV2ResourceInfo *)i outRc:(int32_t *)rc;\n- (void)_armAirCompilerTeardownWithDelayNs:(uint64_t)ns;\n@end\n@interface NMV2Texture : NSObject {\n@public\n' \
        + '    NMV2Texture *_parentTexture; NmV2ResourceInfo _res, _plane1Res; NMV2IoSurfaceRoot *_iosurfaceRoot; NMV2IoSurfaceShadowRoot *_iosurfaceShadowRoot, *_plane1ShadowRoot; NMV2PhysRange _physRange, _plane1PhysRange; MTLTextureDescriptor *_desc; IOSurfaceRef _iosurface;\n' \
        + '    NSUInteger _bytesPerRow, _plane1BytesPerRow, _bytesPerImage, _bufferOffset; uint16_t _nmPixelFormat, _layout; BOOL _gpuReadOnly, _isImmutableGpuRo;\n' + cut('    NmV2ResourceInfo _ycbcrCscSrcPlane0;\n', '    uint64_t _ycbcrCscBytes;\n') + '}\n@end\n' \
        + '@implementation NMV2DeviceState\n' + cut('- (BOOL)_ycbcrCscPipelineForMatrix:(uint8_t)matrix\n', '\n}\n') + '@end\n' \
        + cut('static nm_v2_video_copy::Budget gNmV2VideoCopies;\n', 'static BOOL nm_v2_refresh_ycbcr_raw_shadow_plane(', False) + body + cut('static void nm_v2_tell_video_copy(NmV2Device *dev, uint32_t result, uint32_t matrix, bool full, bool known, uint32_t attribute, uint64_t ns) {', '\n}\n') + '#endif\n'
    def reads(x):
        (tmp / 'copy.mm').write_text(x)
        return run(['clang++', '-x', 'objective-c++', '-std=c++20', '-fobjc-arc', '-fobjc-runtime=macosx', '-fblocks', '-fsyntax-only', '-Wall', '-Wno-unused-function', '-Wno-objc-root-class', '-Wno-incomplete-implementation', '-Wno-undefined-internal', '-Wno-unused-but-set-variable', '-Werror', '-I', KIT, '-I', objc, '-I', tree / 'cpp/air-to-nir/include', *flags[3:], tmp / 'copy.mm'])
    r = reads(text); say(r.returncode == 0, 'the added Objective-C++ compiles with stand-ins for Apple\'s classes' + ('' if not r.returncode else ': ' + r.stderr[:3000]))
    say(reads(text.replace('[rawDesc copy]', '[rawDesc copies]')).returncode != 0, 'control: a misspelt method in it is seen')
    say(all(mm.index(d) < mm.index(body[:60]) for d in ('static inline uint64_t nm_v2_uptime_ns(void) {', 'static inline uint64_t nm_v2_fence_wait_timeout_ns(void) {', 'static void nm_v2_diag_logf(', '#include <mutex>', '#include <dlfcn.h>', 'include/pm4_a740/descriptors_a740.h"', '#include "NMV2VideoCopy.h"', 'struct NMV2PhysRange {', '@interface NMV2Texture : NMV2Object'))
        and mm.index('static nm_v2_picture::Teller gNmV2Pictures') < mm.index('static void nm_v2_tell_video_copy(NmV2Device *dev, uint32_t result, uint32_t matrix, bool full, bool known, uint32_t attribute, uint64_t ns) {'), 'what the new code uses stands before it in the file')

    # where it is called from: behind its switch, on both ways a surface becomes a texture, and before every read
    call = re.findall(r'if \(bindBiPlanarYCbCr && nm_v2_video_copy::wanted\(rawMtlFmt\) && \(nm_v2_picture_switches\(st->_dev\) & nm_v2_picture::kConvert\)\) \{\n +nm_v2_make_video_copy\(st, tex, ycbcrFmt, \(uint64_t\)desc\.usage\);\n +\}\n#endif\n +return tex;', mm)
    say(len(call) == 2 and mm.count('nm_v2_make_video_copy(st') == 2, 'made at the two places where a surface becomes a texture, as the last step, only with the switch')
    use = mm[mm.index('static inline void nm_v2_append_texture_accesses('):]; use = use[:use.index('\n}\n')]; say(use.index('videoCopy->_ycbcrCscFmt') < use.index('_isBufferShadow'), 'every draw looks first whether the surface has a new picture')
    say('Sharky Wang' in header and 'b41ac01' in header and '100be55' in header and header.startswith('// SPDX-License-Identifier: BSD-2-Clause-Patent') and 'Sharky Wang' in pipe, 'credit and licence of UniXNU/NativeMetal are in the code')
print('check-video-copy:', 'FAIL' if failed else 'PASS'); sys.exit(1 if failed else 0)
