#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""G8b-3 (PLAN-gpu-G8.md §13.11, owner 2026-12-16; kernel only, the G8b-2 add-on): the KB-1 fix (NativeAdreno 1987fd4: a submit whose table
switch cannot wait answers busy instead of a timeout, bounded by 2 s without GPU progress and 5 s of waiting for one switch, with a switch
reservation; busy per connection), the display's present policy (skip instead of wait, amethyst-present=mailbox|fifo, 60 Hz pacing, the
expiry drop; [g8p]), -810 (a lost device), the -812 smoothness line (its own verdict), "g8b far" only with an FSR fault bit. Gate, in order:
 1. check-g8b3-busy.c against the pinned tree's NativeAdrenoBusy.h + NativeAdrenoStatusLog.h, and its mutants;
 2. check-g8b3-present.c against NativeGOPPresent.h + NativeGOPRow.h, and its mutants;
 3. check-g8b3-watch.c against AmethystG8bWatch.h, and its mutants;
 4. source proofs (driver, printer, display, presenter, image script);
 5. build-gpu-g8b2.py with AMETHYST_G8B3=1 (G8b-2's gate on the 1987fd4 tree, then G8a's, then the GPU archive)."""
import os, re, shutil, subprocess, sys, tempfile
from pathlib import Path
KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
PROJECT = KIT.parents[2]
if __name__ == '__main__':
    sys.path.insert(0, str(KIT)); import diskguard; diskguard.preflight('build-gpu-g8b3'); diskguard.watch_self('build-gpu-g8b3')
NMD = DEV / 'drivers/NativeMobileDisplay'
# G8b-3b (PLAN-gpu-G8.md §13.12; build-gpu-g8b3b.py sets AMETHYST_G8B3B=1): the same gate on NativeAdreno cbebefd (backboardd never yields)
# + the display's validated-table pruning, refusal rows and render-server reset (check-g8b3b-queue.c) + the overdue busy row.
# G8b-4 (PLAN-gpu-G8.md §13.15; build-gpu-g8b4.py sets AMETHYST_G8B4=1, implies G8b-3b): NativeAdreno's turns (NativeAdrenoTurn.h:
# quantum, the display first, the fair bound) + check-g8b4-turn.c, the overdue row's own budget + turn snapshot, the switch-cost row, fifo.
# G8b-5 (§13.17; build-gpu-g8b5.py sets AMETHYST_G8B5=1, implies G8b-4): busy by method + the latest call's method, the XNU thread dump
# (patches/xnu/amethyst-thread-dump.patch) at -816 / overdue / a silent process, the snapshot's fence read waits out a held driver lock.
B5 = os.environ.get('AMETHYST_G8B5') == '1'
# W5 (PLAN-wifi.md 45-46; build-gpu-w5.py sets AMETHYST_W5=1 with G8b-5): the same image line with WifiNet's layer log; stage w5, its own script.
# W5 boot 2 (PLAN-wifi.md 48; build-gpu-w5b.py sets AMETHYST_W5B=1 with W5): + the WebKit launch-constraint pass (amethyst-webkit-lc.patch,
# amethyst-webkit-lc=1), the module's join trace (NW_JOIN_TRACE), the "123" probe (amethyst-touch-pos=2); stage w5b, its own script.
# H1 (PLAN-h1.md; build-gpu-h1.py sets AMETHYST_H1=1 with W5B): + amethyst-halt-root.patch (power-off/restart reach PSCI) and the SPMI-polled
# buttons (AmethystButtons.cpp, amethyst-buttons=1); the 123 position log off (amethyst-touch-pos dropped); stage h1, its own script.
# H1b (PLAN-h1.md; build-gpu-h1b.py sets AMETHYST_H1B=1): H1 + amethyst-halt-trail.patch (a row + flush per shutdown step, PSCI version /
# features), the shared SPMI lock (AmethystSpmiRead.h / AmethystSpmiWrite.h), error-tolerant button polling, BootLog flush cap 24. Stage h1b.
# H1c (PLAN-h1.md; build-gpu-h1c.py sets AMETHYST_H1C=1): H1b + amethyst-halt-final.patch (final unmount pass rows, one busy retry),
# BootLog cap 48, ShengHidInput 0003 (built-in Consumer Control button device, amethyst-buttons=2, keyboard event rows). Stage h1c.
# H1d (PLAN-h1.md; build-gpu-h1d.py sets AMETHYST_H1D=1): H1c + amethyst-halt-rootskip.patch (the final pass leaves the MNT_ROOTFS
# mount mounted: flags row, sync if read-write), buttons back on report 2 (amethyst-buttons=1; 0003 kept, split off). Stage h1d.
# G8c (PLAN-gpu-G8.md §13.19; build-gpu-g8c.py sets AMETHYST_G8C=1): H1d + the original vsync sender and setDisplayRefreshProperties
# bound (build-native-legacy-display.py re-proves them: -820), the vsync judge [g8v] (-821/-822/-823), the volume-up swipe window [g8m] ([g8s] = the old silent-thread dumps)
# (-824/-825), refresh published at 60 Hz, amethyst-present=fifo (mbox alias for boot 2), the RTC under the SPMI lock (-160). Stage g8c.
G8C = os.environ.get('AMETHYST_G8C') == '1'
# G8c boot 2 (PLAN-gpu-G8.md §13.24, owner 2026-12-19): + amethyst-ca-env.patch (backboardd gets CA_FORCE_TIMER=1 with amethyst-ca-env=1).
G8C2 = os.environ.get('AMETHYST_G8C2') == '1'
if G8C2 and not G8C: raise SystemExit('AMETHYST_G8C2 needs AMETHYST_G8C')
# G8d (PLAN-gpu-G8.md §13.27, owner 2026-12-19; build-gpu-g8d.py sets AMETHYST_G8D=1 on top of G8c boot 2): the changed area (damage hint,
# shadow audits, band copies), the bandwidth vote raise to row 7 at 300 s, the read-only G8d-0 survey [g8z], [g8k] pipeline-cache row,
# primer at 30 s UI first, cache export at 540 s (boot 1). Stage g8d (boot 1), image ~/unixnu/verify-g8d/build-g8d.sh.
G8D = os.environ.get('AMETHYST_G8D') == '1'
if G8D and not G8C2: raise SystemExit('AMETHYST_G8D needs AMETHYST_G8C2')
# G8d boot 2 (PLAN-gpu-G8.md 13.29; build-gpu-g8d2.py): + iOS's display power request (slot 229) driving the panel (DCS off/on, guarded) and
# the brightness service (AmethystPanel/AmethystBacklight in the touch archive), the 895 MHz climb at 360 s, the export fixes (BootLog.c),
# the wider hint dump, the keyboard lookup watch (amethyst-lookup-watch.patch, last in the series). Stage g8d2.
G8D2 = os.environ.get('AMETHYST_G8D2') == '1'
if G8D2 and not G8D: raise SystemExit('AMETHYST_G8D2 needs AMETHYST_G8D')


AFTER_W5C = ['amethyst-sp2-ask.patch', 'amethyst-fault-exit.patch', 'amethyst-surface-maker.patch']
def series_text():
    # The older series-end proofs read the series without G8c boot 2's last patch (which must be last when G8C2 is on), and without
    # G8d boot 2's lookup watch after it (last when G8D2 is on).
    text = (DEV / 'patches/xnu/series').read_text().rstrip()
    # Kernel patches that came after W5c's, in their order. A new one goes here, or the build stops and names it. (sp2-ask was not here on
    # 2026-12-30: the archive build stopped with "amethyst-w5c.patch is not last in the series".)
    lines = text.split('\n')
    if 'amethyst-w5c.patch' in lines:
        at = lines.index('amethyst-w5c.patch') + 1; after = lines[at:]
        if after != [p for p in AFTER_W5C if p in after]: raise SystemExit(f'source proof failed: after amethyst-w5c.patch the series has {after}; known, in this order: {AFTER_W5C}')
        text = '\n'.join(lines[:at])
    w5c = '\namethyst-w5c.patch'   # W5c (PLAN-wifi.md 51): after the lookup watch; the GPU side is G8d boot 2's unchanged
    if text.endswith(w5c):
        if os.environ.get('AMETHYST_W5C') != '1': raise SystemExit('source proof failed: amethyst-w5c.patch is in the series without AMETHYST_W5C')
        text = text[:-len(w5c)]
    elif os.environ.get('AMETHYST_W5C') == '1': raise SystemExit('source proof failed: amethyst-w5c.patch is not in the series')
    watch = '\namethyst-lookup-watch.patch'
    if text.endswith(watch):
        if not G8D2: raise SystemExit('source proof failed: amethyst-lookup-watch.patch is in the series without AMETHYST_G8D2')
        text = text[:-len(watch)]
    elif G8D2: raise SystemExit('source proof failed: amethyst-lookup-watch.patch is not last in the series')
    tail = '\namethyst-ca-env.patch'
    if text.endswith(tail):
        if not G8C2: raise SystemExit('source proof failed: amethyst-ca-env.patch is in the series without AMETHYST_G8C2')
        return text[:-len(tail)] + '\n'
    if G8C2: raise SystemExit('source proof failed: amethyst-ca-env.patch is not last in the series')
    return text + '\n'
H1D = os.environ.get('AMETHYST_H1D') == '1' or G8C
H1C = os.environ.get('AMETHYST_H1C') == '1' or H1D
H1B = os.environ.get('AMETHYST_H1B') == '1' or H1C
H1 = os.environ.get('AMETHYST_H1') == '1' or H1B
W5B = os.environ.get('AMETHYST_W5B') == '1' or H1
W5 = os.environ.get('AMETHYST_W5') == '1' or W5B
B4 = os.environ.get('AMETHYST_G8B4') == '1' or B5
B = os.environ.get('AMETHYST_G8B3B') == '1' or B4
REV = (KIT / ('gpu-g9a-pin.txt' if os.environ.get('AMETHYST_G9A') == '1' else 'gpu-gr2f-pin.txt' if os.environ.get('AMETHYST_GR2F') == '1' else 'gpu-gr2c-pin.txt' if os.environ.get('AMETHYST_GR2C') == '1' else 'gpu-gr2b-pin.txt' if os.environ.get('AMETHYST_GR2B') == '1' else 'gpu-gr2-pin.txt' if os.environ.get('AMETHYST_GR2') == '1' else 'gpu-gr1b-pin.txt' if os.environ.get('AMETHYST_GR1B') == '1' else 'gpu-gr1a2-pin.txt' if os.environ.get('AMETHYST_GR1A2') == '1' else 'gpu-gr1a-pin.txt' if os.environ.get('AMETHYST_GR1A') == '1' else 'gpu-g8b5-pin.txt' if B5 else 'gpu-g8b4-pin.txt' if B4 else 'gpu-g8b3b-pin.txt' if B else 'gpu-g8b3-pin.txt')).read_text().strip()
TREE = PROJECT / f'.scratch/gpu-src/NativeAdreno-{REV[:7]}'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
if len(REV) != 40 or not (TREE / 'NativeAdrenoBusy.h').is_file(): raise SystemExit(f'no pinned tree {TREE}')

LANE = os.environ.get('AMETHYST_LANE')   # run-archive.py runs two halves at the same time: 'checks' stops before the next stage, 'build' starts there
def hand_over():
    rc = subprocess.run([sys.executable, KIT / 'build-gpu-g8b2.py'], env=dict(os.environ, AMETHYST_G8B3='1', AMETHYST_G8B2='1', **({'AMETHYST_G8B3B': '1'} if B else {}), **({'AMETHYST_G8B4': '1'} if B4 else {}), **({'AMETHYST_G8B5': '1'} if B5 else {}))).returncode
    if rc: raise SystemExit(f'build-gpu-g8b2.py (AMETHYST_G8B3=1) failed: {rc}')
    print('PASS G8b-3 gate', flush=True)
if LANE == 'build': hand_over(); sys.exit(0)

BUSY_MUTANTS = [
    ('NativeAdrenoBusy.h', 'hang after 1 s', '#define NATIVE_ADRENO_BUSY_HANG_US 2000000u', '#define NATIVE_ADRENO_BUSY_HANG_US 1000000u'),
    ('NativeAdrenoBusy.h', 'GPU progress ignored', '    if (completed != b->completed) {b->completed = completed;', '    if (completed != b->completed && 0) {b->completed = completed;'),
    ('NativeAdrenoBusy.h', 'hang timed from the streak start', '    if (now_us - b->progress_us < NATIVE_ADRENO_BUSY_HANG_US) return NATIVE_ADRENO_BUSY;',
     '    if (now_us - b->since_us < NATIVE_ADRENO_BUSY_HANG_US) return NATIVE_ADRENO_BUSY;'),
    ('NativeAdrenoBusy.h', 'streak kept after a hang', '    b->active = 0;\n    return NATIVE_ADRENO_BUSY_HANG;', '    return NATIVE_ADRENO_BUSY_HANG;'),
    ('NativeAdrenoBusy.h', 'a submit does not end the streak', '    if (!b->active) return 0;\n    b->active = 0;\n    return now_us - b->since_us;',
     '    if (!b->active) return 0;\n    return now_us - b->since_us;'),
    ('NativeAdrenoBusy.h', 'no yield to a waiting switch', '< NATIVE_ADRENO_SWITCH_HOLD_US) return NATIVE_ADRENO_ADMIT_YIELD;', '< NATIVE_ADRENO_SWITCH_HOLD_US) return NATIVE_ADRENO_ADMIT_GO;'),
    ('NativeAdrenoBusy.h', 'the waiter yields to itself', 'if (b->switch_for && b->switch_for != vm && now_us', 'if (b->switch_for && now_us'),
    ('NativeAdrenoBusy.h', 'the reservation never lapses', ' && now_us - b->switch_seen_us < NATIVE_ADRENO_SWITCH_HOLD_US) return NATIVE_ADRENO_ADMIT_YIELD;',
     ' && now_us - b->switch_seen_us < 0xffffffffffffull) return NATIVE_ADRENO_ADMIT_YIELD;'),
    ('NativeAdrenoBusy.h', 'starved after 1 s', '#define NATIVE_ADRENO_STARVE_US 5000000u', '#define NATIVE_ADRENO_STARVE_US 1000000u'),
    ('NativeAdrenoBusy.h', 'starvation keeps the reservation', '    b->switch_for = 0;\n    return 1;', '    return 1;'),
    ('NativeAdrenoBusy.h', 'every try restarts the total', 'if (b->switch_for != vm || now_us - b->switch_seen_us >= NATIVE_ADRENO_SWITCH_HOLD_US) {', 'if (1) {'),
    ('NativeAdrenoBusy.h', 'done ends another process\'s reservation', '{if (b->switch_for == vm) b->switch_for = 0;}', '{(void)vm; b->switch_for = 0;}'),
    ('NativeAdrenoStatusLog.h', 'busy counted as an error', '    if (status == NASL_BUSY) {++r->busy;', '    if (status == NASL_BUSY + 1u) {++r->busy;'),
    ('NativeAdrenoStatusLog.h', 'busy time not kept', '{++r->busy; r->last_busy_ms = now_ms; return;}', '{++r->busy; return;}'),
]
if B:   # the admit line now names the render server
    BUSY_MUTANTS = [m for m in BUSY_MUTANTS if m[1] not in ('no yield to a waiting switch', 'the reservation never lapses')] + [
        ('NativeAdrenoBusy.h', 'no yield to a waiting switch', 'return display ? NATIVE_ADRENO_ADMIT_GO_EXEMPT : NATIVE_ADRENO_ADMIT_YIELD;',
         'return display ? NATIVE_ADRENO_ADMIT_GO_EXEMPT : NATIVE_ADRENO_ADMIT_GO;'),
        ('NativeAdrenoBusy.h', 'the reservation never lapses', ' && now_us - b->switch_seen_us < NATIVE_ADRENO_SWITCH_HOLD_US)\n        return display',
         ' && now_us - b->switch_seen_us < 0xffffffffffffull)\n        return display'),
        ('NativeAdrenoBusy.h', 'the render server yields', 'return display ? NATIVE_ADRENO_ADMIT_GO_EXEMPT : NATIVE_ADRENO_ADMIT_YIELD;',
         'return display ? NATIVE_ADRENO_ADMIT_YIELD : NATIVE_ADRENO_ADMIT_YIELD;'),
    ]
if B5:   # the busy branch now also counts by method
    BUSY_MUTANTS = [m for m in BUSY_MUTANTS if m[1] not in ('busy counted as an error', 'busy time not kept')] + [
        ('NativeAdrenoStatusLog.h', 'busy counted as an error', '    if (status == NASL_BUSY) {\n        ++r->busy;', '    if (status == NASL_BUSY + 1u) {\n        ++r->busy;'),
        ('NativeAdrenoStatusLog.h', 'busy time not kept', '        ++r->busy; r->last_busy_ms = now_ms;', '        ++r->busy;'),
    ]
    BUSY_MUTANTS += [
        ('NativeAdrenoStatusLog.h', 'busy methods: a known method not counted on', 'if (r->busy_count[i] && r->busy_selector[i] == selector) {k = i; break;}',
         'if (r->busy_count[i] && r->busy_selector[i] == selector + 1u) {k = i; break;}'),
        ('NativeAdrenoStatusLog.h', 'busy methods: the most replaced', 'if (r->busy_count[i] < r->busy_count[k]) k = i;', 'if (r->busy_count[i] > r->busy_count[k]) k = i;'),
        ('NativeAdrenoStatusLog.h', 'busy method time not kept', '++r->busy_count[k]; r->busy_ms[k] = now_ms;', '++r->busy_count[k];'),
        ('NativeAdrenoStatusLog.h', 'the latest call method not kept', '    r->last_call_selector = selector;\n', ''),
        ('NativeAdrenoStatusLog.h', 'a replaced method keeps the old count', 'r->busy_selector[k] = selector; r->busy_count[k] = 0;}', 'r->busy_selector[k] = selector;}'),
    ]
if os.environ.get('AMETHYST_GR1B') == '1':   # GR-1b: the bound is an argument (10 s while hang recovery is on); the same mutation
    BUSY_MUTANTS = [m for m in BUSY_MUTANTS if m[1] != 'hang timed from the streak start'] + [
        ('NativeAdrenoBusy.h', 'hang timed from the streak start', '    if (now_us - b->progress_us < bound_us) return NATIVE_ADRENO_BUSY;',
         '    if (now_us - b->since_us < bound_us) return NATIVE_ADRENO_BUSY;')]
QUEUE_MUTANTS = [
    # W5 boot 2: the "123" probe's brightness map
    ('NativeLegacyRequest.h', 'luma ramp scaled to 9', 'ramp[count?(unsigned)(sum/count)*10u/256u:0]', 'ramp[count?(unsigned)(sum/count)*9u/256u:0]'),
    ('NativeLegacyRequest.h', 'luma rows past the frame', ' || rows>height-top || ', ' || '),
    ('NativeLegacyRequest.h', 'luma frame size unchecked', 'sourceBytes,sourceBytes) || src>UINTPTR_MAX-sourceBytes) return 0;\n    for (uint32_t line', 'UINT64_MAX,UINT64_MAX) || src>UINTPTR_MAX-sourceBytes) return 0;\n    for (uint32_t line'),
    ('NativeLegacyRequest.h', 'luma band from the top', 'const uint32_t r0=top+(uint32_t)', 'const uint32_t r0=(uint32_t)'),
    ('NativeLegacyRequest.h', 'luma lines not terminated', '        out[line*(cols+1)+cols]=0;\n', ''),
    ('NativeLegacyRequest.h', 'the current request not held', '    if (current==request) return 1;\n    __builtin_memcpy(&entry,queue+8,8);', '    __builtin_memcpy(&entry,queue+8,8);'),
    ('NativeLegacyRequest.h', 'only the head held', '        __builtin_memcpy(&entry,(const unsigned char *)entry+link,8);', '        __builtin_memcpy(&entry,(const unsigned char *)entry+(link&0u),8);'),
    ('NativeLegacyRequest.h', 'walk cut at 1 step', 'for (unsigned i=0;entry && i<64u;++i) {', 'for (unsigned i=0;entry && i<1u;++i) {'),
    ('NativeLegacyRequest.h', 'the GPU copy\'s request dropped', 'if (!e || e==keep || e==incoming || native_legacy_queue_holds', 'if (!e || (e==keep && !keep) || e==incoming || native_legacy_queue_holds'),
    ('NativeLegacyRequest.h', 'the swap being validated dropped', 'if (!e || e==keep || e==incoming || native_legacy_queue_holds', 'if (!e || e==keep || (e==incoming && !incoming) || native_legacy_queue_holds'),
    ('NativeLegacyRequest.h', 'queued entries dropped', '|| native_legacy_queue_holds(queue,e,link)) continue;', '|| !native_legacy_queue_holds(queue,e,link)) continue;'),
    ('NativeLegacyRequest.h', 'drops not counted', 'entries[i]=0;++dropped;', 'entries[i]=0;'),
    ('NativeLegacyRequest.h', 'empty slots counted', '    for (unsigned i=0;i<count;++i) if (entries[i]) ++used;', '    for (unsigned i=0;i<count;++i) if (entries[i] || !entries[i]) ++used;'),
]
TURN_MUTANTS = [
    ('NativeAdrenoTurn.h', 'no quantum', '#define NAT_QUANTUM_US 8000u', '#define NAT_QUANTUM_US 1u'),
    ('NativeAdrenoTurn.h', 'the quantum never ends', '        if (now_us - t->owner_since_us < NAT_QUANTUM_US) return NAT_GO;', '        if (now_us - t->owner_since_us < 0xffffffffffffull) return NAT_GO;'),
    ('NativeAdrenoTurn.h', 'the owner never yields', '        return nat_next(t, now_us) >= 0 ? NAT_YIELD : NAT_GO;', '        return nat_next(t, now_us) >= 0 ? NAT_GO : NAT_GO;'),
    ('NativeAdrenoTurn.h', 'the display not first', '    return fair >= 0 ? fair : display >= 0 ? display : oldest;', '    return fair >= 0 ? fair : oldest;'),
    ('NativeAdrenoTurn.h', 'no fair bound (the display always first)', '    return fair >= 0 ? fair : display >= 0 ? display : oldest;', '    return display >= 0 ? display : fair >= 0 ? fair : oldest;'),
    ('NativeAdrenoTurn.h', 'fair from the start', '#define NAT_FAIR_US 50000u', '#define NAT_FAIR_US 1u'),
    ('NativeAdrenoTurn.h', 'every waiter drains', '    if (nat_next(t, now_us) != i) return NAT_WAIT;\n', ''),
    ('NativeAdrenoTurn.h', 'an idle GPU waits out the quantum', '    if (!idle && now_us - t->owner_since_us < NAT_QUANTUM_US) return NAT_WAIT;', '    if ((idle || !idle) && now_us - t->owner_since_us < NAT_QUANTUM_US) return NAT_WAIT;'),
    ('NativeAdrenoTurn.h', 'waiters never lapse', '#define NAT_LAPSE_US 250000u', '#define NAT_LAPSE_US 0xffffffffffffull'),
    ('NativeAdrenoTurn.h', 'never starved', '    if (now_us - t->w[i].since_us < NAT_STARVE_US) return 0;', '    if (now_us - t->w[i].since_us < 0xffffffffffffull) return 0;'),
    ('NativeAdrenoTurn.h', 'a starved waiter keeps waiting', '    if (now_us - t->w[i].since_us < NAT_STARVE_US) return 0;\n    memset(&t->w[i], 0, sizeof t->w[i]);', '    if (now_us - t->w[i].since_us < NAT_STARVE_US) return 0;'),
    ('NativeAdrenoTurn.h', 'the switched waiter stays a waiter', '    if (i >= 0) {waited += t->w[i].waited_us; memset(&t->w[i], 0, sizeof t->w[i]);}', '    if (i >= 0) {waited += t->w[i].waited_us;}'),
    ('NativeAdrenoTurn.h', 'the drain time of earlier tries lost', '    t->w[i].waited_us += spent_us;', '    t->w[i].waited_us = spent_us;'),
    ('NativeAdrenoTurn.h', 'a gone owner keeps the table', '    if (t->owner == vm) {t->owner = 0;', '    if (t->owner == vm && !vm) {t->owner = 0;'),
    ('NativeAdrenoTurn.h', 'a switch outside the turns not seen', '    if (t->owner != current) {t->owner = current;', '    if (t->owner != current && !current) {t->owner = current;'),
    ('NativeAdrenoTurn.h', 'jumped counts younger waiters', 't->w[k].since_us < t->w[i].since_us) return 1;', 't->w[k].since_us > t->w[i].since_us) return 1;'),
    ('NativeAdrenoTurn.h', 'bucket edge off by one', '    while (b + 1 < NAT_BUCKETS && us >= (100ull << b)) ++b;', '    while (b + 1 < NAT_BUCKETS && us > (100ull << b)) ++b;'),
    ('NativeAdrenoTurn.h', 'percentile rank rounded down', '    const uint64_t rank = (n * p + 99) / 100;', '    const uint64_t rank = n * p / 100;'),
    ('NativeAdrenoTurn.h', 'the longest switch not kept', '    if (waited_us > c[i].max_us) c[i].max_us = waited_us;', '    if (waited_us > c[i].max_us + 0xffffffffffffull) c[i].max_us = waited_us;'),
]
SILENT_MUTANTS = [
    ('AmethystG8bWatch.h', 'silent after 4 s', '#define G8BS_SILENT_MS 5000u', '#define G8BS_SILENT_MS 4000u'),
    ('AmethystG8bWatch.h', 'no press needed', 'presses == s->presses_at) return 0;', 'presses == s->presses_at + 1000u) return 0;'),
    ('AmethystG8bWatch.h', 'a dump every second of a silence', '    s->dumped = 1; ++s->dumps;', '    ++s->dumps;'),
    ('AmethystG8bWatch.h', 'no dump budget', '#define G8BS_DUMPS 3u', '#define G8BS_DUMPS 100u'),
    ('AmethystG8bWatch.h', 'a never-called process dumped', 'if (!s->seen || s->dumped', 'if (s->dumped'),
    ('AmethystG8bWatch.h', 'a call does not re-arm', 's->seen = 1; s->dumped = 0; return 0;', 's->seen = 1; return 0;'),
]
PRESENT_MUTANTS = [
    ('NativeGOPPresent.h', 'a running swap waits though a newer one is queued', '        if (newer) {++q->skipped_running; return NGQ_SKIP;}\n        return NGQ_WAIT;', '        return NGQ_WAIT;'),
    ('NativeGOPPresent.h', 'a missed bound with a newer swap kept late', '        if (newer) {++q->skipped_running; return NGQ_SKIP;}\n        ++q->late;', '        ++q->late;'),
    ('NativeGOPPresent.h', 'fifo skips ready swaps', '    if (q->mode == NGQ_MAILBOX && newer) {', '    if (newer) {'),
    ('NativeGOPPresent.h', 'mailbox presents an old swap', '    if (q->mode == NGQ_MAILBOX && newer) {', '    if (q->mode == NGQ_MAILBOX && newer && 0) {'),
    ('NativeGOPPresent.h', 'no pacing', '    if (q->min_interval_us && q->last_present_us && now_us', '    if (q->min_interval_us && q->last_present_us && 0 && now_us'),
    ('NativeGOPPresent.h', 'pacing at the full period', '#define NGQ_PACE_PERCENT 88u', '#define NGQ_PACE_PERCENT 100u'),
    ('NativeGOPPresent.h', 'a held swap polled again', '    if (q->ready) fence = NGQ_READY;\n', '\n'),
    ('NativeGOPPresent.h', 'held counted per check', '        if (q->held != request) {q->held = request; ++q->held_count;}', '        q->held = request; ++q->held_count;'),
    ('NativeGOPPresent.h', 'present time not kept', '    q->last_present_us = now_us;\n', '\n'),
    ('NativeGOPPresent.h', 'expiry drop with nothing newer', '    if (status != NGQ_STATUS_TIMEOUT || !newer) return 0;', '    if (status != NGQ_STATUS_TIMEOUT || newer < 0) return 0;'),
    ('NativeGOPPresent.h', 'expiry drop for a GPU error', '    if (status != NGQ_STATUS_TIMEOUT || !newer) return 0;', '    if (status == 0 || !newer) return 0;'),
    ('NativeGOPPresent.h', 'mailbox not parsed', '    if (!m[i] && !value[i]) return NGQ_MAILBOX;', '    if (!m[i] && !value[i]) return NGQ_FIFO;'),
    ('NativeGOPPresent.h', 'a longer word taken for mailbox', '    if (!m[i] && !value[i]) return NGQ_MAILBOX;', '    if (!m[i]) return NGQ_MAILBOX;'),
    ('NativeGOPPresent.h', 'an unknown mode marked valid', '    *valid = 0;\n    return NGQ_FIFO;', '    return NGQ_FIFO;'),
    ('NativeGOPRow.h', '-810 over an earlier failure', '    if (!lost_at || j->verdict) return 0;\n    j->verdict = -810;', '    if (!lost_at) return 0;\n    j->verdict = -810;'),
    ('NativeGOPRow.h', '-810 reason missing', 'code == -810 ? NGJ_LOST_TEXT : code == -809', 'code == -809'),   # GR-1a2: -809 and -850..-866 follow
    ('NativeGOPRow.h', 'interval total not kept', '    ++v->total_n;\n', '\n'),
    ('NativeGOPRow.h', 'skipped total not kept', '{v->skipped += periods - 1u; v->total_skipped += periods - 1u;}', '{v->skipped += periods - 1u;}'),
    ('NativeGOPRow.h', 'smoothness limit 4%', '#define NGJ_SKIP_PCT 5u', '#define NGJ_SKIP_PCT 4u'),
    ('NativeGOPRow.h', 'exactly 5% passes', 'v->total_skipped * 100u >= *periods * NGJ_SKIP_PCT', 'v->total_skipped * 100u > *periods * NGJ_SKIP_PCT'),
    ('NativeGOPRow.h', 'smoothness judged before 600 s', '    if (*done || seconds < NGJ_VERDICT_S) return 0;', '    if (*done || seconds < 1u) return 0;'),
    ('NativeGOPRow.h', 'judged on few periods', '    if (*periods < NGJ_SMOOTH_MIN) return 0;\n', '\n'),
    ('NativeGOPRow.h', 'judged twice', '    *done = 1;\n', '\n'),
]
WATCH_MUTANTS = [
    ('AmethystG8bWatch.h', 'the latched 0x400 counted as a fault', '#define G8B_FSR_FAULT_BITS 0xc00001feu', '#define G8B_FSR_FAULT_BITS 0xc00005feu'),
    ('AmethystG8bWatch.h', 'MULTI ignored', '#define G8B_FSR_FAULT_BITS 0xc00001feu', '#define G8B_FSR_FAULT_BITS 0x400001feu'),
    ('AmethystG8bWatch.h', 'TF ignored', '#define G8B_FSR_FAULT_BITS 0xc00001feu', '#define G8B_FSR_FAULT_BITS 0xc00001fcu'),
    ('AmethystG8bWatch.h', 'Turnip\'s DEVICE_LOST missed', ' || g8b_has(line, "DEVICE_LOST");}', ';}'),
    ('AmethystG8bWatch.h', 'a prefix taken for a match', '        if (!needle[i]) return 1;', '        if (i > 8u) return 1;'),
]
if B5: WATCH_MUTANTS = WATCH_MUTANTS + SILENT_MUTANTS


def run_mutants(label, src_dir, mutants, build_run):
    """mutants: (header, name, old, new). src_dir's headers are copied for each mutant; build_run(dir) -> pass/fail/compile."""
    r = build_run(src_dir)
    if r != 'pass': raise SystemExit(f'{label}: {r} on the real source')
    caught = 0
    with tempfile.TemporaryDirectory() as tmp:
        for header, name, old, new in mutants:
            text = (src_dir / header).read_text()
            if text.count(old) != 1: raise SystemExit(f'{label} mutant "{name}": anchor not unique in {header} ({text.count(old)})')
            m = Path(tmp) / 'm'
            shutil.rmtree(m, ignore_errors=True); m.mkdir()
            for f in src_dir.glob('*.h'): shutil.copy(f, m / f.name)
            (m / header).write_text(text.replace(old, new))
            got = build_run(m)
            if got == 'pass': raise SystemExit(f'{label} mutant "{name}" SURVIVED')
            if got == 'compile': raise SystemExit(f'{label} mutant "{name}" only fails to compile: rewrite it')
            caught += 1
    print(f'PASS {label}: real source passes; mutants {caught}/{len(mutants)} caught', flush=True)


def c_run(test, marker):
    def run(hdr):
        with tempfile.TemporaryDirectory() as t:
            x = Path(t) / 'x'
            src = Path(t) / test.name   # a copy: a quoted include must not find the real header beside the test
            shutil.copy(test, src)
            if subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', str(hdr), str(src), '-o', str(x)], capture_output=True).returncode: return 'compile'
            try:
                r = subprocess.run([str(x)], capture_output=True, text=True, timeout=120)
            except subprocess.TimeoutExpired:
                return 'fail'
            return 'pass' if r.returncode == 0 and marker in r.stdout else 'fail'
    return run


# 1-3
run_mutants('check-g8b3-busy (busy, bounds, reservation, busy per connection; ASan/UBSan)', TREE, BUSY_MUTANTS,
            c_run(KIT / 'check-g8b3-busy.c', 'PASS check-g8b3-busy'))
run_mutants('check-g8b3-present (skip instead of wait, mailbox/fifo, pacing, expiry drop, -810, -812; ASan/UBSan)', NMD, PRESENT_MUTANTS,
            c_run(KIT / 'check-g8b3-present.c', 'PASS check-g8b3-present'))
run_mutants('check-g8b3-watch (far fault bits, lost-device lines; ASan/UBSan)', KIT, WATCH_MUTANTS, c_run(KIT / 'check-g8b3-watch.c', 'PASS check-g8b3-watch'))
if B4: run_mutants('check-g8b4-turn (quantum, the display first, fair bound, lapse, starvation, switch cost, 3-process simulation; ASan/UBSan)', TREE, TURN_MUTANTS,
                  c_run(KIT / 'check-g8b4-turn.c', 'PASS check-g8b4-turn'))
if B: run_mutants('check-g8b3b-queue (validated-table pruning; ASan/UBSan)', NMD, QUEUE_MUTANTS, c_run(KIT / 'check-g8b3b-queue.c', 'PASS check-g8b3b-queue'))

# 4: source proofs
sub = (TREE / 'NativeAdrenoSubmit.cpp').read_text()
ring = (TREE / 'NativeAdrenoRing.cpp').read_text()
submit_fn = sub.split('IOReturn NativeAdrenoSubmit::submit(NativeAdrenoVm *vm,', 1)[1].split('\n}\n', 1)[0]
admit_fn = sub.split('IOReturn NativeAdrenoSubmit::admit(NativeAdrenoVm *vm,const NativeAdrenoRingClock *clock' + (',uint64_t tag,bool display)' if B4 else ')') + '\n{', 1)[1].split('\n}\n', 1)[0]
busy_fn = sub.split('IOReturn NativeAdrenoSubmit::busy(const NativeAdrenoRingClock *clock,unsigned kind)\n{', 1)[1].split('\n}\n', 1)[0]
forget_fn = sub.split('IOReturn NativeAdrenoSubmit::forgetVm(', 1)[1].split('\n}\n', 1)[0]
use_fn = sub.split('IOReturn NativeAdrenoSubmit::useVm(NativeAdrenoVm *vm,const NativeAdrenoRingClock *clock)\n{', 1)[1].split('\n}\n', 1)[0]
live = (KIT / 'AmethystGpuLive.cpp').read_text()
g8b = live.split('extern "C" void amethyst_g8b_status(unsigned t) {', 1)[1].split('\n}\n', 1)[0]
disp = (NMD / 'NativeLegacyDisplay.cpp').read_text()
kick = disp.split('    void kickOnce() {', 1)[1].split('\n    }\n', 1)[0]
gpu_done = disp.split('    void finishGpuSwap(int status) {', 1)[1].split('\n    }\n', 1)[0]
pres = (NMD / 'NativeGOPPresenter.cpp').read_text()
log_fn = pres.split('void NativeGOPPresenter::logRow(unsigned seconds,uint32_t gpuFaults,uint32_t gpuStuck) {', 1)[1].split('\n}\n', 1)[0]
script = (Path.home() / ('unixnu/verify-g8d2/build-g8d2.sh' if G8D2 else 'unixnu/verify-g8d/build-g8d.sh' if G8D else 'unixnu/verify-g8c2/build-g8c2.sh' if G8C2 else 'unixnu/verify-g8c/build-g8c.sh' if G8C else 'unixnu/verify-h1d/build-h1d.sh' if H1D else 'unixnu/verify-h1c/build-h1c.sh' if H1C else 'unixnu/verify-h1b/build-h1b.sh' if H1B else 'unixnu/verify-h1/build-h1.sh' if H1 else 'unixnu/verify-w5b/build-w5b.sh' if W5B else 'unixnu/verify-w5/build-w5.sh' if W5 else 'unixnu/verify-g8b5/build-g8b5.sh' if B5 else 'unixnu/verify-g8b4/build-g8b4.sh' if B4 else 'unixnu/verify-g8b3b/build-g8b3b.sh' if B else 'unixnu/verify-g8b3/build-g8b3.sh')).read_text()
base = [l for l in script.splitlines() if l.startswith('BASE="')]
if len(base) != 1: raise SystemExit('build-g8b3.sh: not exactly one BASE= line')
base = ' ' + base[0][6:-1] + ' '
# GR-1b: the bound is 10 s only while hang recovery is on (native_adreno_recovery_on, 0 without the GR bits); else the 2 s of every earlier image
BUSY_CALL = ('native_adreno_busy_step_for(&busy_,ring_->currentFence(),now,native_adreno_recovery_on?NAH_BUSY_US:NATIVE_ADRENO_BUSY_HANG_US)==NATIVE_ADRENO_BUSY'
             if os.environ.get('AMETHYST_GR1B') == '1' else 'native_adreno_busy_step(&busy_,ring_->currentFence(),now)==NATIVE_ADRENO_BUSY')
PROOFS = [
    ('submit goes through admit (the replay keeps useVm)', 'status=admit(vm,clock);' in submit_fn and 'useVm(' not in submit_fn
                                                           and 'status=useVm(vm,clock);' in sub.split('IOReturn NativeAdrenoSubmit::recover(', 1)[1].split('\n}\n', 1)[0]),
    ('admit: kernel submits and the ring mode unchanged', admit_fn.lstrip().startswith('if(table_mode_!=1 || !clock || !clock->now_us)return useVm(vm,clock);')),
    ('admit: a switch that cannot wait is busy, starvation a real error', 'if(status!=kIOReturnTimeout)return status;' in admit_fn
                                                                          and 'native_adreno_switch_refused(&busy_,vm,now)' in admit_fn and admit_fn.index('native_adreno_switch_refused(&busy_,vm,now)') < admit_fn.index('return busy(clock,0);')
                                                                          and 'return kIOReturnTimeout;   /* starved: a real error */' in admit_fn),
    ('admit: a done switch ends its reservation', 'if(!status) {native_adreno_switch_done(&busy_,vm);return kIOReturnSuccess;}' in admit_fn),
    ('useVm itself unchanged (2 s wait, Timeout out)', 'IOReturn status=waitAll(clock,2000000);\n    if(status)return status;' in use_fn),
    ('a full ring is busy through the bound', 'return status==kIOReturnNoResources?busy(clock,1):status;' in submit_fn),
    ('busy: bounded by GPU progress, real error logged', BUSY_CALL in busy_fn
                                                         and 'return kIOReturnTimeout;   /* no GPU progress for the bound: a real hang, a real error */' in busy_fn
                                                         and 'b[3]=b[3]+1;' in busy_fn),
    ('a successful submit ends the streak', 'native_adreno_busy_end(&busy_,clock->now_us(clock->cookie));' in submit_fn
                                            and submit_fn.index('*fence=value;') < submit_fn.index('native_adreno_busy_end')),
    ('a forgotten address space drops its reservation', 'native_adreno_switch_done(&busy_,vm);' in forget_fn),
    ('the fence read for progress', 'uint32_t NativeAdrenoRing::currentFence()' in ring),
    ('printer: far rows only with a fault bit', 'if (g8b_far_fault(f[11])) {' in g8b and 'if (f[11]) {' not in g8b),
    ('printer: every text line checked for a lost device', g8b.count('g8bLost(t, ') == 3),
    ('printer: busy real errors at once, totals each minute', 'g8b busy error t=%u s' in g8b and 'g8b busy t=%u s: switch %llu ring %llu yield %llu' in g8b
                                                             and g8b.index('g8b busy error') < g8b.index('if (t % 5u) return;')),
    ('printer: busy per connection in the status rows', ('busy %u (last at %u ms)' in g8b or (B5 and 'busy %u (last at %u ms; by method%s)' in g8b)) and 'r.busy != busyShown[i]' in g8b),
    ('-810 once, from the printed line', 'if (amethyst_g8b_devlost || !g8b_text_lost(line)) return;' in live),
    ('display: the policy only with amethyst-present', 'if(PE_parse_boot_arg_str("amethyst-present",mode,sizeof(mode))) {' in disp and 'bool presentOn=false;' in disp),
    ('display: the policy decides before the copy, not for a fallback copy', 'int wrote=presentOn && !gpuBypass && presentQueue.ready==request?1:gpuWrote(request);' in kick
                                                                            and kick.index('ngq_decide(') < kick.index('if(!wrote) {transferred=true;return;}')),
    ('display: skip retires without presenting', 'if(d==NGQ_SKIP) {dropLate(12);transferred=true;finishTransfer(request);return;}' in kick),
    ('display: pacing holds on the fence timer', 'if(d==NGQ_HOLD) {fenceTimer->setTimeoutUS(hold?hold:1);transferred=true;return;}' in kick),
    ('display: expiry drop before the CPU fallback', gpu_done.index('ngq_expired(&presentQueue,status,newer!=nullptr)') < gpu_done.index('native_legacy_gpu_fallback_observed(status);')),
    ('presenter: -810 judged after -816', log_fn.index('ngj_frozen(') < log_fn.index('ngj_devlost(')),
    ('presenter: smoothness under the gate, its own line', log_fn.index('ngj_smooth(&smoothDone') < log_fn.index('IOLockUnlock(gate);') and 'g8b3 smooth verdict=%d' in log_fn
                                                           and 'failed=ngj_smooth' not in log_fn),
    ('presenter: [g8p] row', 'ngq_row(prow,sizeof prow,seconds,&q)' in log_fn),
    ('image: mailbox first, one present mode, never immediate', ' amethyst-present=mailbox ' in base and base.count('amethyst-present=') == 1 and 'immediate' not in base),
    ('image: stage screen g8b3, 60 Hz kept, no touch-pos (cmdline <= 1000)', (' amethyst-stage=g8d2 ' if G8D2 else ' amethyst-stage=g8d ' if G8D else ' amethyst-stage=g8c ' if G8C else ' amethyst-stage=h1d ' if H1D else ' amethyst-stage=h1c ' if H1C else ' amethyst-stage=h1b ' if H1B else ' amethyst-stage=h1 ' if H1 else ' amethyst-stage=w5b ' if W5B else ' amethyst-stage=w5 ' if W5 else ' amethyst-stage=g8b5 ' if B5 else ' amethyst-stage=g8b4 ' if B4 else ' amethyst-stage=g8b3b ' if B else ' amethyst-stage=g8b3 ') in base and ' sheng-vsync=60 ' in base and ('amethyst-touch-pos' not in base if not W5B else (('amethyst-touch-pos' not in base and (' amethyst-buttons=2 ' if H1C and not H1D else ' amethyst-buttons=1 ') in base) if H1 else base.count('amethyst-touch-pos=') == 1 and ' amethyst-touch-pos=2 ' in base)
                                                                                and ' amethyst-webkit-lc=1 ' in base and 'amethyst-color' not in base)),
]
# G8b-4: the reservation became turns (NativeAdrenoTurn.h) and the default present mode fifo (§13.13): these proofs are replaced below.
B4_REPLACED = {'admit: a switch that cannot wait is busy, starvation a real error', 'admit: a done switch ends its reservation',
               'image: mailbox first, one present mode, never immediate', 'submit goes through admit (the replay keeps useVm)'}
if B4:
    PROOFS = [p for p in PROOFS if p[0] not in B4_REPLACED] + [
        ('submit goes through admit (the replay keeps useVm)', 'status=admit(vm,clock,tag,' in submit_fn and 'useVm(' not in submit_fn
                                                               and 'status=useVm(vm,clock);' in sub.split('IOReturn NativeAdrenoSubmit::recover(', 1)[1].split('\n}\n', 1)[0]),
        ('admit: a switch that cannot wait is busy, starvation a real error', 'if(status!=kIOReturnTimeout)return status;' in admit_fn
                                                                              and admit_fn.index('if(nat_tried(t,vm,after-now,after)) {') < admit_fn.index('return busy(clock,0);')
                                                                              and 'return kIOReturnTimeout;   /* starved: a real error */' in admit_fn),
        ('admit: a done switch ends its turn wait and counts its cost', 'if(!status) {nat_cost_switch(native_adreno_turn_costs,tag,nat_switched(t,vm,tag,after-now,after));return kIOReturnSuccess;}' in admit_fn),
        ('image: fifo (the default until G8c), one present mode', ' amethyst-present=fifo ' in base and base.count('amethyst-present=') == 1 and 'immediate' not in base),
    ]
for what, ok in PROOFS:
    if not ok: raise SystemExit(f'source proof failed: {what}')
print(f'PASS G8b-3 source proofs ({len(PROOFS)})', flush=True)
if B:
    vs = disp.split('    bool validateSwap(const OriginalLegacySwapRequest *request) override {', 1)[1].split('\n    }\n', 1)[0]
    gone = disp.split('    void clientGone() {', 1)[1].split('\n    }\n', 1)[0]
    expire = pres.split('void NativeGOPPresenter::expireThunk(', 1)[1].split('\n}\n', 1)[0]
    PROOFS_B = [
        ('driver: the render server never yields, counted', '!strncmp(who,"backboardd",sizeof who)' in admit_fn and 'if(admitted==NATIVE_ADRENO_ADMIT_GO_EXEMPT) {native_adreno_busy[12]=native_adreno_busy[12]+1;return kIOReturnSuccess;}' in admit_fn),
        ('driver: the render server\'s switch still bounded', 'NATIVE_ADRENO_ADMIT_GO_EXEMPT' in admit_fn and admit_fn.index('NATIVE_ADRENO_ADMIT_GO_EXEMPT') < admit_fn.index('const IOReturn status=useVm(vm,clock);') and 'return busy(clock,0);' in admit_fn),
        ('display: a full table is pruned once, then reason 6', 'native_legacy_prune_requests(validated,8,reinterpret_cast<const unsigned char *>(this)+5472,2960,gpuRequest,request);' in vs
                                                              and 'if(!pruned || !addValidated(request)){accepted=false;reason=6;}' in vs),
        ('display: every refusal goes to the bounded log', 'if(!accepted)logRefusal(request,reason,surface);' in vs and 'if(!refusalsLeft || !request)return;' in disp),
        ('display: reset clears the policy and lets a held frame go', 'presentQueue.ready=nullptr;presentQueue.held=nullptr;publishPresent();' in gone
                                                                     and 'if(transferred && !gpuRequest){transferred=false;kickSwapQueue();}' in gone and 'gpuRequest,nullptr);' in gone),
        ('display: reset on the work loop, instance cleared on stop', 'loop->runAction(action,display)' in disp and disp.count('if(native_legacy_gone_display==this)native_legacy_gone_display=nullptr;') == 2),
        ('presenter: reset after the abandoned swap is reported', 'controller->abandonSwap();native_legacy_client_gone();' in pres),
        ('presenter: busy row at an overdue swap only', 'overdue=ngs_overdue(&p->st,seq,ngsNowMs(),&a)==NGS_OK && a.x_row;' in expire and 'if(overdue && &native_adreno_busy) {' in expire
                                                       and expire.index('p->act(a);') < expire.index('if(overdue && &native_adreno_busy)')),
        ('printer: display-exempt in the minute row', 'display-exempt %llu' in g8b and '|| b[12])' in g8b),
    ]
    if B4:   # G8b-4: the display gets the next switch first instead of never yielding; the overdue row its own budget + the turns
        PROOFS_B = [p for p in PROOFS_B if p[0] not in ('driver: the render server never yields, counted', "driver: the render server's switch still bounded",
                                                         'presenter: busy row at an overdue swap only', 'printer: display-exempt in the minute row')]
    for what, ok in PROOFS_B:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print(f'PASS G8b-3b source proofs ({len(PROOFS_B)})', flush=True)
if B4:
    turn_h = (TREE / 'NativeAdrenoTurn.h').read_text()
    snap = sub.split('extern "C" int native_adreno_turn_snapshot(char *out,unsigned size,unsigned part)\n{', 1)[1].split('\n}\n', 1)[0]
    for what, ok in [
        ('driver: every user submit takes a turn (owner, display first, only the chosen waiter drains)',
         'const int turn=nat_admit(t,vm,table_vm_,tag,display,!outstanding(),now);' in admit_fn and 'if(turn==NAT_YIELD)return busy(clock,2);' in admit_fn
         and 'if(turn==NAT_WAIT)return busy(clock,12);' in admit_fn and 'if(turn==NAT_FULL)return busy(clock,15);' in admit_fn
         and admit_fn.index('if(turn==NAT_FULL)') < admit_fn.index('const IOReturn status=useVm(vm,clock);')),
        ('driver: the display flag from the process name, the tag passed', 'status=admit(vm,clock,tag,!strncmp(who,"backboardd",sizeof who));' in submit_fn),
        ('driver: the 2 s hang bound still on every busy answer', BUSY_CALL in busy_fn
                                                                  and 'if(kind<3 || (kind>=12 && kind<16))b[kind]=b[kind]+1;' in busy_fn),
        ('driver: the drain marked while it runs', admit_fn.index('native_adreno_drain[1]=now/1000;native_adreno_drain[0]=tag;') < admit_fn.index('const IOReturn status=useVm(vm,clock);')
                                                    < admit_fn.index('native_adreno_drain[0]=0;')),
        ('driver: a gone address space leaves the turns', 'nat_gone(&native_adreno_turn,vm);' in forget_fn),
        ('driver: each submit recorded for the queue snapshot and its cost', 'native_adreno_recent[slot][0]=value;native_adreno_recent[slot][1]=tag;' in submit_fn
                                                                             and 'nat_cost_submit(native_adreno_turn_costs,tag,ms);' in submit_fn
                                                                             and submit_fn.index('*fence=value;') < submit_fn.index('nat_cost_submit(')),
        ('driver: snapshot has the owner, drain, waiters, display, fences and the jobs not done', all(x in snap for x in ('turn: owner %s', 'draining for %s', ' waits %llu ms (drained %llu ms)',
                                                                                                                          "backboardd's last submit", 'fences submitted %u retired %u', 'queue: not done of the last'))),
        ('driver: busy array 16, turn constants 8 ms / 50 ms / 250 ms / 5 s', 'volatile uint64_t native_adreno_busy[16];' in sub and all(x in turn_h for x in (
            '#define NAT_QUANTUM_US 8000u', '#define NAT_FAIR_US 50000u', '#define NAT_LAPSE_US 250000u', '#define NAT_STARVE_US 5000000u'))),
        ('presenter: overdue rows their own budget of 8, after the warm-up', 'overdue=ngs_overdue(&p->st,seq,ngsNowMs(),&a)==NGS_OK && !ngs_warmup(&p->st,seq) && ngpOverdueRows<NGP_OVERDUE_ROWS;' in expire
                                                                           and '#define NGP_OVERDUE_ROWS 8u' in pres and 'a.x_row' not in expire.split('overdue=ngs_overdue', 1)[1].split(';', 1)[0]),
        ('presenter: the overdue row has the busy counts and both snapshot parts', 'overdue busy: switch %llu ring %llu yield %llu turn-wait %llu display-first %llu quantum-kept %llu' in expire
                                                                                   and 'native_adreno_turn_snapshot(line,sizeof line,part)' in expire and expire.index('p->act(a);') < expire.index('if(overdue && &native_adreno_busy)')),
        ('printer: -816 has both snapshot parts', 'native_adreno_turn_snapshot(turn, sizeof turn, part)' in g8b and g8b.index('g8b fail -816') < g8b.index('native_adreno_turn_snapshot(turn')),
        ('printer: busy row with the turn counts, switch cost per process each minute', 'turn-wait %llu display-first %llu quantum-kept %llu no-slot %llu' in g8b
                                                                                       and 'g8b switch cost t=%u s %s: switches %llu, GPU-idle wait p50<=' in g8b and 'nat_percentile(hist, 95)' in g8b),
    ]:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print('PASS G8b-4 source proofs (12)', flush=True)
if W5B:
    wp = (DEV / 'patches/xnu/amethyst-webkit-lc.patch').read_text()
    body = wp.split('\n--- a/security/mac_process.c\n', 1)[1]
    added = '\n'.join(l[1:] for l in body.splitlines() if l.startswith('+') and not l.startswith('+++'))
    fn = added.split('amethyst_webkit_lc_exempt(struct image_params *imgp)\n{', 1)[1].split('\n}\n', 1)[0]
    w3 = (KIT / 'build-gpu-w3.py').read_text()
    ctl = (DEV / 'vendor/asteroids-wifi/drivers/Ath11kWifi/src/nw_control.c').read_text()
    for what, ok in [
        ('xnu: the WebKit pass is last in the series (H1: then the halt patch), adds code only', (series_text().rstrip().endswith('\namethyst-webkit-lc.patch')
                                                                     or series_text().rstrip().endswith('\namethyst-webkit-lc.patch\namethyst-halt-root.patch')
                                                                     or series_text().rstrip().endswith('\namethyst-webkit-lc.patch\namethyst-halt-root.patch\namethyst-halt-trail.patch')
                                                                     or series_text().rstrip().endswith('\namethyst-webkit-lc.patch\namethyst-halt-root.patch\namethyst-halt-trail.patch\namethyst-halt-final.patch')
                                                                     or series_text().rstrip().endswith('\namethyst-webkit-lc.patch\namethyst-halt-root.patch\namethyst-halt-trail.patch\namethyst-halt-final.patch\namethyst-halt-rootskip.patch'))
                                                                     and not any(l.startswith('-') and not l.startswith('---') for l in body.splitlines())),
        ('xnu: only with amethyst-webkit-lc=1', 'PE_parse_boot_argn("amethyst-webkit-lc", &on, sizeof(on)) || on != 1' in fn and fn.index('"amethyst-webkit-lc"') < fn.index('vn_getpath(')),
        ('xnu: exactly the three system paths, whole-path match', added.count('"/System/Library/ExtensionKit/Extensions/') == 3 and 'WebContentExtension.appex/com.apple.WebKit.WebContent"' in added
                                                                  and 'NetworkingExtension.appex/com.apple.WebKit.Networking"' in added and 'GPUExtension.appex/com.apple.WebKit.GPU"' in added
                                                                  and 'strncmp(path, amethyst_webkit_paths[i], sizeof(path)) == 0' in fn),
        ('xnu: Apple\'s binary only: platform + static trust cache, else checked', '!csblob_get_platform_binary(blob) || query_trust_cache(kTCQueryTypeStatic, cd, &token) != KERN_SUCCESS' in fn
                                                                                 and fn.index('query_trust_cache(') < fn.rindex('return 1;') and fn.count('return 1;') == 1),
        ('xnu: called after the W4 pass, before the real check', '\tif (amethyst_wifi_lc_exempt(imgp)) {\n\t\treturn 0;\n\t}\n\tif (amethyst_webkit_lc_exempt(imgp)) {\n\t\treturn 0;\n\t}\n' in added
                                                                 or ('+\tif (amethyst_webkit_lc_exempt(imgp)) {' in body and ' \tif (amethyst_wifi_lc_exempt(imgp)) {' in body)),
        ('xnu: the first 4 passes of each logged', 'os_atomic_inc(&amethyst_webkit_lc_passed[which], relaxed) <= 4' in fn and 'w5 webkit launch constraint: %s passes' in fn),
        ('module: join trace only with AMETHYST_W5B', "if os.environ.get('AMETHYST_W5B') == '1': env['NW_EXTRA_DEFINES'] = '-DNW_JOIN_TRACE'" in w3),
        ('module: trace = numbers only, 60 s, 96 rows', 'lx_log(6, "wifi: w5 join trace +%llu ms %s op %u status %d"' in ctl and 'now - start > 60000' in ctl and '>= 96) return;' in ctl
                                                       and ctl.count('join_trace(') == 3),
    ]:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print('PASS W5 boot 2 source proofs (8)', flush=True)
if H1:
    hp = (DEV / 'patches/xnu/amethyst-halt-root.patch').read_text()
    hadd = '\n'.join(l[1:] for l in hp.splitlines() if l.startswith('+') and not l.startswith('+++'))
    hdel = [l for l in hp.splitlines() if l.startswith('-') and not l.startswith('---')]
    btn = (KIT / 'AmethystButtons.cpp').read_text()
    tb = (KIT / 'build-touch.py').read_text()
    for what, ok in [
        ('xnu: the halt patch is last in the series (H1b: then the trail)', series_text().rstrip().endswith('\namethyst-halt-root.patch' + ('\namethyst-halt-trail.patch' if H1B else '') + ('\namethyst-halt-final.patch' if H1C else '') + ('\namethyst-halt-rootskip.patch' if H1D else ''))),
        ('xnu: only "/" without MNT_ROOTFS/MNTK_SYSTEM, only in the non-system pass', 'if (uip->u_only_non_system && !(mp->mnt_flag & MNT_ROOTFS) && !(mp->mnt_kern_flag & MNTK_SYSTEM) && strcmp(mntname, "/") == 0) {' in hadd
                                                                                and 'mount_iterdrop(mp);     // VFS_ITERATE_CB_DROPREF' in hadd),
        ('xnu: the stock skip kept (one changed line: its if becomes else if)', len(hdel) == 1 and hdel[0].strip() == '-\tif (uip->u_only_non_system'
                                                                                  and '} else if (uip->u_only_non_system' in hadd),
        ('xnu: halt row + flush only with amethyst-log-preflush, before force_reboot', 'if (amethyst_preflush_on()) {' in hadd and 'amethyst_preflush((howto & RB_HALT) ? "halt" : "restart");' in hadd
                                                                                      and hp.index('amethyst_preflush((howto') < hp.index('force_reboot:')),
        ('buttons: only with amethyst-buttons=1, read-only SPMI (no write command)', ('PE_parse_boot_argn("amethyst-buttons",&enabled,sizeof enabled) && (enabled==1 || enabled==2)' if H1C else 'PE_parse_boot_argn("amethyst-buttons",&enabled,sizeof enabled) && enabled==1') in btn
                                                                                       and 'amethyst_spmi_write' not in btn and 'AmethystSpmiWrite.h' not in btn),
        ('buttons: H1 stops on the first read error / H1b on denied or 100 in a row, raw rows capped at 32', 'rawRows<32' in btn and
            (('int stop=amethyst_buttons_error(&errors,rc,status);' in btn and 'if(!stop) {IOSleep(10);continue;}' in btn and 'if(rc)break;' not in btn) if H1B else 'if(rc)break;' in btn)),
        ('buttons: in the touch archive only with AMETHYST_H1', "if os.environ.get('AMETHYST_H1') == '1':\n    SOURCES.append(KIT / 'AmethystButtons.cpp')" in tb),
    ]:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print('PASS H1 source proofs (7)', flush=True)
if H1B:
    tp = (DEV / 'patches/xnu/amethyst-halt-trail.patch').read_text()
    tadd = '\n'.join(l[1:] for l in tp.splitlines() if l.startswith('+') and not l.startswith('+++'))
    tdel = [l for l in tp.splitlines() if l.startswith('-') and not l.startswith('---')]
    steps = ['process-exit-notice', 'proc-shutdown-1', 'sync', 'root-unmount-notice', 'unmount-1', 'dext-notice', 'proc-shutdown-2', 'unmount-2', 'buffers', 'network-down']
    bl = (KIT / 'BootLog.c').read_text()
    rd_h = (KIT / 'AmethystSpmiRead.h').read_text(); wr_h = (KIT / 'AmethystSpmiWrite.h').read_text()
    for what, ok in [
        ('trail: ten reboot_kernel steps, each once', all(tadd.count(f'amethyst_halt_step("{x}", howto);') == 1 for x in steps)),
        ('trail: only with amethyst-log-preflush (both helpers check it first)', tadd.count('if (amethyst_preflush_on()) {') == 2 and 'if (amethyst_halt_on()) {' in tadd
                                                                                and 'amethyst_preflush_on() && ' not in tadd),
        ('trail: notices, platform call and return, 30 s timeout rows', all(f'amethyst_halt_platform_step("{x}"' in tadd for x in ('power-off-notices', 'platform-call', 'platform-returned', 'timeout-30s'))
                                                                          and tp.index('amethyst_halt_platform_step("timeout-30s"') < tp.index('panic("Halt/Restart Timed Out");')),
        ('trail: PSCI queries are VERSION and FEATURES only (no other function id)', 'amethyst_psci_query(0x84000000ULL, 0)' in tadd
                                                                                      and tadd.count('amethyst_psci_query(0x8400000AULL, ') == 3
                                                                                      and tadd.count('amethyst_psci_query(0x') == 4),
        ('trail: never on the panic path (panic_begin_called checked)', '!panic_begin_called && (type == kPEHaltCPU || type == kPERestartCPU || type == kPEUPSDelayHaltCPU) && amethyst_halt_on()' in tadd),
        ('trail: the platform call is unchanged (same haltRestart, result returned)', 'int amethyst_rc = gIOPlatform->haltRestart(type);' in tadd and 'return amethyst_rc;' in tadd),
        ('trail: adds code only', len(tdel) == 0),
        ('trail: no added line right after an attribute line (an __abortlike once made amethyst_preflush_on noreturn)',
            ' __abortlike\n+' not in tp and ' __abortlike\n #endif\n+' not in tp),
        ('bootlog: flush cap 24 (H1c: 48)', (('>= 48) return -4;' in bl) if H1C else ('>= 24) return -4;' in bl)) and '>= 4) return -4;' not in bl),
        ('spmi: read8 and write8 take the shared lock and release it on every exit', 'if(amethyst_spmi_lock(ctx,delay))return -16;' in rd_h and rd_h.count('amethyst_spmi_unlock();') == 1
                                                                                         and 'if (amethyst_spmi_lock(io->ctx, io->delay_us)) return AN3B_TIMEOUT;' in wr_h
                                                                                         and wr_h.count('amethyst_spmi_unlock();') == 1),
    ]:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print('PASS H1b source proofs (10)', flush=True)
    import subprocess as _sp, tempfile as _tf
    def _cbs(src_dir, out):
        _sp.run(['cc', '-Wall', '-Wextra', '-Werror', *SAN, '-I', str(src_dir), '-I', str(KIT), str(src_dir / 'check-buttons-spmi.c'), '-o', str(out)], check=True, capture_output=True, text=True)
        return _sp.run([str(out)], capture_output=True, text=True).returncode
    H1B_MUTANTS = [
        ('AmethystSpmiRead.h', 'lock not taken', 'if(amethyst_spmi_lock(ctx,delay))return -16;', ''),
        ('AmethystSpmiRead.h', 'lock not released', '    amethyst_spmi_unlock();\n    return rc;', '    return rc;'),
        ('AmethystSpmiRead.h', 'lock wait unbounded', 'i < AMETHYST_SPMI_LOCK_POLLS', 'i < 2u * AMETHYST_SPMI_LOCK_POLLS'),
        ('AmethystSpmiRead.h', 'error path skips the release', 'if(*status&14) {rc=-5;break;}', 'if(*status&14) {return -5;}'),
        ('AmethystButtons.h', 'denied does not stop', 'if(rc==-5 && (status&4))return 1;', ''),
        ('AmethystButtons.h', 'dropped stops at once', 'if(rc==-5 && (status&4))return 1;', 'if(rc==-5)return 1;'),
        ('AmethystButtons.h', 'run not reset by a good read', 'if(!rc) {e->run=0;return 0;}', 'if(!rc) {return 0;}'),
        ('AmethystButtons.h', 'run limit off by one', 'return e->run>=AMETHYST_BUTTONS_ERROR_RUN;', 'return e->run>AMETHYST_BUTTONS_ERROR_RUN;'),
    ]
    with _tf.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as _t:
        _t = Path(_t)
        if _cbs(KIT, _t / 'base'): raise SystemExit('check-buttons-spmi failed')
        caught = 0
        for i, (f, what, old, new) in enumerate(H1B_MUTANTS):
            src = (KIT / f).read_text()
            if src.count(old) != 1: raise SystemExit(f'H1b mutant "{what}": anchor found {src.count(old)} times')
            d = _t / f'm{i}'; d.mkdir()
            for h in ('AmethystSpmiRead.h', 'AmethystButtons.h', 'check-buttons-spmi.c'): (d / h).write_text((KIT / h).read_text())
            (d / f).write_text(src.replace(old, new))
            try: rc = _cbs(d, d / 'x')
            except _sp.CalledProcessError: rc = 1
            if rc == 0: raise SystemExit(f'H1b mutant SURVIVED: {what}')
            caught += 1
        print(f'PASS check-buttons-spmi (lock, error policy, filter release) + H1b mutants {caught}/{len(H1B_MUTANTS)} caught', flush=True)
if H1C:
    fp = (DEV / 'patches/xnu/amethyst-halt-final.patch').read_text()
    fadd = '\n'.join(l[1:] for l in fp.splitlines() if l.startswith('+') and not l.startswith('+++'))
    fdel = [l for l in fp.splitlines() if l.startswith('-') and not l.startswith('---')]
    hp3 = (DEV / 'patches/ShengHidInput/0003-hid-hardware-buttons-as-a-built-in-consumer-control-device.patch').read_text()
    h3add = '\n'.join(l[1:] for l in hp3.splitlines() if l.startswith('+') and not l.startswith('+++'))
    nld = (DEV / 'scripts/build-native-legacy-display.py').read_text()
    home = (DEV / 'package/AmethystHomeOnce.cpp').read_text()
    for what, ok in [
        ('final: the halt-final patch is last (H1d: then rootskip) and only touches vfs_subr.c', series_text().rstrip().endswith('\namethyst-halt-final.patch' + ('\namethyst-halt-rootskip.patch' if H1D else ''))
                                                                            and fp.count('--- a/') == 1 and '--- a/bsd/vfs/vfs_subr.c' in fp),
        ('final: rows only in the final pass, before and after dounmount, mount not read after it',
            fadd.count('if (!uip->u_only_non_system) {') == 2 and 'amethyst_halt_mount("final unmount", mp, mntname, 0);' in fadd
            and 'amethyst_halt_mount("final unmount done", NULL, mntname, error);' in fadd),
        ('final: one busy retry, only in the final pass and only with preflush on', 'if (!only_non_system && amethyst_halt_busy(ui.u_busy, sec)) {' in fadd
            and 'if (sec > 1) {' in fadd and fadd.index('if (!amethyst_preflush_on()) {\n\t\treturn 0;') < fadd.index('if (sec > 1) {')),
        ('final: adds code only', len(fdel) == 0),
        ('final: no added line right after an attribute line', '__abortlike' not in fp and '__attribute__' not in fadd),
        ('hid 0003: only with AMETHYST_H1C, its own pinned hash', "HID_H1C = os.environ.get('AMETHYST_H1C') == '1'" in nld
            and "if HID_H1C or not p.name.startswith('0003')" in nld and "HID_PATCHED_SHA256 = 'd8c842a36c1573fbce6d8a412afedc98bb4cf37fa9bf34a7cbf2eb45bf7b6cec'" in nld),
        ('hid 0003: the button device is never touch-enabled and is Built-In', 'touchEnabled=!buttonsOnly && PE_parse_boot_argn("sheng-touch-hid"' in h3add
            and 'if(buttonsOnly)setProperty("Built-In",true);' in h3add),
        ('hid 0003: one sink owner (the button device with amethyst-buttons=2)', h3add.count('(buttonsOnly || (!touchOnly && !buttonsSplit)) && &native_buttons_set_sink') == 2
            and 'buttonsSplit=PE_parse_boot_argn("amethyst-buttons",&buttonMode,sizeof(buttonMode)) && buttonMode==2;' in h3add),
        ('hid 0003: Consumer Control collection, report 4, Power / Vol+ / Vol-', '0x05,0x0c,0x09,0x01,0xa1,0x01,0x85,0x04,' in h3add
            and '0x09,0x30,0x09,0xe9,0x09,0xea,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x03,0x81,0x02,' in h3add
            and 'report[0]=4;report[1]=static_cast<unsigned char>((self->buttons>>1)&7);' in h3add),
        ('hid 0003: a second driver is wrapped only when its dispatch is the wrapped original', 'if(table[kDispatch]!=originalDispatch)return;' in h3add
            and 'if(originalDispatch){installSecond(driver);return;}' in h3add),
        ('hid 0003: keyboard rows capped at 24', 'native_hid_keyboard_rows<kKeyboardRows' in h3add and 'kKeyboardRows=24' in h3add),
        ('home: the button device only with amethyst-buttons=2 and the 0003 symbol present', '&native_hid_buttons_allocate && PE_parse_boot_argn("amethyst-buttons", &buttonMode, sizeof buttonMode) && buttonMode == 2' in home
            and 'native_hid_buttons_allocate(void) __attribute__((weak_import));' in home),
    ]:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print('PASS H1c source proofs (12)', flush=True)
if H1D:
    rp = (DEV / 'patches/xnu/amethyst-halt-rootskip.patch').read_text()
    radd = '\n'.join(l[1:] for l in rp.splitlines() if l.startswith('+') and not l.startswith('+++'))
    for what, ok in [
        ('rootskip: one file (vfs_subr.c), adds code only', rp.count('--- a/') == 1 and '--- a/bsd/vfs/vfs_subr.c' in rp
            and not [l for l in rp.splitlines() if l.startswith('-') and not l.startswith('---')]),
        ('rootskip: final pass only, MNT_ROOTFS only, iteration ref dropped', '} else if (!uip->u_only_non_system && (mp->mnt_flag & MNT_ROOTFS) && amethyst_halt_rootfs(mp, mntname)) {\n\t\tmount_iterdrop(mp);' in radd),
        ('rootskip: only with preflush on; flags logged; read-write synced and reported', 'if (!amethyst_preflush_on()) {\n\t\treturn 0;' in radd
            and 'skipped: mnt_flag 0x%x rdonly %d' in radd and 'if (!rdonly) {\n\t\tint sync_error = VFS_SYNC(mp, MNT_WAIT, vfs_context_current());' in radd
            and 'is READ-WRITE: synced (MNT_WAIT) rc %d' in radd and 'amethyst_preflush("final-root-skip");' in radd),
        ('rootskip: no attribute lines', '__abortlike' not in rp and '__attribute__' not in radd),
    ]:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print('PASS H1d source proofs (4)', flush=True)
if G8C:
    import subprocess as _sp, tempfile as _tf, shutil as _sh
    vh = (NMD / 'NativeGOPVsync.h').read_text()
    nld = (NMD / 'NativeLegacyDisplay.cpp').read_text()
    pres = (NMD / 'NativeGOPPresenter.cpp').read_text()
    probe = (DEV / 'package/AmethystDisplayOnlyProbe.cpp').read_text()
    btn = (KIT / 'AmethystButtons.cpp').read_text()
    rtc = (KIT / 'AmethystRtc.h').read_text()
    bnd = (DEV / 'scripts/build-native-legacy-display.py').read_text()
    for what, ok in [
        ('g8c: the sender gets (count, absolute time, interval) like its original caller', 'native_legacy_vsync_notify(this,vsyncCount,now,vsyncInterval);' in nld
            and '++vsyncCount;' in nld),
        ('g8c: the old argument order stays only outside G8c', nld.count('native_legacy_vsync_notify(this,now,mach_continuous_time(),vsyncInterval);') == 1
            and nld.index('#else\n        native_legacy_vsync_notify(this,now,mach_continuous_time(),vsyncInterval);') > 0),
        ('g8c: a send only with a client; the head re-read right before the call', 'if(!vsyncWanted()){' in nld and 'const int head=vsyncWanted()?1:0;' in nld),
        ('g8c: refresh published at 60 Hz only in G8c', 'if(primary && hz>=60 && hz<=240){const bool ok=native_legacy_set_refresh_properties(this);' in nld
            and 'if(primary && hz>60 && hz<=240)native_legacy_set_refresh_properties(this);' in nld),
        ('g8c: the stubs compiled out only in G8c', '#if !AMETHYST_G8C   // G8c: bound to the originals instead' in probe),
        ('g8c: the builder binds only after the proofs, -820 otherwise', "raise SystemExit(f'G8c verdict=-820: vsync binding refused: {what} (no archive, no image)')" in bnd
            and bnd.index("g8c_need(hashlib.sha256(read(G8C_SENDER, 404)).hexdigest()") < bnd.index("bindings['_native_legacy_vsync_notify'] = G8C_SENDER")),
        ('g8c: the window is fed from every offer under the gate', 'ngw_offer(&g8cWindow,ngsNowUs(),&amethyst_g8c_mark?amethyst_g8c_mark:0u);' in pres
            and pres.index('IOLockLock(gate);\n    ngi_offer(&interval,ngsNowUs());') < pres.index('ngw_offer(&g8cWindow')),
        ('g8c: one verdict line at the verdict time', 'if(seconds>=NGJ_VERDICT_S && !g8cFinal){' in pres and 'g8c verdict=%d at %u s' in pres),
        ('g8c: the mark is the first volume-up report', 'if((report&4u) && !amethyst_g8c_mark){amethyst_g8c_mark=1;' in btn),
        ('g8c: rtc under the shared lock, busy = -160', 'if (amethyst_spmi_lock(io->cookie, io->delay)) return ART_BUSY;' in rtc and 'case ART_BUSY: return -160;' in rtc),
        ('g8c: judge constants as decided', '#define NGV_RATE_MIN 59u' in vh and '#define NGV_RATE_MAX 61u' in vh and '#define NGV_REGISTER_S 300u' in vh
            and '#define NGW_P50_LO_US 15750u' in vh and '#define NGW_P50_HI_US 17750u' in vh and '#define NGW_SKIP_PERMILLE 50u' in vh),
    ]:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print('PASS G8c source proofs (11)', flush=True)
    if G8C2:
        cp = (DEV / 'patches/xnu/amethyst-ca-env.patch').read_text()
        cadd = '\n'.join(l[1:] for l in cp.splitlines() if l.startswith('+') and not l.startswith('+++'))
        for what, ok in [
            ('ca-env: one file (kern_exec.c), adds code only', cp.count('--- a/') == 1 and '--- a/bsd/kern/kern_exec.c' in cp
                and not [l for l in cp.splitlines() if l.startswith('-') and not l.startswith('---')]),
            ('ca-env: only with amethyst-ca-env=1, exact backboardd path', 'PE_parse_boot_argn("amethyst-ca-env", &amethyst_ca_env, sizeof(amethyst_ca_env)) && amethyst_ca_env == 1 &&' in cadd
                and 'strncmp(imgp->ip_strings + strlen(EXECUTABLE_KEY), amethyst_ca_path, sizeof(amethyst_ca_path)) == 0' in cadd
                and 'amethyst_ca_path[] = "/usr/libexec/backboardd";' in cadd),
            ('ca-env: exactly CA_FORCE_TIMER=1, after the user environment, accounted like an env entry', 'amethyst_ca_var[] = "CA_FORCE_TIMER=1";' in cadd
                and 'exec_add_user_string(imgp, CAST_USER_ADDR_T(amethyst_ca_var), UIO_SYSSPACE, TRUE);' in cadd
                and 'imgp->ip_argspace -= new_ptr_size; /* to hold its envv[] entry */\n\t\t\t\timgp->ip_envc++;' in cadd
                and cp.index('imgp->ip_envc++;\n \t}') < cp.index('+\t\tuint32_t amethyst_ca_env')),
            ('ca-env: one row per exec, failure fails the exec', 'amethyst-ca-env: %s gets %s rc %d (env %d)' in cadd and 'error = amethyst_ca_rc;\n\t\t\t\tgoto bad;' in cadd),
        ]:
            if not ok: raise SystemExit(f'source proof failed: {what}')
        rtcc = (KIT / 'AmethystRtc.cpp').read_text()
        for what, ok in [
            ('g8c2 image: amethyst-ca-env=1 once, amethyst-rtc folded into the offset, fifo kept', base.count(' amethyst-ca-env=1 ') == 1
                and ' amethyst-rtc=' not in base and ' amethyst-rtc-offset=' in base and ' amethyst-present=fifo ' in base),
            ('g8c2 rtc: the offset implies the reader, an explicit value wins', 'if (!PE_parse_boot_argn("amethyst-rtc", &value, sizeof value) && PE_parse_boot_arg_str("amethyst-rtc-offset", implied, sizeof implied)) value = 1;' in rtcc),
        ]:
            if not ok: raise SystemExit(f'source proof failed: {what}')
        print('PASS G8c boot 2 source proofs (6)', flush=True)
    G8C_MUTANTS = [
        ('rate floor 55', '#define NGV_RATE_MIN 59u', '#define NGV_RATE_MIN 55u'),
        ('rate ceiling 65', '#define NGV_RATE_MAX 61u', '#define NGV_RATE_MAX 65u'),
        ('no-client send not judged', 'if (!head_before_call) {++v->no_client; if (!v->verdict) v->verdict = -822;}', 'if (!head_before_call) {++v->no_client;}'),
        ('never registered not judged', 'if (seconds >= NGV_REGISTER_S && !v->ever && !v->verdict) v->verdict = -823;', ''),
        ('combined verdict passes an unused binding', '    if (!v->ever) return -823;\n', ''),
        ('long gaps count as client time', '&& now_ns - v->w_last_send_ns <= 2u * interval_ns)', ')'),
        ('window p50 upper bound 20 ms', '#define NGW_P50_HI_US 17750u', '#define NGW_P50_HI_US 20000u'),
        ('skipped limit 10%', '#define NGW_SKIP_PERMILLE 50u', '#define NGW_SKIP_PERMILLE 100u'),
        ('window never closes on time', 'if (w->state != 1 || now_us - w->start_us < NGW_SPAN_US) return 0;', 'if (w->state != 1) return 0;'),
        ('frames after 60 s counted', 'if (w->state == 1 && now_us - w->start_us <= NGW_SPAN_US) ngi_offer(&w->iv, now_us);', 'if (w->state == 1) ngi_offer(&w->iv, now_us);'),
        ('no press passes', '    if (w->state != 2) return -825;\n', ''),
        ('too few frames judged', 'if (v->n < NGW_MIN_INTERVALS) w->verdict = -825;\n    else ', ''),
    ]
    def g8c_test(text):
        with _tf.TemporaryDirectory() as t:
            for n in ('NativeGOPRow.h', 'NativeGOPSwap.h', 'NativeGOPPresent.h'):
                _sh.copy(NMD / n, Path(t) / n)
            (Path(t) / 'NativeGOPVsync.h').write_text(text)
            exe = Path(t) / 'v'
            r = _sp.run(['cc', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-I', t, str(NMD / 'Test/check-gop-vsync.c'), '-o', str(exe)], capture_output=True, text=True)
            if r.returncode: return 'build-fail: ' + r.stderr[-300:]
            r = _sp.run([str(exe)], capture_output=True, text=True)
            return 'pass' if r.returncode == 0 and 'PASS check-gop-vsync' in r.stdout else 'fail'
    base = g8c_test(vh)
    if base != 'pass': raise SystemExit(f'check-gop-vsync: {base}')
    caught = 0
    for name, a, b in G8C_MUTANTS:
        if vh.count(a) != 1: raise SystemExit(f'G8c mutant {name}: expected one "{a}"')
        if g8c_test(vh.replace(a, b)) == 'pass': raise SystemExit(f'G8c mutant SURVIVED: {name}')
        caught += 1
    print(f'PASS check-gop-vsync + G8c mutants {caught}/{len(G8C_MUTANTS)} caught', flush=True)
    if LANE == 'checks':   # one after the other: build-gpu-g7d3.py, at the end of this chain, always runs it (owner 2027-01-01: once, it took 40 s twice)
        r = _sp.run([sys.executable, str(KIT / 'check-rtc.py')], capture_output=True, text=True)
        if r.returncode or 'PASS check-rtc' not in r.stdout: raise SystemExit('check-rtc failed:\n' + r.stdout[-800:] + r.stderr[-800:])
        print(r.stdout.strip().splitlines()[-1], flush=True)
if B5:
    xp = (DEV / 'patches/xnu/amethyst-thread-dump.patch').read_text()
    added = '\n'.join(l[1:] for l in xp.splitlines() if l.startswith('+') and not l.startswith('+++'))
    sl = (TREE / 'NativeAdrenoStatusLog.h').read_text()
    for what, ok in [
        ('xnu: the thread dump patch is in the series, last (W5 boot 2: then the WebKit pass)', series_text().rstrip().endswith('amethyst-thread-dump.patch')
                                                                                               or series_text().rstrip().endswith('amethyst-thread-dump.patch\namethyst-webkit-lc.patch')
                                                                                               or series_text().rstrip().endswith('amethyst-thread-dump.patch\namethyst-webkit-lc.patch\namethyst-halt-root.patch')
                                                                                               or series_text().rstrip().endswith('amethyst-thread-dump.patch\namethyst-webkit-lc.patch\namethyst-halt-root.patch\namethyst-halt-trail.patch')
                                                                                               or series_text().rstrip().endswith('amethyst-thread-dump.patch\namethyst-webkit-lc.patch\namethyst-halt-root.patch\namethyst-halt-trail.patch\namethyst-halt-final.patch')
                                                                                               or series_text().rstrip().endswith('amethyst-thread-dump.patch\namethyst-webkit-lc.patch\namethyst-halt-root.patch\namethyst-halt-trail.patch\namethyst-halt-final.patch\namethyst-halt-rootskip.patch')),
        ('xnu: the dump only adds code to task.c, one dump at a time', xp.startswith('--- a/osfmk/kern/task.c\n+++ b/osfmk/kern/task.c\n') and not any(l.startswith('-') and not l.startswith('---') for l in xp.splitlines())
                                                                         and 'os_atomic_cmpxchg(&busy, 0, 1, acquire)' in added and added.count('os_atomic_store(&busy, 0, release);') == 2),
        ('xnu: reads only (no suspend, no state write, no signal)', not any(x in added for x in ('thread_suspend', 'task_suspend', 'thread_set_state', 'set_saved_state', 'psignal', 'thread_abort', 'vm_map_write_user'))),
        ('xnu: threads copied under the task lock, user memory read after it', added.index('task_lock(found);') < added.index('task_unlock(found);') < added.index('vm_map_read_user(')
                                                                               and 'AMETHYST_TD_THREADS' in added and 'AMETHYST_TD_FRAMES 6' in added),
        ('xnu: references dropped', 'vm_map_deallocate(map);' in added and 'task_deallocate(found);' in added and 'vm_shared_region_deallocate(sr);' in added),
        ('driver: busy by method and the latest method recorded on every call', 'r->last_call_selector = selector;' in sl and '#define NASL_BUSY_METHODS 4u' in sl),
        ('driver: the snapshot waits out a held driver lock (20 x 1 ms)', 'detail[2]==1 && tries<20) {IOSleep(1);++tries;}' in snap or 'detail[2]==1 && tries<20) {IOSleep(1);++tries;}' in sub),
        ('presenter: counts overdue rows for the dump, no own fence read', 'if(overdue)native_gop_overdue_rows=native_gop_overdue_rows+1;' in pres and 'native_adreno_fences(&submitted,&retired)' not in expire),
        ('printer: -816 dumps backboardd and SpringBoard after the snapshot', g8b.index('native_adreno_turn_snapshot(turn') < g8b.index('g8bDump("backboardd", "-816");') < g8b.index('g8bDump("SpringBoard", "-816");')),
        ('printer: a new overdue row dumps backboardd; silence dumps backboardd/SpringBoard', 'if (overdue != overdueSeen) {overdueSeen = overdue; g8bDump("backboardd", "overdue swap");}' in g8b
                                                                                               and 'g8bs_step(&silent[k], calls, last, now_ms, presses)' in g8b and 'g8bDump(who[k], "silent 5 s");' in g8b),
        ('printer: 10 dumps per boot, weak dump', '#define G8B_DUMPS_MAX 10u' in live and 'amethyst_threads_dump(const char *name, const char *why) __attribute__((weak));' in live
                                                   and 'if (!&amethyst_threads_dump || g8bDumps >= G8B_DUMPS_MAX) return;' in live),
        ('printer: busy by method in the status and frozen rows', live.count('g8bBusyMethods(r, methods, sizeof methods);') == 2),
    ]:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print('PASS G8b-5 source proofs (12)', flush=True)

if G8D:
    import subprocess as _sp, tempfile as _tf, shutil as _sh
    nld = (NMD / 'NativeLegacyDisplay.cpp').read_text()
    pres = (NMD / 'NativeGOPPresenter.cpp').read_text()
    wire = (NMD / 'NativeGOPWire.h').read_text()
    dmg = (NMD / 'NativeGOPDamage.h').read_text()
    cx = (KIT / 'AmethystGpuCxProbe.cpp').read_text()
    g4f = (KIT / 'AmethystGpuG4f.h').read_text()
    g5h = (KIT / 'AmethystGpuG5.h').read_text()
    g7d = (KIT / 'AmethystGpuG7d.h').read_text()
    pkg = (DEV / 'package/AsteroidsMetalPlugin.mm').read_text()
    survey = (DEV / 'package/AmethystG8dSurvey.cpp').read_text()
    bnd = (DEV / 'scripts/build-native-legacy-display.py').read_text()
    hold = cx.split('unsigned g7iHold() {', 1)[1].split('\n}\n', 1)[0]
    raise_fn = cx.split('static void g8dRaise(unsigned t, bool eligible, const char *a, const char *b) {', 1)[1].split('\n}\n', 1)[0]
    complete_fn = pres.split('IOReturn NativeGOPPresenter::completeSwap(uint64_t sequence,int status,uint32_t timing,const NGPComplete2 *report) {', 1)[1].split('\n}\n', 1)[0]
    kick = nld.split('    void kickOnce() {', 1)[1].split('\n    }\n', 1)[0]
    # The bandwidth row the raise votes is row 7 of the phone's acknowledged table (words 87..89).
    tbl = [int(x, 16) for x in re.findall(r'0x([0-9a-f]{8})u', (KIT / 'AmethystGpuG4fBwTable.h').read_text())]
    row7 = '{0x%08xu, 0x%08xu, 0x%08xu}' % tuple(tbl[87:90])
    for what, ok in [
        ('wire: the larger records only in the G8d archive', '#define G8D_WIRE 1' in pres and '#define G8D_WIRE 0' in pres
            and '!(G8D_WIRE && outSize==sizeof(NGPSwap2))' in pres and '!(G8D_WIRE && inSize==sizeof(NGPComplete2))' in pres
            and 'static_assert(sizeof(struct NGPSwap2)==64 && sizeof(struct NGPComplete2)==32' in wire),
        ('display: both unshown retirements carry their change', kick.count('G8D_SKIPPED(request);') == 2
            and 'if(d==NGQ_SKIP)G8D_SKIPPED(request);' in kick and kick.index('if(d==NGQ_SKIP)G8D_SKIPPED(request);') < kick.index('if(d==NGQ_SKIP) {dropLate(12);')),
        ('display: the request is named right before the offer', 'if(!gpuBypass)G8D_NEXT(request);\n        if(!gpuBypass && native_legacy_gpu_offer(this,' in nld),
        ('display: every CPU-written frame is whole (late copy, blank fill, CPU copy)', nld.count('++copiesDone;G8D_WHOLE();') == 3
            and nld.count('++copiesDone;') == 3 + nld.count('keepShown(surface);++copiesDone;return true;')   # g9a-nm-fix-1: a frame kept back is counted, not drawn
            and len(re.findall(r'holdsBack\((?!OSObject)[^{]*\{G8D_WHOLE\(\);', nld)) == len(re.findall(r'holdsBack\((?!OSObject)', nld))),
        ('display: the hooks are no-ops outside G8d', '#define G8D_SKIPPED(r) ((void)0)' in nld and '#define G8D_WHOLE() ((void)0)' in nld and '#define G8D_NEXT(r) ((void)0)' in nld),
        ('presenter: the report decides only a pending, on-time swap', 'if(rc==NGS_OK)ngd_done(&g8dDamage,!status,!a.notify,report!=nullptr,' in complete_fn),
        ('presenter: on by default, amethyst-damage=0 turns it off', 'amethyst-damage' in pres and 'ngd_init(&g8dDamage,on==1,' in pres),
        ('presenter: [g8k] printed from row 63 only when it is a [g8k] row', 'if(!strncmp(krow,"[g8k] ",6))IOLog(' in pres and 'native_adreno_metal_rows[63]' in pres),
        ('presenter: the survey after the row, outside the gate', 'p->logRow(seconds,gpuFaults,gpuStuck);\n#if AMETHYST_G8D\n    amethyst_g8d_survey(seconds);' in pres),
        ('damage: constants as decided (shadow every 4, trust after 100, audit every 60)', '#define NGD_SHADOW_EVERY 4u' in dmg and '#define NGD_PROVE 100u' in dmg
            and '#define NGD_AUDIT_EVERY 60u' in dmg),
        ('bw: the raised entry = perf 6 with row 7 of the phone table', f'static const struct ag4f_level ag4f_raised = {{6u, 7u, 763000u, 0x1000706u, 0xfffc7ffu, {row7}}};' in g4f
            and '#define AG4F_RAISED 7u' in g4f and '#define AG4F_LEVELS 3u' in g4f),
        ('bw: the guard passes the raised packet only under the raised arming', 'if (g->revote_level == AG4F_RAISED)' in g5h
            and g5h.index('if (g->revote_level == AG4F_RAISED)') < g5h.index('if (g->revote_level >= AG4F_LEVELS) return 4;')),
        ('bw: once, at 300 s, g8d stages only, eligible = 763 MHz row 5, open, temps good, not throttled', '#define AG8D_RAISE_AT 300u' in cx
            and 'if (g8dStage() && s.seconds == AG8D_RAISE_AT)' in hold
            and '!l.closed && heat == AG7D_RUNNING && !s.bad_run && thermal.on && !thermal.throttled && !thermal.limited && gAgLevel == &ag4f_levels[AGT_TOP_LEVEL]' in hold),
        ('bw: a refused raise re-votes row 5 and says so', 'const bool back = g7eVote(AGT_TOP_LEVEL);' in raise_fn and 'REFUSED' in raise_fn
            and raise_fn.index('if (g7eVote(AG4F_RAISED)) {') < raise_fn.index('const bool back = g7eVote(AGT_TOP_LEVEL);')),
        ('bw: the thermal guard stays; its return goes back to the raised entry', 'g7eVote(level == AGT_TOP_LEVEL && gG8dRaised ? AG4F_RAISED : level)' in hold
            and 'gAgLevel = gG8dRaised ? &ag4f_raised : &ag4f_levels[AGT_TOP_LEVEL];' in hold and 'gAgLevel = &ag4f_levels[AGT_LOW_LEVEL];' in hold),
        ('bw: [g8y] bw row every 60 s with temperatures', 'if (g8dStage() && !(s.seconds % 60u)) {' in hold and '[g8y] bw t=%u s level %u kHz bw %u raise %u climb %u temps' in hold),
        ('add-on: one more file only on amethyst-stage=g8d* (the export marker; G8d boot 2: any case, ags_stage_is)', 'if (ags_stage_is(gAgStage, "g8d")) t.expected += AG7H_FILES_G8D;' in cx and '#define AG7H_FILES_G8D 1' in g7d),
        # G8d boot 2 (g8d2-plugin.patch): the export time comes from the marker's "at=<s>" (60-7200, else 540 s), the primer stops 10 s before
        ('plugin: primer at 30 s, export at the marker time (default 540 s), primer stops 10 s before, only with the marker',
            'prime::run((id<MTLDevice>)device, gCacheDirectory, 30,' in pkg and 'static uint64_t exportAtMs = 540000;' in pkg
            and 'if (at >= 60 && at <= 7200) exportAtMs = (uint64_t)at * 1000;' in pkg
            and 'prime::gStopMs.store(exportAtMs - 10000, std::memory_order_relaxed);' in pkg and '< exportAtMs;) sleep(' in pkg
            and pkg.index('if (requestedPath("NativeAdrenoMetal.cacheexport", exportPath, sizeof exportPath)) {') < pkg.index('prime::gStopMs.store(exportAtMs')),
        ('plugin: [g8k] in row 63, blur rows stop at 62', 'g->mark(0xC000u | 63);' in pkg and 'for (unsigned i = 0; i < n && 48 + i < 63; ++i) {' in pkg),
        ('survey: reads only (every device pointer const volatile), G8d archive only', survey.count('volatile uint32_t') == survey.count('const volatile uint32_t')
            and "if G8D:\n    compile_cpp(survey, OUT / 'AmethystG8dSurvey.o')" in bnd and "require(simports <= sallowed," in bnd),
    ]:
        if not ok: raise SystemExit(f'source proof failed: {what}')
    print('PASS G8d source proofs (20)', flush=True)
    if G8D2:
        panel = (KIT / 'AmethystPanel.cpp').read_text()
        blight = (KIT / 'AmethystBacklight.cpp').read_text()
        live = (KIT / 'AmethystGpuLive.cpp').read_text()
        bl = (KIT / 'BootLog.c').read_text()
        tb = (KIT / 'build-touch.py').read_text()
        lw = (KIT / 'AmethystLookupWatch.c').read_text()
        lwp = (DEV / 'patches/xnu/amethyst-lookup-watch.patch').read_text()
        lwadd = '\n'.join(l[1:] for l in lwp.splitlines() if l.startswith('+') and not l.startswith('+++'))
        climb_fn = cx.split('static void g8d2Climb(unsigned t, bool eligible, const char *a, const char *b) {', 1)[1].split('\n}\n', 1)[0]
        work = panel.split('void displayWork(thread_call_param_t, thread_call_param_t) {', 1)[1].split('\n}\n', 1)[0]
        for what, ok in [
            ('stage: case-insensitive prefix compare (boot 1: G8D vs g8d)', 'static bool g8dStage() {return ags_stage_is(gAgStage, "g8d");}' in cx),
            ('lock: slot 229 owned only in G8D2, its override calls original 229 only after asking the panel',
                "named[229] = ' virtual IOReturn requestPowerChange(uint64_t,void *);\\n'" in bnd and "([229] if G8D2 else [])" in bnd
                and "require(power == [229]," in bnd and nld.index('if(amethyst_panel_display)amethyst_panel_display(state?1:0);')
                < nld.index('const IOReturn status=IOMobileFramebufferLegacy::requestPowerChange(state,argument);')),
            ('lock: off = 28 checked before 10; a failed 28 sends nothing more and leaves the panel lit',
                'const int rc28 = dcsShort(0x28);' in work and 'if (!rc28) {rc10 = dcsShort(0x10); IOSleep(120);}' in work
                and 'if (rc28) {IOLockUnlock(gLock); break;}' in work and 'if (!rc28) gAwake = 0;' in work),
            ('lock: on = 11, 120 ms, 29; retried once after 50 ms, never looped; levels resume either way',
                'int rc = wakeOnce();' in work and 'if (rc) {IOSleep(50); rc = wakeOnce();}' in work and 'gAwake = 1;' in work
                and 'const int rc11 = dcsShort(0x11);' in panel and 'IOSleep(120);\n    const int rc29 = dcsShort(0x29);' in panel),
            ('panel: writes only after the DSI0 snapshot looks like the boot loader left it (else read only)',
                'const bool sane = hw && hw != 0xffffffffu && (ctrl & 3u) == 3u && (av >> 16) > (av & 0xffffu);' in panel and 'if (!sane) {fail(2, -95); return;}' in panel
                and panel.index('if (!sane) {fail(2, -95); return;}') < panel.index('if (mode == 1) return;')),
            ('brightness: level 0 is the minimum, never off; no level is sent while the display is off',
                'amethyst_panel_level(value ? value : 8);' in blight and 'amethyst_panel_power' not in blight and 'if (!gAwake) return 0;' in panel),
            ('panel: in the touch archive only with AMETHYST_G8D2, started only by amethyst-stage=g8d2 (mode 3)',
                "if G8D2:\n    SOURCES.append(KIT / 'AmethystPanel.cpp')" in tb and 'if (ags_stage_is(gAgStage, "g8d2")) {' in cx
                and 'if (&amethyst_panel_start_mode) amethyst_panel_start_mode(3);' in cx),
            ('judges: -816 and silent rest while the display is off; the screen line too',
                # gr2: two rules side by side (old and new arming); the rest starts both over
                ('const int fired = displayOff() ? (g8bf_pair_rest(&freeze), 0)' in live and live.count('g8bf_pair(&freeze') == 1 and ': g8bf_pair(&freeze, newRule, t, finished,' in live
                 and 'memset(&p->old_rule, 0, sizeof p->old_rule); memset(&p->new_rule, 0, sizeof p->new_rule);' in (KIT / 'AmethystG8bWatch.h').read_text()
                 if os.environ.get('AMETHYST_GR2') == '1' else 'if (displayOff()) freeze = G8bFreeze{};' in live) and 'if (displayOff()) {const uint32_t d = silent[k].dumps;' in live
                and 'const bool displayLit = !&native_legacy_display_power_state || native_legacy_display_power_state;' in cx),
            ('climb: 895 MHz = perf 7 vote 01400907 dep 0fffc9ff with the raised row 7, its own packet check',
                'static const struct ag4f_level ag4f_climb = {7u, 7u, 895000u, 0x01400907u, 0x0fffc9ffu, ' + row7 + '};' in g4f
                and 'if (g->revote_level == AG4F_CLIMB)' in g5h),
            ('climb: once at 360 s, only after the acked raise at the raised entry; refused = re-vote 763 bw 7',
                '#define AG8D2_CLIMB_AT 360u' in cx and 'g8d2Climb(s.seconds, gG8dRaise == 1 && !l.closed' in hold and 'gAgLevel == &ag4f_raised, a, b);' in hold
                and 'const bool back = g7eVote(AG4F_RAISED);' in climb_fn),
            ('export: refusals logged with their code; crash/GPU rounds in the upper half, never owning; flush header has the export',
                'return status ? export_refuse(status, generation, offset, total) : 0;' in bl and 'base = gpu ? half :' in bl
                and 'if (!gpu) diag_owned = half != 0;' in bl and bl.count('h.export_generation = export_ready;') == 2 and 'why=%x' in bl),
            ('lookup watch: namei hands only ENOENT/EACCES/EPERM, before the path is freed; the watch is off unless the stage sets it',
                'if ((error == ENOENT || error == EACCES || error == EPERM) && cnp->cn_pnbuf) {' in lwadd
                and '__attribute__((weak)) void\namethyst_lookup_failed(const char *path __unused, int error __unused)\n{\n}' in lwadd
                and lwp.index('amethyst_lookup_failed(cnp->cn_pnbuf, error);') < lwp.index('zfree(ZV_NAMEI, cnp->cn_pnbuf);')
                and 'if (!amethyst_lookup_watch_on || !path) return;' in lw and 'IOMalloc' not in lw and 'IOSleep' not in lw and 'Lock' not in lw),
        ]:
            if not ok: raise SystemExit(f'source proof failed: {what}')
        print('PASS G8d boot 2 source proofs (12)', flush=True)

    def host(label, src, hdr_name, hdr_text, extra_inc, compiler, std, want):
        with _tf.TemporaryDirectory() as t:
            (Path(t) / hdr_name).write_text(hdr_text)
            _sh.copy(src, Path(t) / src.name)   # a quoted include searches the test's own directory first: the test sits beside the (mutated) header
            exe = Path(t) / 'x'
            r = _sp.run([compiler, '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', *std, *SAN,   # a mutant may leave a parameter unused
                         '-I', t, *[a for i in extra_inc for a in ('-I', str(i))], str(Path(t) / src.name), '-o', str(exe)],
                        capture_output=True, text=True)
            if r.returncode: return 'build-fail: ' + r.stderr[-400:]
            r = _sp.run([str(exe)], capture_output=True, text=True, timeout=120)
            return 'pass' if r.returncode == 0 and want in r.stdout else 'fail'

    def mutate(label, src, hdr_name, hdr_text, extra_inc, compiler, std, want, mutants):
        base = host(label, src, hdr_name, hdr_text, extra_inc, compiler, std, want)
        if base != 'pass': raise SystemExit(f'{label}: {base}')
        for name, a, b in mutants:
            if hdr_text.count(a) != 1: raise SystemExit(f'{label} mutant {name}: expected one "{a}"')
            r = host(label, src, hdr_name, hdr_text.replace(a, b), extra_inc, compiler, std, want)
            if r == 'pass': raise SystemExit(f'{label} mutant SURVIVED: {name}')
            if r.startswith('build-fail'): raise SystemExit(f'{label} mutant {name} does not compile (proves nothing): {r}')
        print(f'PASS {label} + mutants {len(mutants)}/{len(mutants)} caught', flush=True)

    mutate('check-gop-damage', NMD / 'Test/check-gop-damage.c', 'NativeGOPDamage.h', dmg, [NMD], 'c++', ['-x', 'c++'], 'PASS check-gop-damage', [
        ('flag 1 not required', '    if (flag != 1) return NGD_HINT_BAD;\n', ''),
        ('rect past the right edge accepted', 'w > width - x || ', ''),
        ('rect past the bottom accepted', ' || h > height - y) return NGD_HINT_BAD;', ') return NGD_HINT_BAD;'),
        ('a skipped frame without a hint not whole', 'if (hint != NGD_HINT_OK) d->carry_full = 1; else ngd_union(&d->carry, band);', 'if (hint == NGD_HINT_OK) ngd_union(&d->carry, band);'),
        ('carry dropped from the offer', '    NgdBand u = d->carry;\n', '    NgdBand u = {0, 0};\n'),
        ('a forced frame not whole', 'int whole = d->carry_full || d->force_full || hint != NGD_HINT_OK;', 'int whole = d->carry_full || hint != NGD_HINT_OK;'),
        ('shadow copies bands', '        if (!whole && d->audit_due >= NGD_SHADOW_EVERY) {', '        if (!whole) {o.mode = NGPD_BAND; o.y0 = u.y0; o.y1 = u.y1;}\n        if (!whole && d->audit_due >= NGD_SHADOW_EVERY) {'),
        ('trusted never audits', '        if (d->audit_due >= NGD_AUDIT_EVERY) {', '        if (0) {'),
        ('a late copy not forced whole', '    if (!ok || late) {d->force_full = 1; d->carry_full = 1; ++d->late_full; return;}', '    if (!ok || late < 0) {d->force_full = 1; d->carry_full = 1; ++d->late_full; return;}'),
        ('a miss does not distrust', '        if (d->state == NGD_SHADOW || d->state == NGD_TRUSTED) {d->state = NGD_DISTRUSTED; d->distrusted_at = d->offers;}', ''),
        ('an empty audit proves', '    if (!audited) return;   // nothing compared (the band covered every sampled row): proves nothing\n', ''),
        ('trusted after 10', '#define NGD_PROVE 100u', '#define NGD_PROVE 10u'),
        ('a client without G8d counted as its claim', '    if (!have) {mode = NGPD_FULL; kib = (uint32_t)ngd_frame_kib(d); audited = misses = 0;}\n', ''),
    ])
    import importlib.util as _iu
    _spec = _iu.spec_from_file_location('plugin_overlay', DEV / 'scripts/plugin_overlay.py'); _po = _iu.module_from_spec(_spec); _spec.loader.exec_module(_po)
    with _tf.TemporaryDirectory() as ovt:
        ov = Path(ovt) / 'overlay'   # plugin_overlay.overlay makes the directory itself
        _po.overlay(PROJECT / 'UniXNU', ov)
        am = ov / 'drivers/AdrenoMetal'
        gsd = (am / 'GpuScanoutDamage.h').read_text()
        cli = (am / 'GpuScanoutClient.h').read_text(); gsp = (am / 'GpuScanoutPresenter.h').read_text(); prm = (am / 'PrimeShaders.h').read_text()
        pw = (ov / 'drivers/GopFramebuffer/NativeGOPWire.h').read_text()
        kw = wire[wire.index('// G8d (UniXNU-amethyst PLAN-gpu-G8.md §13.27)'):wire.index('"G8d hand-off records");')]
        for what, ok in [
            ('plugin wire = kernel wire (G8d block)', kw in pw),
            ('plugin: the larger records first, the G8b ones after a BadArgument', 'if (wide_ && (unsigned)status == 0xe00002c2u /* kIOReturnBadArgument */) {wide_ = false;' in cli),
            ('plugin: NONE copies nothing, BAND only when the aligned band exists, else whole', 'gpudamage::alignBand(wide.y0, wide.y1, swap.height, (size_t)swap.stride, scanout_.stride, &bandY0, &bandY1)' in cli
                and '} else r = presenter_->present(frame);' in cli),
            ('plugin: the audit reads before the copy', cli.index('audit = gpudamage::audit(') < cli.index('r = presenter_->present(frame, bandY0, bandY1);')),
            ('plugin: band copies use row offsets in both buffers', '[encoder setBuffer:source offset:sourceAt atIndex:0];' in gsp and '[encoder setBuffer:target_ offset:targetAt atIndex:1];' in gsp),
            ('plugin: rows written only after a completed command buffer', gsp.count('rowsWritten = rows;') == 2 and gsp.count('if (commands.status != MTLCommandBufferStatusCompleted) return kGpuFailed;') == 3),
            ('primer: UI libraries first, the list order kept, stops for the export', 'std::stable_partition(list.begin(), list.end(), uiLibrary);' in prm and 'if (stopped()) {native_prime_compiling = 0; break;}' in prm),
        ]:
            if not ok: raise SystemExit(f'source proof failed: {what}')
        print('PASS G8d plugin overlay proofs (7)', flush=True)
        mutate('check-g8d-plugin', KIT / 'check-g8d-plugin.cpp', 'GpuScanoutDamage.h', gsd, [], 'c++', ['-std=c++17'], 'PASS check-g8d-plugin', [
            ('alignment 64', 'constexpr size_t kOffsetAlign = 256;', 'constexpr size_t kOffsetAlign = 64;'),
            ('only the frame offset aligned', ' && ((uint64_t)y * scanoutStride) % kOffsetAlign == 0) break;', ') break;'),
            ('band end not clamped', '    if (y1 > height) y1 = height;\n', ''),
            ('empty band accepted', 'if (y0 >= y1 || !frameStride || !scanoutStride) return false;', 'if (!frameStride || !scanoutStride) return false;'),
            ('audit inside the band', '        if (y >= y0 && y < y1) continue;\n', ''),
            ('alpha compared', 'if ((s[x] ^ f[x]) & 0x00ffffffu) ++a.misses;', 'if (s[x] ^ f[x]) ++a.misses;'),
            ('phase moves rows only', 'col0 = (phase / kSampleStep + phase * 7u + 3u) % kSampleStep;', 'col0 = (phase * 7u + 3u) % kSampleStep;'),
            ('narrow stride read', ' || scanoutStride < (size_t)width * 4', ''),
        ])
    GPU_INC = [PROJECT / '.scratch/sm7635-reference/kits/Sm7635Platform', PROJECT / '.scratch/gmu-gen/build/sheng-gmu', DEV / 'kits/AdrenoFirmware', KIT]
    mutate('check-gpu-thermal (G8d raised entry)', KIT / 'check-gpu-thermal.c', 'AmethystGpuG5.h', g5h, GPU_INC, 'cc', ['-DSHENG_GMU_HOST_TEST=1', '-Wno-unused-function', '-Wno-unused-parameter',
        '-Wno-unused-variable', '-Wno-sign-compare'], 'PASS check-gpu-thermal', [
        ('raised arming passes any packet', '        return (w0 & 0xfffffu) != (AG4F_VOTE_HEADER & 0xfffffu) || w1 != AG4F_VOTE_ACK_TYPE || w2 != ag4f_raised.perf || w3 != ag4f_raised.bw ? 3 : 0;',
         '        return 0;'),
        ('raised arming checks bandwidth only', ' || w2 != ag4f_raised.perf || w3 != ag4f_raised.bw ? 3 : 0;', ' || w3 != ag4f_raised.bw ? 3 : 0;'),
        ('raised arming not recognised', '    if (g->revote_level == AG4F_RAISED)   // G8d: the raised bandwidth\'s packet, exactly\n', '    if (0)\n'),
    ])

# 5
if LANE == 'checks': print('PASS G8b-3 checks (the build half goes on by itself)', flush=True); sys.exit(0)
hand_over()
