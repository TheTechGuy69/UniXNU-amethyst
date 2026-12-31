#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Which pipelines backboardd makes at its start (PLAN-gpu-G9.md 17). Runs iPadOS 17.7.11's own QuartzCore code from the system cache on this PC in an ARM emulator
(unicorn): the whole start routine with its rules, then the description of each pipeline of its table. Every call into Metal, Foundation or libc is answered here and
written down. The cache and the list are Apple's: they stay on this PC, never in git. The answers about the GPU are NativeMetal's (families Apple1 to Apple3, no tile
shaders, no raster order groups).

  PYTHON_WITH_UNICORN nativemetal-start-list.py OUT.txt      list for check-nativemetal-start.cpp; the format is described there"""
import collections, importlib.util, re, struct, sys
from pathlib import Path
from unicorn import UC_ARCH_ARM64, UC_HOOK_BLOCK, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED, UC_MODE_ARM, Uc, UcError
from unicorn.arm64_const import UC_ARM64_REG_CPACR_EL1, UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP, UC_ARM64_REG_X0, UC_ARM64_REG_X29

spec = importlib.util.spec_from_file_location('cache', Path(__file__).with_name('check-nativemetal-imports.py')); cache = importlib.util.module_from_spec(spec); spec.loader.exec_module(cache)
C = cache.Cache(); PG = 0x4000
QC = '/System/Library/Frameworks/QuartzCore.framework/QuartzCore'
FAMILIES = {1001, 1002, 1003, 3001, 3002, 3003, 2001, 2002}   # MTLGPUFamily: what NativeMetal says YES to
# Places in the QuartzCore of 17.7.11 (21H461). expect() below stops when the cache is another one.
START, END, PARSE, CREATE = 0x189655e3c, 0x189656614, 0x18956ff48, 0x18956c000            # the start routine, behind its table; name -> recipe; recipe -> pipeline, asks Metal
QUEUE, REMEMBER, TILE, TIMER, UNLOCK, ARCHIVE = 0x189430300, 0x18942fc1c, 0x1894a5a78, 0x189446390, 0x18970392c, 0x18956c468   # ARCHIVE: Apple's ready-made ones
SIGNPOSTS, HDR_QUESTION, TABLE, ROWS, STUBS = (0x18da80efc, 0x18da80be4), 0x189593f68, 0x189656504, 560, (0x18977d000, 0x18978a000)


def slides():
    seen = set()
    for _, _, m, _ in C.maps:
        if id(m) in seen: continue
        seen.add(id(m)); at, n = struct.unpack_from('<II', m, 0x138)
        for i in range(n):
            a, s, _, so, ss = struct.unpack_from('<5Q', m, at + i * 56)
            if ss: yield a, s, m, so


SLIDES = list(slides())


def page(at):
    """one page of the cache with its pointers as they are at run time (slide info version 2, slide 0)"""
    m, o = C.at(at); b = bytearray(m[o:o + PG])
    for a, s, mm, so in SLIDES:
        if not a <= at < a + s: continue
        ver, size, starts, count, extra, _, mask, add = struct.unpack_from('<6I2Q', mm, so)
        if ver != 2: sys.exit(f'slide info version {ver}, expected 2')
        shift = (mask & -mask).bit_length() - 3

        def chain(base, off):
            while True:
                v, = struct.unpack_from('<Q', b, base + off); d = (v & mask) >> shift; v &= ~mask & (1 << 64) - 1
                struct.pack_into('<Q', b, base + off, v + add if v else 0)
                if not d: return
                off += d
        for k in range(PG // size):
            i = (at - a) // size + k
            if i >= count: break
            p, = struct.unpack_from('<H', mm, so + starts + i * 2)
            if p == 0x4000: continue
            if not p & 0x8000: chain(k * size, p * 4); continue
            j = p & 0x3fff
            while True:
                x, = struct.unpack_from('<H', mm, so + extra + j * 2); chain(k * size, (x & 0x3fff) * 4); j += 1
                if x & 0x8000: break
    return bytes(b)


def exports():
    names = {}
    for path, base in C.images.items():
        if not (path.startswith('/usr/lib/system/') or path in ('/usr/lib/libobjc.A.dylib', '/usr/lib/libc++.1.dylib', '/usr/lib/libc++abi.dylib', '/usr/lib/libMobileGestalt.dylib',
                                                                '/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation')): continue
        b, off = C.at(base); p = off + 32; trie = link = None
        for _ in range(struct.unpack_from('<I', b, off + 16)[0]):
            c, sz = struct.unpack_from('<II', b, p)
            if c == 0x80000033: trie = struct.unpack_from('<II', b, p + 8)
            elif c in (0x22, 0x80000022): trie = struct.unpack_from('<II', b, p + 40)
            elif c == 0x19 and b[p + 8:p + 24].rstrip(b'\0') == b'__LINKEDIT': link = struct.unpack_from('<QQQQ', b, p + 24)
            p += sz
        lb, lo = C.at(link[0] + trie[0] - link[2]); t, todo = lb[lo:lo + trie[1]], [(0, b'')]
        while todo:
            o, pre = todo.pop(); size, q = cache.uleb(t, o)
            if size:
                flags, q2 = cache.uleb(t, q)
                if not flags & 8: names[base + cache.uleb(t, q2)[0]] = pre.decode()[1:]
            q += size; k = t[q]; q += 1
            for _ in range(k):
                e = t.find(b'\0', q); child, after = cache.uleb(t, e + 1); todo.append((child, pre + t[q:e])); q = after
    return names


NAMES = exports()
HEAP, STACK, OBJECTS, BACK = 0x600000000, 0x500000000, 0x700000000, 0x400000000
SCRATCH = HEAP + 0x3f00000
ZERO = {'free', '_ZdlPv', 'malloc_zone_free', 'os_log_type_enabled', 'os_signpost_enabled', '__cxa_atexit', 'os_signpost_id_generate', 'mach_absolute_time', 'getenv', 'pthread_mutex_lock',
        'pthread_mutex_unlock', 'objc_opt_respondsToSelector', 'objc_opt_isKindOfClass', 'MGGetSInt64Answer'}      # ChipID 0: not the one chip that has no 550
SAME = {'objc_release', 'objc_autorelease', 'objc_retain', 'objc_retainAutorelease', 'objc_retainAutoreleasedReturnValue', 'objc_autoreleaseReturnValue'}
OWN = {'_platform_memmove', '_platform_memset', '_platform_memcmp', '_platform_strlen', '_platform_strcmp', '_platform_bzero', '__bzero', '_ZNSt3__112__next_primeEm'}   # plain code, runs as it is


class Machine:
    def __init__(s):
        s.u = u = Uc(UC_ARCH_ARM64, UC_MODE_ARM); s.obj = {}; s.next, s.heap = OBJECTS, HEAP; s.asked = collections.Counter(); s.queued = []; s.textures = []; s.done = False; s.why = ''
        u.reg_write(UC_ARM64_REG_CPACR_EL1, 3 << 20)
        for a, n in ((STACK, 0x200000), (HEAP, 0x4000000), (OBJECTS, 0x1000000), (BACK, PG)): u.mem_map(a, n)
        u.hook_add(UC_HOOK_MEM_UNMAPPED, s.miss); u.hook_add(UC_HOOK_BLOCK, s.block); s.slot = s.alloc(256)
        for a in (QUEUE, REMEMBER, TILE, TIMER, UNLOCK, ARCHIVE, *SIGNPOSTS, END): u.hook_add(UC_HOOK_CODE, s.place, begin=a, end=a)
        # MetalContext: the device, and what it found out about it (2660: as the routine at 0x189562720 fills it from the answers)
        s.ctx = s.alloc(8192); device = s.new()
        for o in (2880, 2888, 0xb48): u.mem_write(s.ctx + o, struct.pack('<Q', device))
        for o in (0x748, 0x7b0, 0x818, 0xa10, 0xa98, 0xb38): u.mem_write(s.ctx + o, struct.pack('<f', 1))       # its hash tables, as its constructor leaves them
        u.mem_write(s.ctx + 2660, struct.pack('<I', 0x800 | 0x20000 | 1 | 4 | 8 | 0x180000 | 2 | 0x400 | 0x10 | 0x200 | 0x100 | 0x40000 | 0x400000)); u.mem_write(s.ctx + 3240, struct.pack('<H', 8))

    def stop(s, why): s.why = s.why or why; s.u.emu_stop()
    def miss(s, u, acc, a, size, val, _):
        try: b = page(a & ~(PG - 1))
        except KeyError: s.why = f'memory {a:#x} at {u.reg_read(UC_ARM64_REG_PC):#x}'; return False
        u.mem_map(a & ~(PG - 1), PG); u.mem_write(a & ~(PG - 1), b); return True
    def X(s, i): return s.u.reg_read(UC_ARM64_REG_X0 + i if i < 29 else UC_ARM64_REG_X29)
    def read(s, a, n):
        out = b''
        while n:
            k = min(n, PG - a % PG)
            try: out += bytes(s.u.mem_read(a, k))
            except UcError: s.u.mem_map(a & ~(PG - 1), PG); s.u.mem_write(a & ~(PG - 1), page(a & ~(PG - 1))); out += bytes(s.u.mem_read(a, k))
            a += k; n -= k
        return out
    def q(s, a): return struct.unpack('<Q', s.read(a, 8))[0]
    def cstr(s, a):
        r = b''
        while b'\0' not in r: r += s.read(a + len(r), 64)
        return r[:r.index(b'\0')].decode(errors='replace')
    def alloc(s, n):
        if n > 1 << 20: s.stop(f'allocation of {n:#x}'); n = 16
        a = s.heap; s.heap += (n + 31) & ~15; return a
    def new(s, **k): a = s.next; s.next += 64; s.obj[a] = {'set': [], 'sub': {}, **k}; return a
    def part(s, of, k, **with_):
        if k not in of: of[k] = s.new(**with_)
        return of[k]
    def text(s, a):          # an NSString: ours, or a constant one of the cache
        return s.obj[a].get('text') if a in s.obj else s.read(s.q(a + 16), s.q(a + 24)).decode(errors='replace') if a else None
    def ret(s, v=None):
        if v is not None: s.u.reg_write(UC_ARM64_REG_X0, v & (1 << 64) - 1)
        s.u.reg_write(UC_ARM64_REG_PC, s.u.reg_read(UC_ARM64_REG_LR))

    def place(s, u, a, size, _):
        if a == END: s.done = True; return u.emu_stop()
        if a == QUEUE: s.queued.append(s.read(s.X(1), 24))
        s.ret(s.slot if a == REMEMBER else 0)

    def block(s, u, a, size, _):
        if STUBS[0] <= a < STUBS[1]:
            w0, w1 = struct.unpack('<2I', s.read(a, 8))
            if w0 & 0x9f00001f == 0x90000001:
                im = (w0 >> 5 & 0x7ffff) << 2 | w0 >> 29 & 3; p = (a >> 12) + im - ((1 << 21) if im >= 1 << 20 else 0) << 12
                if w1 & 0xffc003ff == 0xf9400021: return s.message(s.cstr(s.q(p + (w1 >> 10 & 0xfff) * 8)))
                if w1 & 0xffc003ff == 0x91000021: return s.message(s.cstr(p + (w1 >> 10 & 0xfff)))
        if a in NAMES: s.function(NAMES[a])

    def values(s):
        sp, i = s.u.reg_read(UC_ARM64_REG_SP), 0
        while True: yield s.q(sp + 8 * i); i += 1
    def scan(s, text, form):
        v, pos, n = s.values(), 0, 0
        for m in re.finditer(r'%(hh|h|l)?([xdu])|([^%]+)', form):
            if m[3]:
                if not text.startswith(m[3], pos): break
                pos += len(m[3]); continue
            to = next(v); g = re.compile({'x': '[0-9a-fA-F]+', 'd': '-?[0-9]+', 'u': '[0-9]+'}[m[2]]).match(text, pos)
            if not g: break
            size = {'hh': 1, 'h': 2, None: 4, 'l': 8}[m[1]]; s.u.mem_write(to, (int(g[0], 16 if m[2] == 'x' else 10) & (1 << 8 * size) - 1).to_bytes(size, 'little')); pos = g.end(); n += 1
        return n
    def form(s, text):
        v = s.values()
        def one(m):
            if m[0] == '%%': return '%'
            x = next(v); k = m[3]
            if k == '@': return s.text(x) or ''
            if k == 's': return s.cstr(x)
            if k == 'c': return chr(x & 255)
            x &= (1 << (64 if m[2] in ('l', 'll', 'z') else 32)) - 1; return ('%' + m[1] + k.replace('u', 'd').replace('i', 'd')) % x
        return re.sub(r'%([-0-9]*)(hh|h|ll|l|z)?([@sdiuxXc%])', one, text)

    def function(s, k):
        X = s.X
        if k in SAME: return s.ret(X(0))
        g = re.fullmatch(r'objc_(release|retain)_x(\d+)', k)
        if g: return s.ret(X(int(g[2])) if g[1] == 'retain' else None)
        if k in ZERO or k.startswith(('os_unfair_lock_', '_ZdlPv', '_os_log', '_os_signpost', 'CFPreferences')): return s.ret(0)
        if k == 'MGGetBoolAnswer': return s.ret(1)                                     # the wide colour display: the longer list of formats
        if k in ('objc_autoreleasePoolPush', 'objc_autoreleasePoolPop'): return s.ret(1)
        if k in ('objc_alloc_init', 'objc_alloc', 'objc_opt_new', 'objc_opt_class', 'objc_opt_self'): return s.ret(s.new())
        if k == 'objc_msgSend': return s.message(s.cstr(X(1)))
        if k in ('malloc_create_zone', 'malloc_default_zone'): return s.ret(s.alloc(512))
        if k == 'malloc_set_zone_name': return s.ret()
        if k in ('_Znwm', 'malloc', 'malloc_type_malloc', '_ZnwmSt19__type_descriptor_t'): return s.ret(s.alloc(X(0)))
        if k in ('calloc', 'malloc_type_calloc'): return s.ret(s.alloc(X(0) * X(1)))
        if k in ('malloc_type_zone_malloc', 'malloc_zone_malloc'): return s.ret(s.alloc(X(1)))
        if k in ('malloc_type_zone_calloc', 'malloc_zone_calloc'): return s.ret(s.alloc(X(1) * X(2)))
        if k in ('dispatch_once', 'dispatch_once_f'):
            token, b, f = X(0), X(1), X(2); s.read(token, 8); s.u.mem_write(token, b'\xff' * 8); f = s.q(b + 16) if k == 'dispatch_once' else f
            if f == HDR_QUESTION: return s.ret(0)                                       # an HDR display (format 552): no
            s.u.reg_write(UC_ARM64_REG_X0, b); return s.u.reg_write(UC_ARM64_REG_PC, f)
        if k == 'sscanf': return s.ret(s.scan(s.cstr(X(0)), s.cstr(X(1))))
        if k in ('snprintf', '__snprintf_chk'):
            r = s.form(s.cstr(X(2 if k == 'snprintf' else 4))).encode()
            if X(1): s.u.mem_write(X(0), r[:X(1) - 1] + b'\0')
            return s.ret(len(r))
        if k not in OWN: s.stop(f'the call {k} has no answer here')

    def message(s, k):
        X = s.X; me = X(0); o = s.obj.get(me); arg = X(2); s.asked[k] += 1
        if k == 'supportsFamily:': return s.ret(int(arg in FAMILIES))
        if k in ('colorAttachments', 'attributes', 'layouts', 'vertexBuffers', 'fragmentBuffers') and o is not None: return s.ret(s.part(o['sub'], k, items={}))
        if k == 'objectAtIndexedSubscript:' and o is not None: return s.ret(s.part(o['items'], arg))
        if k == 'UTF8String': t = s.text(me).encode() + b'\0'; a = s.alloc(len(t)); s.u.mem_write(a, t); return s.ret(a)
        if k in ('stringWithFormat:', 'initWithFormat:'): return s.ret(s.new(text=s.form(s.text(arg))))
        if k == 'initWithBytesNoCopy:length:encoding:freeWhenDone:': return s.ret(s.new(text=s.read(arg, X(3)).decode()))
        if k in ('stringWithUTF8String:', 'initWithUTF8String:'): return s.ret(s.new(text=s.cstr(arg)))
        if k == 'stringByAppendingString:': return s.ret(s.new(text=s.text(me) + s.text(arg)) if me else 0)
        if k == 'valueForKey:':                                                         # NSConstantDictionary: class, options, count, keys, values
            if not me: return s.ret(0)
            _, _, n, keys, values = struct.unpack('<5Q', s.read(me, 40)); want = s.text(arg)
            if o is not None or n > 4096: return s.stop('a dictionary that is not in the cache')
            return s.ret(next((s.q(values + 8 * i) for i in range(n) if s.text(s.q(keys + 8 * i)) == want), 0))
        if k in ('unsignedIntValue', 'intValue', 'unsignedIntegerValue') and o is None: return s.ret(s.q(me + 16) if me else 0)   # NSConstantIntegerNumber: class, type, value
        if k == 'setConstantValue:type:withName:':
            t = X(3); base, size = next((b, n) for b, n in ((53, 1), (49, 1), (45, 1), (41, 2), (37, 2), (33, 4), (29, 4), (16, 2), (3, 4), (0, 0)) if b <= t)
            if not size or t - base > 3: return s.stop(f'constant type {t}')
            o['set'].append((s.text(X(4)), t, s.read(arg, size * (t - base + 1)).hex())); return s.ret()
        if k in ('functionDescriptor', 'newCommandQueue', 'commandBuffer', 'renderPassDescriptor', 'renderCommandEncoderWithDescriptor:', 'blitCommandEncoder'): return s.ret(s.new())
        if k == 'newFunctionWithDescriptor:error:':
            d = dict(s.obj[arg]['set']); extra = set(d) - {'setName:', 'setConstantValues:', 'setSpecializedName:'}
            if extra: return s.stop(f'a shader with {extra}')
            c = d.get('setConstantValues:', 0); return s.ret(s.new(name=s.text(d['setName:']), constants=list(s.obj[c]['set']) if c else []))
        if k == 'newRenderPipelineStateWithDescriptor:error:': s.made = s.obj[arg]; return s.ret(s.new())
        if k == 'newFunctionWithName:': return s.ret(s.new(name=s.text(arg), constants=[]))
        if k == 'texture2DDescriptorWithPixelFormat:width:height:mipmapped:': return s.ret(s.new(set=[('setPixelFormat:', arg)]))
        if k == 'newTextureWithDescriptor:': d = dict(s.obj[arg]['set']); s.textures.append((d['setPixelFormat:'], d.get('setStorageMode:', 0))); return s.ret(s.new())
        if re.match(r'set[A-Z][A-Za-z0-9]*:$', k):
            if o is not None: o['set'].append((k, arg))
            return s.ret()
        if k in ('endEncoding', 'generateMipmapsForTexture:', 'retain', 'release', 'autorelease') or k.startswith('copyFromTexture:'): return s.ret()
        s.stop(f'the message {k} has no answer here')

    def call(s, f, *a):
        s.why = ''; s.u.reg_write(UC_ARM64_REG_SP, STACK + 0x180000); s.u.reg_write(UC_ARM64_REG_LR, BACK)
        for i, v in enumerate(a): s.u.reg_write(UC_ARM64_REG_X0 + i, v)
        try: s.u.emu_start(f, BACK, count=50000000)
        except UcError as e: s.why = s.why or str(e)
        if s.why: sys.exit(f'nativemetal-start-list: {s.why}')
        if not s.done and s.u.reg_read(UC_ARM64_REG_PC) != BACK: sys.exit('nativemetal-start-list: no end')
        return s.X(0)

    def pipeline(s, recipe):
        """what Metal is asked for, or None: a "generic" one (a shader with everything in it) only comes ready-made from Apple's archive, else QuartzCore goes without"""
        s.u.mem_write(SCRATCH, recipe + bytes(40)); s.made = None; s.call(CREATE, s.ctx, SCRATCH, SCRATCH + 32, SCRATCH + 40); return s.made


KNOWN = {'setLabel:', 'setFragmentFunction:', 'setVertexFunction:', 'setVertexDescriptor:'}


def lines(s, name, start, d):
    v = dict(d['set']); need = set(v) - KNOWN
    if need or set(d['sub']) - {'colorAttachments'}: sys.exit(f'{name}: a pipeline with {need or set(d["sub"])}')
    yield f'P {name} {int(start)}'
    for w, k in (('v', 'setVertexFunction:'), ('f', 'setFragmentFunction:')):
        f = s.obj[v[k]]; yield f'F {w} {f["name"]}'
        yield from (f'C {n} {t} {x}' for n, t, x in f['constants'])
    table = {'attributes': ('A', ('setFormat:', 0), ('setOffset:', 0), ('setBufferIndex:', 0)), 'layouts': ('L', ('setStride:', 0), ('setStepFunction:', 1), ('setStepRate:', 1)),
             'colorAttachments': ('K', ('setPixelFormat:', 0), ('setWriteMask:', 15), ('setBlendingEnabled:', 0), ('setRgbBlendOperation:', 0), ('setAlphaBlendOperation:', 0), ('setSourceRGBBlendFactor:', 1),
                                  ('setDestinationRGBBlendFactor:', 0), ('setSourceAlphaBlendFactor:', 1), ('setDestinationAlphaBlendFactor:', 0))}
    parts = {**d['sub'], **(s.obj[v['setVertexDescriptor:']]['sub'] if v.get('setVertexDescriptor:') else {})}
    for kind, a in parts.items():
        letter, *keys = table[kind]
        for i, x in sorted(s.obj[a]['items'].items()):
            x = dict(s.obj[x]['set']); more = set(x) - {k for k, _ in keys}
            if more: sys.exit(f'{name}: {kind} with {more}')
            yield ' '.join(map(str, (letter, i, *(x.get(k, std) for k, std in keys))))
    yield 'E'


def main(out):
    if C.images.get(QC) is None or [Machine().read(a, 4).hex() for a in (START, CREATE)] != ['e923b96d', 'fc6fbaa9']: sys.exit('not the QuartzCore of iPadOS 17.7.11 (21H461)')
    s = Machine(); s.call(START, s.ctx)
    if not s.done or not s.queued: sys.exit('the start routine did not get to its end')
    s.done = False; label = lambda d: s.text(dict(d['set'])['setLabel:']).split('.')[-1]
    text, first, without = [], [], 0                                                    # the start ones first, in their order
    for r in s.queued:
        d = s.pipeline(r)
        if d is None: continue
        first.append(label(d)); text += lines(s, label(d), True, d)
    w, = struct.unpack('<I', s.read(TABLE, 4)); im = (w >> 5 & 0x7ffff) << 2 | w >> 29 & 3; base = ((TABLE >> 12) + im - ((1 << 21) if im >= 1 << 20 else 0) << 12) + 2592
    found, count = set(), 0
    for i in range(ROWS):
        b = base + i * 40; name = s.cstr(s.q(b - 16)); low, high = (s.q(b) if s.read(b - 8, 1)[0] else None), (s.q(b + 16) if s.read(b + 8, 1)[0] else None)
        if low is not None and low not in FAMILIES or high is not None and high in FAMILIES: continue
        a = s.alloc(len(name) + 1); s.u.mem_write(a, name.encode() + b'\0'); s.u.mem_write(SCRATCH, bytes(64)); s.call(PARSE, SCRATCH, a); d = s.pipeline(s.read(SCRATCH, 24))
        if d is None: without += 1; continue
        if label(d) in first: found.add(label(d)); continue
        count += 1; text += lines(s, name, False, d)
    if found != set(first): sys.exit(f'{len(set(first) - found)} queued pipelines are not in the table')
    Path(out).write_text('\n'.join(text) + '\n')
    print(f'{len(first)} pipelines at the start, {count} later; {len(s.queued) - len(first)} generic ones at the start and {without} in all are never compiled; textures at the start: {sorted(set(f for f, _ in s.textures))}')


if __name__ == '__main__': main(sys.argv[1])
