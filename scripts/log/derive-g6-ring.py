#!/usr/bin/env python3
"""Rebuild G6b's and G6c's 2D-engine ring words from the pinned Mesa register database and compare them with their headers; also check that none of the
registers the ring writes lies in a range hw_init's CP protect table guards. All fatal.

Sources: ~/unixnu/PLAN-support-g6 (Mesa main 95fc55fc8eb5, fetched 2026-11-27; hashes below). The packet order and values follow tu_clear_blit.cc
(r2d_setup_common, r2d_coords, r2d_dst_buffer, r2d_run) and tu_cmd_buffer.cc (emit_rb_ccu_cntl, tu_init_hw_rp). The A810 CCU offsets are
fd6_calc_gmem_cache_offsets applied by hand below, with the device values of freedreno_devices.py."""
import hashlib, re, sys
import xml.etree.ElementTree as ET
from pathlib import Path

KIT = Path(__file__).resolve().parent
SRC = Path.home() / 'unixnu/PLAN-support-g6'
PINS = {'a6xx.xml': 'b24f28a603466b57', 'a6xx_enums.xml': 'a74d05a36e508263', 'adreno_common.xml': '90441aae6cfeb4a9', 'adreno_pm4.xml': '184db07df0e451a0',
        'tu_clear_blit.cc': '894775b62751ddb8', 'tu_cmd_buffer.cc': '24d8612bfb61a0d6', 'freedreno_devices.py': '21e0c7eac011203c', 'fd6_gmem_cache.h': '6d65ee2c4e63504d'}
for name, pin in PINS.items():
    if not hashlib.sha256((SRC / name).read_bytes()).hexdigest().startswith(pin):
        raise SystemExit(f'derive-g6-ring: {name} is not the pinned file')

roots = [ET.parse(SRC / n).getroot() for n in ('a6xx.xml', 'a6xx_enums.xml', 'adreno_common.xml', 'adreno_pm4.xml')]
local = lambda e: e.tag.split('}')[-1]
everything = [e for r in roots for e in r.iter()]
parents = {c: p for r in roots for p in r.iter() for c in p}


def for_a8xx(variants):
    return variants is None or variants in ('A8XX-', 'A8XX', 'A7XX-', 'A6XX-')


def reg(name):
    found = [e for e in everything if local(e) in ('reg32', 'reg64') and e.get('name') == name and for_a8xx(e.get('variants')) and local(parents[e]) != 'stripe']
    if len(found) != 1:
        raise SystemExit(f'derive-g6-ring: {name}: {len(found)} definitions for A8XX')
    return found[0]


def offset(name):
    return int(reg(name).get('offset'), 16)


def value(name, enum=None):
    found = {int(v.get('value'), 0) for e in everything if local(e) == 'enum' and (enum is None or e.get('name') == enum)
             for v in e if local(v) == 'value' and v.get('name') == name}
    if len(found) != 1:
        raise SystemExit(f'derive-g6-ring: value {name}: {sorted(found)}')
    return found.pop()


def field(container, name, v):
    nodes = [e for e in container if local(e) == 'bitfield' and e.get('name') == name]
    if len(nodes) != 1:
        raise SystemExit(f'derive-g6-ring: field {name}: {len(nodes)}')
    f = nodes[0]
    low = int(f.get('pos') or f.get('low'))
    high = int(f.get('pos') or f.get('high'))
    v >>= int(f.get('shr', 0))
    if v >= 1 << (high - low + 1):
        raise SystemExit(f'derive-g6-ring: field {name}: {v:#x} does not fit')
    return v << low


def bitset(name):
    found = [e for e in everything if local(e) == 'bitset' and e.get('name') == name]
    if len(found) != 1:
        raise SystemExit(f'derive-g6-ring: bitset {name}: {len(found)}')
    return found[0]


def fields(container, **kw):
    out = 0
    for k, v in kw.items():
        out |= field(container, k, v)
    return out


def parity(v):
    return (bin(v).count('1') + 1) & 1


written = []


def pkt4(register, *data):
    written.extend(range(register, register + len(data)))
    return [0x40000000 | len(data) | parity(len(data)) << 7 | register << 8 | parity(register) << 27, *data]


def pkt7(opcode, *data):
    op = value(opcode)
    return [0x70000000 | len(data) | parity(len(data)) << 15 | op << 16 | parity(op) << 23, *data]


# CCU offsets for sysmem rendering: A810 = a8xx_gen1 + a8xx_vpc_cache_sm, GMEM 576 KiB, one CCU; carved from the top of GMEM.
GMEM, VPC_BV_POS, VPC_ATTR, VPC_POS, COLOR, DEPTH = 576 * 1024, 20 * 1024, 32 * 1024, 12 * 1024, 128 * 1024, 256 * 1024
color_offset = GMEM - VPC_BV_POS - VPC_ATTR - VPC_POS - COLOR
depth_offset = color_offset - DEPTH
devices = (SRC / 'freedreno_devices.py').read_text()
for text in ('sysmem_per_ccu_color_cache_size = 128 * 1024', 'sysmem_per_ccu_depth_cache_size = 256 * 1024', 'sysmem_vpc_attr_buf_size = 32 * 1024',
             'sysmem_vpc_pos_buf_size = 12 * 1024', 'sysmem_vpc_bv_pos_buf_size = 20 * 1024', 'gmem_size = 576 * 1024'):
    if text not in devices:
        raise SystemExit(f'derive-g6-ring: device value missing: {text}')

full = value('CCU_CACHE_SIZE_FULL', 'a6xx_ccu_cache_size')
ccu = fields(reg('RB_CCU_CACHE_CNTL'), COLOR_OFFSET=color_offset, COLOR_CACHE_SIZE=full, DEPTH_OFFSET=depth_offset, DEPTH_CACHE_SIZE=full)
rgba8 = value('FMT6_8_8_8_8_UNORM', 'a6xx_format')
blt = fields(bitset('a6xx_a2d_blt_cntl'), SOLID_COLOR=1, COLOR_FORMAT=rgba8, MASK=0xf, IFMT=value('R2D_UNORM8', 'adreno_2d_ifmt'),
             ROTATE=value('ROTATE_0', 'a6xx_rotation'))
tpl1 = fields(bitset('a7xx_tpl1_a2d_blt_cntl'), TYPE=value('A6XX_TEX_2D', 'a6xx_tex_type'))
output = fields(bitset('a6xx_sp_a2d_output_info'), IFMT_TYPE=value('OUTPUT_IFMT_2D_FLOAT'), COLOR_FORMAT=rgba8, MASK=0xf)
info = fields(bitset('a6xx_a2d_dest_buffer_info'), COLOR_FORMAT=rgba8, TILE_MODE=value('TILE6_LINEAR'), COLOR_SWAP=value('WZYX', 'a3xx_color_swap'))
xy = lambda x, y: fields(bitset('a6xx_reg_xy'), X=x, Y=y)
events = [value(n, 'vgt_event_type') for n in ('CCU_INVALIDATE_COLOR', 'CACHE_INVALIDATE7', 'CCU_CLEAN_COLOR')]
TARGET, PITCH, FIRST, LAST = 0x400000, 256 * 4, 64, 191
pitch_field = reg('RB_A2D_DEST_BUFFER_PITCH')
if pitch_field.get('shr') != '6' or PITCH % 64:
    raise SystemExit('derive-g6-ring: pitch unit')

w = pkt7('CP_THREAD_CONTROL', value('CP_SET_THREAD_BR', 'cp_thread'))
w += pkt7('CP_EVENT_WRITE7', events[0]) + pkt7('CP_EVENT_WRITE7', events[1]) + pkt7('CP_WAIT_FOR_IDLE')
w += pkt4(offset('RB_CCU_CACHE_CNTL'), ccu) + pkt4(offset('RB_A2D_DEST_BUFFER_ARRAY_PITCH'), 0)
w += pkt7('CP_SET_MARKER', value('RM6_BLIT2DSCALE', 'a6xx_marker'))
w += pkt4(offset('RB_A2D_PIXEL_CNTL'), value('PIXEL_OP_DISABLED'))
w += pkt4(offset('RB_A2D_BLT_CNTL'), blt) + pkt4(offset('GRAS_A2D_BLT_CNTL'), blt)
w += pkt4(offset('TPL1_A2D_BLT_CNTL'), tpl1) + pkt4(0xa9bf, output)   # two definitions by generation; checked below
w += pkt4(offset('RB_A2D_CLEAR_COLOR_DW0'), 0x40, 0x80, 0xc0, 0xff)
w += pkt4(offset('RB_A2D_DEST_BUFFER_INFO'), info, TARGET & 0xffffffff, TARGET >> 32, PITCH >> 6)
w += pkt4(offset('GRAS_A2D_DEST_TL'), xy(FIRST, FIRST), xy(LAST, LAST))
w += pkt7('CP_BLIT', value('BLIT_OP_SCALE'))
w += pkt7('CP_EVENT_WRITE7', events[2]) + pkt7('CP_WAIT_FOR_IDLE')

# SP_A2D_OUTPUT_INFO has two definitions by generation; the one for A7XX and later must be the offset used above.
sp = {e.get('variants'): int(e.get('offset'), 16) for e in everything if local(e) == 'reg32' and e.get('name') == 'SP_A2D_OUTPUT_INFO'}
if sp.get('A7XX-') != 0xa9bf:
    raise SystemExit(f'derive-g6-ring: SP_A2D_OUTPUT_INFO offsets {sp}')

header = (KIT / 'AmethystGpuG6b.h').read_text()
body = header[header.index('ag6b_words[AG6B_WORDS] = {'):header.index('static const uint32_t ag6b_fence')]
compiled = [int(x, 16) for x in re.findall(r'0x([0-9a-f]{8})u', body)]
if compiled != w:
    n = next((i for i, (a, b) in enumerate(zip(compiled, w)) if a != b), min(len(compiled), len(w)))
    raise SystemExit(f'derive-g6-ring: AmethystGpuG6b.h differs at word {n}: {len(compiled)} words compiled, {len(w)} derived; '
                     f'{compiled[n] if n < len(compiled) else None} != {w[n] if n < len(w) else None}')

# ---- G6c: the same setup, then four rectangles straight into the console rows, each as four blits of every fourth row ----
setup = pkt7('CP_THREAD_CONTROL', value('CP_SET_THREAD_BR', 'cp_thread'))
setup += pkt7('CP_EVENT_WRITE7', events[0]) + pkt7('CP_EVENT_WRITE7', events[1]) + pkt7('CP_WAIT_FOR_IDLE')
setup += pkt4(offset('RB_CCU_CACHE_CNTL'), ccu) + pkt4(offset('RB_A2D_DEST_BUFFER_ARRAY_PITCH'), 0)
setup += pkt7('CP_SET_MARKER', value('RM6_BLIT2DSCALE', 'a6xx_marker'))
setup += pkt4(offset('RB_A2D_PIXEL_CNTL'), value('PIXEL_OP_DISABLED'))
setup += pkt4(offset('RB_A2D_BLT_CNTL'), blt) + pkt4(offset('GRAS_A2D_BLT_CNTL'), blt)
setup += pkt4(offset('TPL1_A2D_BLT_CNTL'), tpl1) + pkt4(0xa9bf, output)
ROW, FIRST_ROW, LAST_ROW, WIDTH, IOVA = 4880, 856, 1879, 1220, 0x800000
MAP = (FIRST_ROW * ROW) & ~0xfff
MAP_END = (LAST_ROW * ROW + WIDTH * 4 + 0xfff) & ~0xfff
rects = [((255, 255, 255, 255), 98, 856, 1024, 1024), ((0, 0, 255, 255), 162, 1240, 256, 256), ((0, 255, 0, 255), 482, 1240, 256, 256),
         ((255, 0, 0, 255), 802, 1240, 256, 256)]
c = list(setup)
blits = 0
for colour, x, y, wide, high in rects:
    if y % 4 or high % 4 or y < FIRST_ROW or y + high - 1 > LAST_ROW or x + wide > WIDTH:
        raise SystemExit('derive-g6-ring: rectangle geometry')
    c += pkt4(offset('RB_A2D_CLEAR_COLOR_DW0'), *colour)
    for k in range(4):
        address = IOVA + (y + k) * ROW - MAP
        base, shift = address & ~63, (address & 63) // 4
        c += pkt4(offset('RB_A2D_DEST_BUFFER_INFO'), info, base & 0xffffffff, base >> 32, (4 * ROW) >> 6)
        c += pkt4(offset('GRAS_A2D_DEST_TL'), xy(x + shift, 0), xy(x + shift + wide - 1, high // 4 - 1))
        c += pkt7('CP_BLIT', value('BLIT_OP_SCALE'))
        blits += 1
        # every byte the blit writes lies inside the mapped span
        first = base + (x + shift) * 4
        last = base + (high // 4 - 1) * 4 * ROW + (x + shift + wide) * 4
        if (4 * ROW) % 64 or not (IOVA <= first and last <= IOVA + (MAP_END - MAP)):
            raise SystemExit('derive-g6-ring: a blit leaves the mapping')
c += pkt7('CP_EVENT_WRITE7', events[2]) + pkt7('CP_WAIT_FOR_IDLE')
header_c = (KIT / 'AmethystGpuG6c.h').read_text()
body_c = header_c[header_c.index('ag6c_words[] = {'):header_c.index('static const uint32_t ag6c_fence')]
compiled_c = [int(x, 16) for x in re.findall(r'0x([0-9a-f]{8})u', body_c)]
if compiled_c != c:
    raise SystemExit(f'derive-g6-ring: AmethystGpuG6c.h differs ({len(compiled_c)} compiled, {len(c)} derived)')
for name, v in (('AG6C_MAP_OFFSET', MAP), ('AG6C_MAP_BYTES', MAP_END - MAP)):
    if f'#define {name} 0x{v:x}u' not in header_c:
        raise SystemExit(f'derive-g6-ring: {name} is not {v:#x}')

# CP protect: every range hw_init programmed (base bits 0-17, length bits 18-30), taken inclusive.
hw = (KIT.parents[1] / 'drivers/Adreno740/NativeAdrenoA810HwInit.h').read_text()
table = hw[hw.index('NativeAdrenoA810Protect[][2]={'):]
table = table[:table.index('};')]
ranges = [(v & 0x3ffff, (v & 0x3ffff) + ((v >> 18) & 0x1fff)) for v in (int(x, 16) for x in re.findall(r'\{\s*\d+,(0x[0-9a-f]{8})\}', table))]
if len(ranges) != 47:
    raise SystemExit(f'derive-g6-ring: protect table: {len(ranges)} entries')
hit = [(r, a, b) for r in written for a, b in ranges if a <= r <= b]
if hit:
    raise SystemExit('derive-g6-ring: registers in a protected range: ' + ', '.join(f'{r:#x} in {a:#x}-{b:#x}' for r, a, b in hit))
print(f'PASS derive-g6-ring: {len(w)} words equal AmethystGpuG6b.h, {len(c)} equal AmethystGpuG6c.h ({blits} blits inside the mapping); {len(written)} register writes, none in the {len(ranges)} CP protect ranges '
      f'(CCU colour at {color_offset:#x}, depth at {depth_offset:#x})')
