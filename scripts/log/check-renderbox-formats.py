#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Which pixel formats does iPadOS 17.7.11's RenderBox (SwiftUI's renderer) pick, and does NativeMetal know them? (2026-12-31, PLAN-gpu-G9.md 20). PC only.
RenderBox's own code runs in an emulator: its count of supportsFamily: from Apple1 up, then its two format choices for every mode and flag. The answers come from the
shipped NativeMetal's rule (RenderBox alone hears NO at Apple3) and the formats from its list. The system cache is Apple's: read here, never copied or printed.
usage: PYTHON check-renderbox-formats.py [--nativemetal CLONE]      PYTHON: one with unicorn (as check-nativemetal-start.py)"""
import importlib.util, re, struct, sys, tempfile
from pathlib import Path
KIT = Path(__file__).resolve().parent; CLONE = Path.home() / 'unixnu/g9-0/NativeMetal'
if '--nativemetal' in sys.argv: CLONE = Path(sys.argv[sys.argv.index('--nativemetal') + 1])
sys.path.insert(0, str(KIT.parent)); import nativemetal_source as nm
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_UNMAPPED, UC_PROT_ALL
from unicorn.arm64_const import UC_ARM64_REG_LR, UC_ARM64_REG_SP, UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2, UC_ARM64_REG_X3, UC_ARM64_REG_X4, UC_ARM64_REG_X19, UC_ARM64_REG_X27, UC_ARM64_REG_PC
ARGS = [UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2, UC_ARM64_REG_X3, UC_ARM64_REG_X4]
LOOP, LOOP_END, STUB, FAMILY = 0x1e262ae1c, 0x1e262ae44, 0x1e270eca0, 0x119       # RenderBox 17.7.11: the count, the supportsFamily: call, where the count is kept
SURFACE, LAYER = 0x1e26282b0, 0x1e2656aac                                          # its two choices: (mode record, device, flags, out, out) and (mode, flag, device)
RAM, BACK, PG = 0x10000000, 0x20000000, 0x4000
def need(ok, what):
    if not ok: raise SystemExit(f'check-renderbox-formats: FAIL {what}')
s = importlib.util.spec_from_file_location('imports', KIT / 'check-nativemetal-imports.py'); imports = importlib.util.module_from_spec(s); s.loader.exec_module(imports); C = imports.Cache()
u = Uc(UC_ARCH_ARM64, UC_MODE_ARM); u.mem_map(RAM, 0x10000, UC_PROT_ALL); u.mem_map(BACK, PG, UC_PROT_ALL); asked = []; answer = lambda f: False
def fill(uc, kind, a, size, value, _):
    page = a & ~(PG - 1)
    try: m, o = C.at(page)
    except KeyError: return False
    uc.mem_map(page, PG, UC_PROT_ALL); uc.mem_write(page, m[o:o + PG]); return True
def stub(uc, a, size, _):
    f = uc.reg_read(UC_ARM64_REG_X2); asked.append(f); uc.reg_write(UC_ARM64_REG_X0, int(answer(f))); uc.reg_write(UC_ARM64_REG_PC, uc.reg_read(UC_ARM64_REG_LR))
u.hook_add(UC_HOOK_MEM_UNMAPPED, fill); u.hook_add(UC_HOOK_CODE, stub, begin=STUB, end=STUB)
DEVICE, RECORD, OUT = RAM + 0x1000, RAM + 0x3000, RAM + 0x3100
def count(rule):
    global answer; answer = rule; asked.clear(); u.mem_write(DEVICE, bytes(0x1000)); u.reg_write(UC_ARM64_REG_SP, RAM + 0xf000)
    u.reg_write(UC_ARM64_REG_X19, DEVICE); u.reg_write(UC_ARM64_REG_X27, DEVICE + FAMILY); u.emu_start(LOOP, LOOP_END, count=2000); return u.mem_read(DEVICE + FAMILY, 1)[0]
def call(entry, *args):
    u.reg_write(UC_ARM64_REG_SP, RAM + 0xf000); u.reg_write(UC_ARM64_REG_LR, BACK)
    for r, v in zip(ARGS, args): u.reg_write(r, v)
    u.emu_start(entry, BACK, count=2000); need(u.reg_read(UC_ARM64_REG_PC) == BACK, 'a choice did not come back'); return u.reg_read(UC_ARM64_REG_X0)
def chosen(device):
    got = set()
    for mode in range(16):
        for flags in range(32):
            u.mem_write(RECORD, struct.pack('<II', mode, flags)); got |= {call(SURFACE, RECORD, device, w, OUT, OUT + 8) for w in range(64)}
        got |= {call(LAYER, mode, f, device) for f in (0, 1)}
    return {x for x in got if x < 1 << 31}                                          # the others have the top bit set: RenderBox's own marks, no Metal format has it
with tempfile.TemporaryDirectory(prefix='renderbox-') as t:
    tree = nm.export(CLONE, Path(t) / 'nm'); mm = (tree / 'objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm').read_text(); rs = (tree / 'rust/native-metal-v2-ffi/src/lib.rs').read_text()
rule = re.search(r'case MTLGPUFamilyApple2:\s+return YES;\s+case MTLGPUFamilyApple3:\s+return !nm_v2_address_in_renderbox\(', mm)
need(rule and 'nm_v2_address_in_image_of_class("RBDevice", sText, returnAddress)' in mm, "NativeMetal's exception for RenderBox is not there")
body = rs[rs.index('fn nm_v2_map_mtl_pixel_format'):]; body = body[:body.index('\n}\n')]
known = {int(x) for l in body.splitlines() if '=>' in (c := l.split('//')[0]) for x in re.findall(r'\b\d+\b', c.split('=>')[0])}
need({80, 81, 115, 552, 553, 554, 555} <= known, 'the format list was not read')
two = count(lambda f: f <= 1002); need(two == 2 and asked == [1001, 1002, 1003], 'the count stops at the first NO'); small = chosen(DEVICE)
need(count(lambda f: f <= 1003) == 3 and asked == [1001, 1002, 1003, 1004], 'the count with Apple3'); big = chosen(DEVICE)
none = chosen(0)
need(small <= known, f'with the exception RenderBox still picks unknown formats: {sorted(small - known)}'); need(none <= known, f'without a GPU: {sorted(none - known)}')
need({542, 550} <= big and 542 not in known, 'without the exception 542 and 550 must come, or this test sees nothing'); need(not small & {542, 550, 551}, 'a two-plane format in spite of the exception')
print(f'PASS with the exception (Apple2): {sorted(small)}, all known'); print(f'PASS without a GPU (the widget process): {sorted(none)}, all known')
print(f'PASS control, without the exception (Apple3): also {sorted(big - small)}; unknown to NativeMetal: {sorted(big - known)}')
