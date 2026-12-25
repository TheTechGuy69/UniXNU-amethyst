#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""f0-816 on the logs that had an -816: each alarm's own numbers and the log's [g8] rows go second by second through the real rule pair
(AmethystG8bWatch.h). Reads ~/unixnu/logs, prints numbers only. The logs have counts once a minute; between two rows the frames are spread evenly, and the
first finished frame is tried as early and as late as the rows allow: "stays" / "gone" only when both agree.
usage: check-f0-816-logs.py [LOGDIR]"""
import re, subprocess, sys, tempfile
from pathlib import Path
KIT = Path(__file__).resolve().parent
LOGS = Path(sys.argv[1]) if len(sys.argv) > 1 else Path.home() / 'unixnu/logs'
DRIVER = r'''
#include <stdio.h>
#include "AmethystG8bWatch.h"
int main(void) {   // rows: t finished offers submitted presses; out: the second each rule fired
    struct G8bFreezePair p; memset(&p, 0, sizeof p);
    unsigned t, s, n, i, k; unsigned long long f, o;
    while (scanf("%u %llu %llu %u %u", &t, &f, &o, &s, &n) == 5) (void)g8bf_pair(&p, 1, t, f, o, s, n, &i, &k);
    printf("%u %u\n", p.old_at, p.new_at); return 0;
}
'''
ALARM = re.compile(r'g8b fail -816 at (\d+) s: .* for (\d+) s while the screen was pressed (\d+) times \(offers (\d+), last fence submitted (\d+)')
ROW = re.compile(r'\[g8\] t=(\d+) s presenter=\S+ offers=(\d+) done=(\d+) .*? refused=(\d+)')
def replay(exe, rows, alarm, start, late):
    T, idle, presses, offers, sub = alarm; stop = T - idle
    pts = [(0, 0, 0)] + [(t, o + r, d) for t, o, d, r in rows if t < stop]
    # The alarm's "offers" count refused frames too. Refused the same in the rows around it: the rest were really brought, and finished within 100 ms.
    after = [(d, r) for t, o, d, r in rows if t >= T]; prev = [r for t, o, d, r in rows if t < T]
    known = after and prev and after[0][1] == prev[-1] or after and not prev and after[0][1] == offers
    end_done = min(after[0][0], offers - after[0][1]) if after else offers
    if pts[-1][2] == 0 and end_done and not known: end_done = 0 if late else 1       # finished somewhere between two rows: try both ends
    pts.append((stop, offers, max(end_done, pts[-1][2])))
    out = []
    for t in range(start, T + 1):
        if t >= stop: o, d, s, n = offers, pts[-1][2], sub, presses if t == T else min(presses - 1, t - stop) if idle == 20 else min(1, t - stop)   # a longer pause: the second press came at the alarm
        else:
            k = max(i for i in range(len(pts)) if pts[i][0] <= t); a, b = pts[k], pts[k + 1]; w = (t - a[0]) / max(1, b[0] - a[0])
            o = int(a[1] + (b[1] - a[1]) * w); s = min(sub - 1, 1 + int(sub * t / stop)); n = 0
            d = b[2] if (not late and a[2] == 0 and b[2]) else int(a[2] + (b[2] - a[2]) * w)
        out.append(f'{t} {d} {o} {s} {n}')
    a, b = subprocess.run([exe], input='\n'.join(out), capture_output=True, text=True, check=True).stdout.split()
    return int(a), int(b)
def main():
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / 'd.c').write_text(DRIVER); exe = Path(tmp) / 'd'
        subprocess.run(['cc', '-Wall', '-I', KIT, Path(tmp) / 'd.c', '-o', exe], check=True)
        seen, bad = set(), 0
        for f in sorted(LOGS.glob('*/untagged*/msgbuf.txt')):
            text = f.read_text(errors='replace'); alarms = [tuple(map(int, m.groups())) for m in ALARM.finditer(text)]
            if not alarms or f.parent.name in seen: continue
            seen.add(f.parent.name); rows = [tuple(map(int, m.groups())) for m in ROW.finditer(text)]; start = 0
            for a in alarms:
                r = [replay(exe, rows, a, start, late) for late in (False, True)]
                before = [d for t, o, d, _ in rows if t <= a[0]]; behind = [d for t, o, d, _ in rows if t > a[0]]
                same = all(x[0] == a[0] for x in r); bad += not same
                verdict = 'STAYS' if all(x[1] for x in r) else 'GONE' if not any(x[1] for x in r) else 'NOT CERTAIN'
                print(f'{f.parent.parent.name:16} {a[0]:4} s: idle {a[1]} s, pressed {a[2]}, finished frames {before[-1] if before else 0} (row before) {behind[0] if behind else "-"} (row after); '
                      f'old rule replayed {"at the same second" if same else "NOT THE SAME: " + str([x[0] for x in r])}; new rule: {verdict}')
                start = a[0]   # a later alarm: the rule started over (display off and on)
        if bad: raise SystemExit(f'{bad} alarms not reproduced by the old rule')
main()
