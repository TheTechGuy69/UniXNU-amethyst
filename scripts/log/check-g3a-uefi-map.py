#!/usr/bin/env python3
"""G3a host check: the GMU_Pool reservation in the amethyst UEFI, proven from the two FD files and the source (read-only).

  check-g3a-uefi-map.py BASE.fd NEW.fd MemoryMapLib.c.new [--pool-base 0xE6440000 --pool-bytes 0x2000000]

What it checks (all must hold, exit 1 otherwise):
  1. FD == source: the uncompressed memory-map table of the NEW FD (PrePi/Sec copy, 72-byte records) equals the entries of the source file.
  2. BASE -> NEW differs by exactly one added record (GMU_Pool) and one changed record (DXE_Heap1 start moves to the pool's end, same end).
  3. GMU_Pool's fields equal TZApps_Reserved's (an existing, hardware-proven MEM_RES/Reserv entry); the table stays sorted and overlap-free
     (MemoryInitPei.c ValidateMemoryMap), and the new range abuts Display_Reserved's end and DXE_Heap1's new start.
  4. MemoryInitPei.c AddHob emulation: GMU_Pool gets a resource-descriptor HOB of type MEMORY_RESERVED and NO memory-allocation HOB (that is
     built only for SYSTEM_MEMORY or RuntimeServicesData), so it is never conventional memory.
  5. Conventional runs (what DarwinBoot's AllocateWindow and every UEFI allocator can use): in BASE the pool lies inside one run, in NEW no
     conventional run overlaps it, and the high-DRAM run DarwinBoot's window comes from (first run >= dram_size) is the same in both.
  6. XNU's memory (the ADT memory node 0x8_0000_0000 + 0x1_FFE0_0000) does not contain the pool in either FD.
"""
import re, struct, sys
from pathlib import Path

REC = 72
SYSTEM_MEMORY, MEMORY_RESERVED, ADD_MEM = 0, 5, 1
CONV, RUNTIME_DATA, RESERVED = 7, 6, 0
SYSTEM_MEMORY_BASE = 0x80000000                    # amethyst.dsc PcdSystemMemoryBase
DRAM_SIZE = 0x1FFE00000                            # board.toml [payload] dram_size
ADT_MEMORY = (0x800000000, 0x800000000 + 0x1FFE00000)   # dts/amethyst.dts memory@800000000


def fail(msg):
    print('FAIL:', msg)
    sys.exit(1)


def records(fd):
    """The uncompressed table: records are name[32], address, length, hob option, resource type, resource attribute, memory type, arm attributes."""
    anchor = fd.find(b'Display_Reserved\x00')
    while anchor >= 0:
        def printable(o):
            name = fd[o:o + 32].split(b'\0')[0]
            return o >= 0 and len(name) > 0 and all(32 <= c < 127 for c in name)
        start = anchor
        while printable(start - REC):
            start -= REC
        out, o = [], start
        while printable(o) and o + REC <= len(fd):
            name = fd[o:o + 32].split(b'\0')[0].decode()
            address, length = struct.unpack_from('<QQ', fd, o + 32)
            hob, rtype, rattr, mtype = struct.unpack_from('<IIII', fd, o + 48)
            arm = struct.unpack_from('<Q', fd, o + 64)[0]
            out.append(dict(name=name, address=address, length=length, hob=hob, rtype=rtype, rattr=rattr, mtype=mtype, arm=arm))
            o += REC
        if len(out) > 30:   # the real table (the other 'Display_Reserved' string is not inside a 72-byte-record array)
            return out
        anchor = fd.find(b'Display_Reserved\x00', anchor + 1)
    fail('no memory-map table found in the FD')


def source_entries(path):
    rows = []
    for line in Path(path).read_text().splitlines():
        m = re.match(r'\s*\{"([^"]+)",\s*(0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+),', line)
        if m:
            rows.append((m.group(1), int(m.group(2), 16), int(m.group(3), 16)))
    return rows


def conventional_runs(table):
    runs = []
    for r in sorted((r for r in table if r['rtype'] == SYSTEM_MEMORY and r['mtype'] == CONV), key=lambda r: r['address']):
        if runs and runs[-1][1] == r['address']:
            runs[-1][1] = r['address'] + r['length']
        else:
            runs.append([r['address'], r['address'] + r['length']])
    return runs


def validate(table):
    """MemoryInitPei.c ValidateMemoryMap: the table is sorted by address (PerformQuickSort), then consecutive entries at or above
    PcdSystemMemoryBase must not overlap."""
    bad = []
    table = sorted(table, key=lambda r: r['address'])
    for cur, nxt in zip(table, table[1:]):
        if cur['address'] >= SYSTEM_MEMORY_BASE and cur['address'] + cur['length'] > nxt['address']:
            bad.append((cur['name'], nxt['name']))
    return bad


def hobs(r):
    """MemoryInitPei.c AddHob."""
    resource = r['hob'] == ADD_MEM          # AddMem (AddDev and HobOnlyNoCacheSetting also build one; not used by these records)
    alloc = r['rtype'] == SYSTEM_MEMORY or r['mtype'] == RUNTIME_DATA
    return resource, alloc


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    base_fd, new_fd, source = (Path(args[0]).read_bytes(), Path(args[1]).read_bytes(), args[2])
    pool_base, pool_bytes = 0xE6440000, 0x2000000
    for i, a in enumerate(sys.argv):
        if a == '--pool-base':
            pool_base = int(sys.argv[i + 1], 0)
        if a == '--pool-bytes':
            pool_bytes = int(sys.argv[i + 1], 0)
    pool_end = pool_base + pool_bytes
    base, new = records(base_fd), records(new_fd)
    print(f'records: base {len(base)}, new {len(new)}')

    # 1. FD == source
    src = source_entries(source)
    if [(r['name'], r['address'], r['length']) for r in new] != src:
        fail('the NEW FD table differs from the source entries')
    print(f'PASS 1: the NEW FD table equals the {len(src)} source entries (name, address, length)')

    # 2. exactly one added, one changed
    bn, nn = {r['name']: r for r in base}, {r['name']: r for r in new}
    added = sorted(set(nn) - set(bn))
    removed = sorted(set(bn) - set(nn))
    changed = sorted(n for n in bn if n in nn and bn[n] != nn[n])
    if added != ['GMU_Pool'] or removed or changed != ['DXE_Heap1']:
        fail(f'unexpected table changes: added {added} removed {removed} changed {changed}')
    old, nh = bn['DXE_Heap1'], nn['DXE_Heap1']
    if old['address'] + old['length'] != nh['address'] + nh['length'] or nh['address'] != pool_end:
        fail('DXE_Heap1 did not just lose the pool range from its start')
    if {k: v for k, v in old.items() if k not in ('address', 'length')} != {k: v for k, v in nh.items() if k not in ('address', 'length')}:
        fail('DXE_Heap1 attributes changed')
    gp = nn['GMU_Pool']
    if (gp['address'], gp['length']) != (pool_base, pool_bytes):
        fail('GMU_Pool is not the requested range')
    print(f"PASS 2: only GMU_Pool added ({gp['address']:#x}+{gp['length']:#x}); only DXE_Heap1 changed ({old['address']:#x}+{old['length']:#x} -> "
          f"{nh['address']:#x}+{nh['length']:#x}, same end, same attributes); all {len(base) - 1} other records identical")

    # 3. fields, ordering, adjacency
    ref = nn['TZApps_Reserved']
    keys = ('hob', 'rtype', 'rattr', 'mtype', 'arm')
    if [gp[k] for k in keys] != [ref[k] for k in keys] or gp['rtype'] != MEMORY_RESERVED or gp['mtype'] != RESERVED:
        fail('GMU_Pool fields differ from TZApps_Reserved')
    if validate(new):
        fail(f'overlap: {validate(new)}')
    if nn['Display_Reserved']['address'] + nn['Display_Reserved']['length'] != pool_base:
        fail('GMU_Pool does not abut Display_Reserved')
    order = [r['name'] for r in sorted(new, key=lambda r: r['address'])]
    if order.index('Display_Reserved') + 1 != order.index('GMU_Pool') or order.index('GMU_Pool') + 1 != order.index('DXE_Heap1'):
        fail('address order is not Display_Reserved, GMU_Pool, DXE_Heap1')
    print(f"PASS 3: GMU_Pool fields (hob {gp['hob']}, resource {gp['rtype']}=MEMORY_RESERVED, attr {gp['rattr']:#x}, memory type {gp['mtype']}=Reserved, "
          f"arm {gp['arm']:#x}) equal TZApps_Reserved's; sorted by address with no overlap (ValidateMemoryMap emulated, incl. its sort), abuts Display_Reserved and the new DXE_Heap1")

    # 4. HOBs
    res, alloc = hobs(gp)
    if not res or alloc:
        fail('GMU_Pool would get an allocation HOB or no resource HOB')
    print('PASS 4: AddHob builds a MEMORY_RESERVED resource HOB for GMU_Pool and no memory-allocation HOB (those are for SYSTEM_MEMORY / RuntimeServicesData only)')

    # 5. conventional runs and the DarwinBoot window run
    rb, rn = conventional_runs(base), conventional_runs(new)
    inside = [r for r in rb if r[0] <= pool_base and pool_end <= r[1]]
    overlap_new = [r for r in rn if r[0] < pool_end and pool_base < r[1]]
    if len(inside) != 1:
        fail('BASE: the pool is not inside one conventional run (the hazard this stage removes)')
    if overlap_new:
        fail(f'NEW: conventional run overlaps the pool: {overlap_new}')
    def window_run(runs):
        for r in sorted(runs):
            if r[1] - r[0] >= DRAM_SIZE:
                return tuple(r)
        return None
    if window_run(rb) != window_run(rn):
        fail('the window run changed')
    print(f'PASS 5: BASE had the pool inside conventional run {inside[0][0]:#x}-{inside[0][1]:#x}; in NEW no conventional run overlaps it '
          f'(runs: {[(hex(a), hex(b)) for a, b in rn]}); the window run for dram_size {DRAM_SIZE:#x} is {window_run(rn)} in both '
          f'({"none in this table: the window comes from the high DDR HOBs added at runtime" if window_run(rn) is None else "unchanged"})')

    # 6. XNU's memory
    for name, tbl in (('BASE', base), ('NEW', new)):
        if not (pool_end <= ADT_MEMORY[0] or pool_base >= ADT_MEMORY[1]):
            fail(f'{name}: the pool overlaps the ADT memory node')
    print(f'PASS 6: the pool {pool_base:#x}-{pool_end:#x} is outside the ADT memory node {ADT_MEMORY[0]:#x}-{ADT_MEMORY[1]:#x} that XNU is given (in both FDs)')
    print('PASS: G3a UEFI map check')


main()
