#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Does iPadOS 17.7.11 have everything a plugin binary asks for? Compares the CI's text report (imports.txt = nm -mu, libraries.txt = otool -L) with the
exports of the system cache on this PC. The cache and any list made from it are Apple's: they stay on this PC and out of git; only our own names are printed.

  check-nativemetal-imports.py REPORT_DIR | --macho FILE     (needs ~/unixnu/ipsw-dl/cache; --macho reads a binary with llvm-nm and llvm-otool)

A name must be exported by the library it is bound to, or by one that library re-exports. Missing = FAIL, except a weak one: that is null at run time and
only listed (its call must be behind a check). newer-than-17.txt, the compiler's list of calls without a check, is sorted too: each name must be in LATE
below, and what LATE calls missing must really be missing, or somebody could ask for it."""
import mmap, multiprocessing, re, struct, subprocess, sys
from pathlib import Path

CACHE = Path.home() / 'unixnu/ipsw-dl/cache/System/Library/Caches/com.apple.dyld'


def uleb(b, p):
    r = s = 0
    while True:
        c = b[p]; p += 1; r |= (c & 127) << s; s += 7
        if c < 128: return r, p


class Cache:
    def __init__(self, folder=CACHE):
        self.maps, main = [], None
        for f in sorted(folder.glob('dyld_shared_cache_arm64*')):
            if f.name.endswith('.symbols') or ':' in f.name: continue
            with f.open('rb') as h: m = mmap.mmap(h.fileno(), 0, prot=mmap.PROT_READ)
            if m[:4] != b'dyld': continue
            if f.name == 'dyld_shared_cache_arm64': main = m
            at, n = struct.unpack_from('<II', m, 0x10)
            for i in range(n):
                a, s, o = struct.unpack_from('<QQQ', m, at + i * 32); self.maps.append((a, s, m, o))
        if main is None: sys.exit(f'{folder}: no iPadOS 17.7.11 cache')
        at, n = struct.unpack_from('<II', main, 0x1c0); self.images = {}
        for i in range(n):
            addr, _, _, po, _ = struct.unpack_from('<QQQII', main, at + i * 32); self.images[main[po:main.find(b'\0', po)].decode()] = addr
        self.known = {}

    def at(self, a):
        for va, s, m, o in self.maps:
            if va <= a < va + s: return m, o + a - va
        raise KeyError(hex(a))

    def image(self, path):
        """(names it exports, libraries it re-exports); None when the system has no such library."""
        if path not in self.images: return None
        if path in self.known: return self.known[path]
        b, off = self.at(self.images[path]); p, trie, link, again = off + 32, None, None, []
        for _ in range(struct.unpack_from('<I', b, off + 16)[0]):
            c, sz = struct.unpack_from('<II', b, p)
            if c == 0x80000033: trie = struct.unpack_from('<II', b, p + 8)
            elif c in (0x22, 0x80000022): trie = struct.unpack_from('<II', b, p + 40)
            elif c == 0x19 and b[p + 8:p + 24].rstrip(b'\0') == b'__LINKEDIT': link = struct.unpack_from('<QQQQ', b, p + 24)
            elif c == 0x8000001f: n = p + struct.unpack_from('<I', b, p + 8)[0]; again.append(b[n:b.find(b'\0', n)].decode())
            p += sz
        names = set()
        if trie and trie[1] and link:
            lb, lo = self.at(link[0] + trie[0] - link[2]); t, todo = lb[lo:lo + trie[1]], [(0, b'')]
            while todo:
                o, pre = todo.pop(); size, q = uleb(t, o)
                if size: names.add(pre.decode())
                q += size; k = t[q]; q += 1
                for _ in range(k):
                    e = t.find(b'\0', q); child, after = uleb(t, e + 1); todo.append((child, pre + t[q:e])); q = after
        self.known[path] = names, again
        return self.known[path]

    def has(self, path, name, seen=None):
        seen = seen if seen is not None else set()
        if path in seen or not self.image(path): return False
        seen.add(path); names, again = self.image(path)
        return name in names or any(self.has(x, name, seen) for x in again)


# Read one by one 2026-12-31 (run 52897883940). here: iPadOS 17.7.11 has it. asked: the selectors through which the system would come to this code; as long
# as no library of 17.7.11 has them, nobody can. A name that is not here is new: read the code first.
SETS = ('addResidencySet:', 'addResidencySets:count:', 'removeResidencySet:', 'removeResidencySets:count:', 'useResidencySet:', 'useResidencySets:count:', 'newResidencySetWithDescriptor:error:')
LATE = {'allocatedSize': 'here', 'reflection': 'here', **{n: SETS for n in ('MTLAllocation', 'MTLResidencySet', 'MTLResidencySetDescriptor', *SETS)},
        'MTLBufferSparseTier': ('sparseBufferTier',), 'MTLBufferSparseTierNone': ('sparseBufferTier',), 'MTLTextureSparseTier': ('sparseTextureTier',), 'MTLTextureSparseTierNone': ('sparseTextureTier',),
        'MTLShaderValidation': ('shaderValidation',), 'MTLShaderValidationDefault': ('shaderValidation',), 'setDepthStencilState:atIndex:': ('setDepthStencilState:atIndex:', 'setDepthStencilStates:withRange:')}


def in_cache(name):
    want = b'\0' + name.encode() + b'\0'
    return name, any(m.find(want, o, o + s) >= 0 for _, s, m, o in SHARED.maps)


def late(text, cache):
    """(exists, missing and nobody can ask, open)"""
    global SHARED
    names = re.findall(r"^line \d+: '([^']+)' is only available", text, re.M); SHARED = cache
    look = sorted({s for n in names if n in LATE for s in ((n,) if LATE[n] == 'here' else LATE[n])})
    with multiprocessing.get_context('fork').Pool(6) as pool: found = dict(pool.map(in_cache, look, 1))
    here = [n for n in names if LATE.get(n) == 'here' and found[n]]
    never = [n for n in names if n in LATE and LATE[n] != 'here' and not any(found[s] for s in LATE[n])]
    if len(names) != len([l for l in text.splitlines() if l.strip()]): sys.exit('newer-than-17.txt: a line that is not understood')
    return here, never, sorted(set(names) - set(here) - set(never))


def short(path):
    """nm -m's name of a library: IOKit, libSystem, libc++, libz, libobjc."""
    return Path(path).name.split('.')[0]


def check(imports, libraries, cache):
    libs = [l.split(' (')[0].strip() for l in libraries.splitlines() if l.strip().startswith('/')]
    bad, weak, good, by = [], [], 0, {short(l): l for l in libs}
    bad += [f'library {l}' for l in libs if cache.image(l) is None]
    for line in imports.splitlines():
        m = re.match(r'\s*\(undefined\)\s+(weak )?(?:private )?external (\S+) \((?:from (\S+)|(dynamically looked up))\)', line)
        if not m:
            if line.strip(): bad.append(f'line not understood: {line.strip()[:120]}')
            continue
        name, lib = m[2], m[3]
        if m[4]: ok = any(cache.has(l, name) for l in libs)
        elif lib not in by: bad.append(f'{name}: from {lib}, which is not in the list of libraries'); continue
        else: ok = cache.has(by[lib], name)
        if ok: good += 1
        elif m[1]: weak.append(name)
        else: bad.append(f'{name} (from {lib or "lookup at load"})')
    if not good: bad.append('no import was found at all')
    return good, weak, bad


def report(imports, libraries, cache=None):
    good, weak, bad = check(imports, libraries, cache or Cache())
    if weak: print(f'only in a newer system, null here ({len(weak)}):', *weak, sep='\n  ')
    if bad: print(f'MISSING in iPadOS 17.7.11 ({len(bad)}):', *bad, sep='\n  ')
    print(f'{"FAIL" if bad else "PASS"} imports: {good} found, {len(weak)} weak ones missing, {len(bad)} missing')
    return not bad


def macho(path):
    return (subprocess.run(['llvm-nm', '-mu', str(path)], check=True, capture_output=True, text=True).stdout,
            '\n'.join(subprocess.run(['llvm-otool', '-L', str(path)], check=True, capture_output=True, text=True).stdout.splitlines()[1:]))


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--macho': pair = macho(sys.argv[2])
    elif len(sys.argv) == 2: pair = tuple((Path(sys.argv[1]) / n).read_text() for n in ('imports.txt', 'libraries.txt'))
    else: sys.exit(__doc__)
    cache = Cache(); ok = report(*pair, cache); more = Path(sys.argv[1]) / 'newer-than-17.txt'
    if len(sys.argv) == 2 and more.exists():
        here, never, open_ = late(more.read_text(), cache)
        print(f'{"FAIL" if open_ else "PASS"} newer than 17.0 without a check: {len(here)} exist, {len(never)} missing and nobody can ask for them, {len(open_)} open', *open_); ok = ok and not open_
    sys.exit(0 if ok else 1)
