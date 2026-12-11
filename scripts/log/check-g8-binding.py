#!/usr/bin/env python3
"""G8a binding report (PLAN-gpu-G8.md 3.4, report only: nothing is bound). Verifies that the uke port's two addresses,
_native_legacy_vsync_notify 0xfffffff005796720 and _native_legacy_set_refresh_properties 0xfffffff00579ebb8, are the original
IOMobileFramebufferLegacy functions in OUR kernelcache (f18b4df8), through the audited display candidate (0ca5f0ba: f18b4df8 relinked,
original instructions unmodified, per mobile-graphics-legacy-abi.json). Per function:
- the function boundary (the word before is a ret; the prologue sub sp / stp x29,x30; the length to its epilogue ret);
- the exact bytes (sha256 of the whole function, recorded below);
- the call graph (every direct bl target in order, recorded), and the direct callers in __PLK_TEXT_EXEC (and adrp/add pointers);
- the behaviour fingerprints: vsync = 4 arguments, the client list at +5592, 6 words to each client, "dropped VBL message";
  refresh = original vtable slot 301 (getRefreshAttributes), the 6 refresh keys, setProperty("IOMFBDisplayRefresh"), its own
  __PRETTY_FUNCTION__ "bool IOMobileFramebufferLegacy::setDisplayRefreshProperties()".
Read-only. Exit 0 = both match (G8c may bind them; G8c's builder must re-require these hashes). Any difference: exit 1, G8c skipped."""
import hashlib, json, os, struct, subprocess, sys
from pathlib import Path

TREE = Path(os.environ.get('AMETHYST_TREE', Path.home() / 'unixnu/UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree'))
CANDIDATE = TREE / 'build/xnu-prelink/native-owner-mobile-graphics-candidate.macho'
AUDIT = TREE / 'build/display-analysis/mobile-graphics-legacy-abi.json'
sys.path.insert(0, str(Path.home() / 'unixnu/UniXNU/kits/XnuPrelink'))
from native_prelink import macho, backed_offset  # noqa: E402

ORIGINAL = 'f18b4df865405f2a287b84977d7aca745e056d656d9fc9df1662970ce2969de7'
CANDIDATE_SHA = '0ca5f0ba2e48bab4132aaed1efcc9885466a3a6738db7b5776cf15ead8dbd469'
FUNCS = {
    'vsync_notify': {'va': 0xfffffff005796720, 'length': 404, 'sha256': '59f1a7b1dfc47530395b0827e306ffdf5fb2fc27587084f9a4d133dd9b09565f',
                     'callees': [0xfffffff0057a2ef0, 0xfffffff0057778c0, 0xfffffff005786540],
                     'callers': [0xfffffff00578b098]},
    'set_refresh_properties': {'va': 0xfffffff00579ebb8, 'length': 484, 'sha256': '00a13a4c8f2e6922046e179e60e95e669702c35618e1da9efdc0134d5407a2a2',
                               'callees': [0xfffffff0057a2884, 0xfffffff0057a2ef0, 0xfffffff0057a26f8] + [0xfffffff005798860] * 6, 'callers': []},
}
fails = []
def need(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok: fails.append(what)

audit = json.loads(AUDIT.read_text())
data = CANDIDATE.read_bytes()
need(audit['original_sha256'] == ORIGINAL, f'audit original = f18b4df8 ({audit["original_sha256"][:16]})')
need(audit['candidate_sha256'] == CANDIDATE_SHA == hashlib.sha256(data).hexdigest(), 'candidate = 0ca5f0ba (file and audit)')
need(audit['original_instructions_modified'] is False, 'audit: original instructions unmodified')
img = macho(data)
def read(va, n):
    at = backed_offset(img['segments'], va, n, len(data)); return data[at:at + n]
def word(va): return struct.unpack('<I', read(va, 4))[0]
def cstr(va): return read(va, 96).split(b'\0')[0].decode('ascii', 'replace')
seg = next(s for s in img['segments'] if s['name'] == '__PLK_TEXT_EXEC')
text, tbase = data[seg['fileoff']:seg['fileoff'] + seg['filesize']], seg['va']

def extent(va):
    # to the first ret after the function's epilogue "add sp, sp, #N" that matches the prologue's "sub sp, sp, #N"
    sub = word(va)
    if sub & 0xffc003ff != 0xd10003ff: return None
    add = 0x910003ff | (sub & 0x3ffc00)
    pc = va
    while pc < va + 0x4000:
        if word(pc) == add and word(pc + 4) == 0xd65f03c0: return pc + 8 - va
        pc += 4
    return None

def bl_targets(va, n):
    out = []
    for pc in range(va, va + n, 4):
        w = word(pc)
        if w & 0xfc000000 == 0x94000000:
            imm = w & 0x3ffffff; imm = imm - (1 << 26) if imm & (1 << 25) else imm
            out.append(pc + 4 * imm)
    return out

def adrp_add(va, n):
    refs, pc = [], va
    while pc < va + n:
        w = word(pc)
        if w & 0x9f000000 == 0x90000000:
            rd = w & 31; imm = ((w >> 29) & 3) | (((w >> 5) & 0x7ffff) << 2)
            if imm & (1 << 20): imm -= 1 << 21
            w2 = word(pc + 4)
            if w2 & 0xffc00000 == 0x91000000 and (w2 >> 5) & 31 == rd:
                refs.append(((pc & ~0xfff) + (imm << 12)) + ((w2 >> 10) & 0xfff))
        pc += 4
    return refs

callers = {f['va']: [] for f in FUNCS.values()}
pointers = {f['va']: 0 for f in FUNCS.values()}
for i in range(0, len(text) - 7, 4):
    w = struct.unpack_from('<I', text, i)[0]
    if w & 0x7c000000 == 0x14000000:
        imm = w & 0x3ffffff; imm = imm - (1 << 26) if imm & (1 << 25) else imm
        t = tbase + i + 4 * imm
        if t in callers: callers[t].append(tbase + i)
    elif w & 0x9f000000 == 0x90000000:
        rd = w & 31; imm = ((w >> 29) & 3) | (((w >> 5) & 0x7ffff) << 2)
        if imm & (1 << 20): imm -= 1 << 21
        w2 = struct.unpack_from('<I', text, i + 4)[0]
        if w2 & 0xffc00000 == 0x91000000 and (w2 >> 5) & 31 == rd:
            t = (((tbase + i) & ~0xfff) + (imm << 12)) + ((w2 >> 10) & 0xfff)
            if t in pointers: pointers[t] += 1

report = {}
for name, f in FUNCS.items():
    va = f['va']
    print(f'== {name} {va:#x}')
    need(word(va - 4) == 0xd65f03c0, 'the word before is a ret (function start)')
    need(word(va + 4) & 0xffc07fff == 0xa9007bfd, 'prologue stp x29, x30')
    n = extent(va)
    need(n is not None, f'epilogue found (length {n})')
    if n is None: continue
    body = read(va, n)
    sha = hashlib.sha256(body).hexdigest()
    calls = bl_targets(va, n)
    strings = [cstr(r) for r in adrp_add(va, n)]
    report[name] = {'va': hex(va), 'length': n, 'sha256': sha, 'callees': [hex(c) for c in calls],
                    'callers': [hex(c) for c in callers[va]], 'pointer_refs': pointers[va], 'strings': strings}
    if f['length'] is not None: need(n == f['length'], f'length = {f["length"]}')
    if f['sha256'] is not None: need(sha == f['sha256'], f'bytes sha256 = {f["sha256"][:16]}')
    if f['callees'] is not None: need(calls == f['callees'], 'callees = recorded list')
    need(callers[va] == f['callers'], f'direct callers = {[hex(c) for c in f["callers"]]} (got {[hex(c) for c in callers[va]]})')
    need(pointers[va] == 0, 'no adrp/add pointer to it')
    words = struct.unpack(f'<{n // 4}I', body)
    if name == 'vsync_notify':
        args = len({w & 31 for w in words[3:9] if w & 0xffe00c00 == 0xf8000000 and (w >> 5) & 31 == 29 and w & 31 < 4})
        need(args == 4, f'4 arguments spilled (x0..x3): {args}')
        need(0xf94aed08 in words, 'ldr x8, [x8, #5592] (the selector-72 client list)')
        need(0x528000c3 in words, 'mov w3, #6 (6 words to each client)')
        need('dropped VBL message\n' in strings, 'string "dropped VBL message"')
        caller = callers[va][0] if callers[va] else 0
        need(caller and word(caller - 0x2c) & 0xffc003ff == 0xd10003ff and word(caller + 4) == 0xa9427bfd,
             'the one caller is a 4-argument forwarder (prologue at caller-0x2c)')
    else:
        need(0xf944b508 in words, 'ldr x8, [x8, #2408] = original vtable slot 301 (getRefreshAttributes)')
        need(0xf9406508 in words, 'ldr x8, [x8, #200] = setProperty (slot 25)')
        keys = ['displayMinRefreshInterval', 'displayMinRefreshIntervalMachTime', 'displayMaxRefreshInterval',
                'displayMaxRefreshIntervalMachTime', 'displayRefreshStep', 'displayRefreshStepMachTime', 'IOMFBDisplayRefresh']
        need(all(k in strings for k in keys), 'the 6 refresh keys + IOMFBDisplayRefresh')
        need('bool IOMobileFramebufferLegacy::setDisplayRefreshProperties()' in strings, 'its __PRETTY_FUNCTION__ names it')
    print(json.dumps(report[name]))
if fails:
    print(f'FAIL check-g8-binding: {len(fails)} differences: G8c is skipped (stay at 60 Hz)'); sys.exit(1)
print('PASS check-g8-binding (report only, nothing bound): vsync_notify 0xfffffff005796720 and set_refresh_properties 0xfffffff00579ebb8 '
      'are the original IOMobileFramebufferLegacy functions in f18b4df8 (boundaries, bytes, callees, callers, fingerprints)')
