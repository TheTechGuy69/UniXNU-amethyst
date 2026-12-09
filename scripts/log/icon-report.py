#!/usr/bin/env python3
"""G7f-2j (PLAN-gpu-G7f.md section 55): what the icon pipeline's processes did in one boot, from msgbuf.txt alone.

  icon-report.py <msgbuf.txt or log folder> [--names lsd,iconservicesagent,...]

The kernel already logs each sandboxed process's start ("path/name[pid] ==>"), its corpses, EXC_RESOURCE, amethyst-exit-reason lines and the sandbox's
denials ("Sandbox: name(pid) deny(1) operation target", and "Protobox: ..." for the syscall/MIG filter, with "N duplicate reports for ..." for repeats). This groups them for the icon processes:
when each started (by pid), what it was refused (by operation, duplicates counted), and how it ended (corpse, resource, exit reason). A process that
never appears never started. Lines may be glued to their neighbours in msgbuf (no newline between writers), so every match is a search, not a line start.
Exit 0 always (a report)."""
import argparse, collections, os, re, sys

NAMES = ['lsd', 'iconservicesagent', 'IconServicesAgent', 'iconservicesd', 'IconServicesIndexer', 'com.apple.iconservices', 'ISIconCache',
         'cfprefsd', 'SpringBoard']
TIME = re.compile(r'\[\s*(\d+\.\d+)\]')
# MIG routine names (xnu-10063 device_server.h / clock.defs); kotype 19 = IKOT_MAIN_DEVICE, 25 = IKOT_CLOCK
MIG_NAMES = {1000: 'clock_get_time', 2806: 'io_registry_create_iterator', 2865: 'io_connect_method',
             2880: 'io_service_get_matching_service_bin', 2884: 'io_service_add_notification_bin_64'}


def report(text, names):
    out = []
    starts, denies, ends = collections.defaultdict(list), collections.defaultdict(collections.Counter), collections.defaultdict(list)
    for line in text.splitlines():
        t = TIME.search(line)
        when = float(t.group(1)) if t else -1.0
        for name in names:
            esc = re.escape(name)
            for m in re.finditer(r'/' + esc + r'\[(\d+)\] ==>', line):
                starts[name].append((when, int(m.group(1))))
            # Sandbox: (profile denials) and Protobox: (the protobox's syscall/MIG filter, "syscall-mig <message id>"); the target is a number or a path
            for m in re.finditer(r'(?:(\d+) duplicate reports for )?(?:Sandbox|Protobox): ' + esc + r'\((\d+)\) deny\(1\) ([a-z0-9-]+)(?: (\d+|/[^\s]{0,90}))?', line):
                n = int(m.group(1)) if m.group(1) else 1
                denies[name][(m.group(3), (m.group(4) or '')[:70])] += n
            for pat, kind in ((r'EXC_RESOURCE -> ' + esc + r'\[(\d+)\] ([^\n]{0,70})', 'resource'), (esc + r'\[(\d+)\] Corpse allowed', 'corpse'),
                              (r'amethyst-exit-reason: pid (\d+) \(' + esc + r'\)[^"]*"([^"]{0,90})', 'exit-reason'),
                              (r'g7f2j exit: ' + esc + r' pid (\d+) ([^\n]{0,90})', 'exit')):
                for m in re.finditer(pat, line):
                    ends[name].append((when, kind, int(m.group(1)), m.group(2) if m.lastindex and m.lastindex >= 2 else ''))
    for name in names:
        if not (starts[name] or denies[name] or ends[name]):
            out.append(f'{name}: never seen (never started, or started without a sandbox line)')
            continue
        pids = ', '.join(f'pid {p} at {w:.1f} s' for w, p in starts[name]) or 'no start line'
        out.append(f'{name}: started {len(starts[name])}x ({pids})')
        for w, kind, pid, what in ends[name]:
            out.append(f'  {w:8.1f} s {kind} pid {pid} {what}'.rstrip())
        total = sum(denies[name].values())
        if total:
            byop = collections.Counter()
            for (op, _), n in denies[name].items(): byop[op] += n
            out.append(f'  sandbox denials {total}: ' + ', '.join(f'{op} {n}' for op, n in byop.most_common()))
            for (op, target), n in denies[name].most_common(8):
                out.append(f'    {n:5d} {op} {target}'.rstrip())
    # G7f-2k (amethyst-exc-log bits 2 and 4, patches/xnu/amethyst-icon-watch.patch): the MIG filter refusals by msgh_id, footprint over time; launchd spawn failures
    mig, foot, spawn = collections.defaultdict(dict), collections.defaultdict(list), []
    for line in text.splitlines():
        for m in re.finditer(r'amethyst-mig-deny: pid (\d+) \(([^)]{0,32})\) msgh_id (-?\d+) filter idx (-?\d+) kotype (\d+) kr (0x[0-9a-f]+); this pair (\d+), all (\d+)[^;]*; footprint (\d+) KiB', line):
            ts = TIME.findall(line[:m.start()])   # the nearest stamp before it: msgbuf glues lines, so it may sit far back
            when = float(ts[-1]) if ts else -1.0
            name, msgid = m.group(2), int(m.group(3))
            first = mig[name].setdefault(msgid, [when, int(m.group(4)), int(m.group(5)), m.group(6), 0])
            first[4] = max(first[4], int(m.group(7)))
            foot[name].append((when, int(m.group(9))))
        for m in re.finditer(r'amethyst-spawn-fail: launchd spawn of (\S{0,160}) failed errno (\d+)', line):
            spawn.append((m.group(1), int(m.group(2))))
    if mig:
        out.append('MIG filter refusals (msgh_id: first at, filter idx, kotype, kr, at least N):')
        for name in sorted(mig):
            for msgid, (w, idx, kot, kr, n) in sorted(mig[name].items()):
                out.append(f'  {name}: msgh_id {msgid}{" (" + MIG_NAMES[msgid] + ")" if msgid in MIG_NAMES else ""} first {w:.1f} s idx {idx} kotype {kot} kr {kr} n>={n}')
            f = foot[name]
            if f: out.append(f'  {name}: footprint ' + ' '.join(f'{w:.0f}s:{k // 1024}M' for w, k in f[:12]))
    else:
        out.append('MIG filter refusals: no amethyst-mig-deny line (amethyst-exc-log bit 2 off, or none)')
    out.append('launchd spawn failures: ' + ('; '.join(f'{p} errno {e}' for p, e in spawn[:20]) if spawn else 'none logged (bit 4 off, or none)'))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('log'); ap.add_argument('--names', default=','.join(NAMES))
    a = ap.parse_args()
    path = os.path.join(a.log, 'msgbuf.txt') if os.path.isdir(a.log) else a.log
    if not os.path.isfile(path): print(f'icon-report: no {path}'); return 2
    print('\n'.join(report(open(path, encoding='utf-8', errors='replace').read(), [n for n in a.names.split(',') if n])))
    return 0


if __name__ == '__main__':
    sys.exit(main())
