#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""W4 (PLAN-wifi.md sections 40-42, owner decisions W4-1..6): amethyst-wifi=7 = W3's path to the self-test scan, then AmethystWifiW4.cpp:
WifiNet's classes registered late and en0 started with the device tree's derived address, the module's control socket
org.unixnu.wifi.control (root, one client), the launch service AppleBCMWLANCoreFirmwareLoader (launchd's com.apple.wifiFirmwareLoader job
starts /usr/libexec/wifiFirmwareLoader = the supplicant from the add-on's wifi-bin), and the judge: connected and held 300 s.
Gate, in order:
 1. check-wifi-w4.c (judge, link edges, address checks, wlan_mac.bin text; ASan/UBSan) and its mutants;
 2. check-wifinet-w4.cpp: WifiNet.cpp's request table (the pinned fork source, W4 macros) on a fake module, with the passphrase canary and
    fuzzed SSIDs/BSSIDs searched in every log line; and its mutants (leaks and refusals injected into WifiNet.cpp itself);
 3. the W4 source proofs (glue, WifiNet, the module's password path, the kernel patch, the device tree);
 4. W3's gate (build-gpu-w3.py) with AMETHYST_W4=1 into touch-build-w4 (the GPU archive is W3's, gpu-w3-build);
 5. the W4 object facts and link check (every import of the W4 glue and WifiNet is the kernel's or the archive's)."""
import os, re, subprocess, sys, tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
DEV = KIT.parents[1]
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
TOUCH_OUT = 'touch-build-w4'
FORK = DEV / 'vendor/asteroids-wifi'
WIFINET = FORK / 'package/WifiNet.cpp'
NW_INCLUDE = FORK / 'drivers/Ath11kWifi/include'
WIFINET_DEFS = ['-DNW_LOG_HASHED', '-DNW_NO_AUTOJOIN', '-DNW_REQUEST_LOG_LIMIT=64', '-DNW_NETWORK_CONTROLLER_SHELL']
# W5 (PLAN-wifi.md 45-46; AMETHYST_W5=1, fork amethyst-w5): WifiNet's layer log (DNS, TCP connects, QUIC, ICMP, fragments, ARP replies, request
# results, link events, scan times), private addresses shown, public ones hashed, names never read.
W5 = os.environ.get('AMETHYST_W5') == '1'
if W5: WIFINET_DEFS = WIFINET_DEFS + ['-DNW_LAYER_LOG']
KERNEL = DEV.parent / 'UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/mach.development.bcm2837.unstripped'

W4_MUTANTS = [
    ('no supplicant timeout', 'return now - p->launch_at >= AW4_CLIENT_MS ? AW4_E_NO_CLIENT : 0;', 'return 0;'),
    ('supplicant wait 12 s', '#define AW4_CLIENT_MS 120000u', '#define AW4_CLIENT_MS 12000u'),
    ('no join timeout', 'return now - p->client_at >= AW4_JOIN_WAIT_MS ? AW4_E_NO_JOIN : 0;', 'return 0;'),
    ('no connect timeout', 'return now - p->join_at >= AW4_CONNECT_MS ? AW4_E_CONNECT : 0;', 'return 0;'),
    ('hold 30 s', '#define AW4_HOLD_MS 300000u', '#define AW4_HOLD_MS 30000u'),
    ('no hold', 'if (p->up_since) return now - p->up_since >= AW4_HOLD_MS ? 1 : 0;', 'if (p->up_since) return 1;'),
    ('hold one ms early', 'now - p->up_since >= AW4_HOLD_MS', 'now - p->up_since + 1 >= AW4_HOLD_MS'),
    ('drops unlimited', '    if (p->drops > AW4_DROPS_MAX) return AW4_E_DROPS;\n', ''),
    ('drops off by one', 'if (p->drops > AW4_DROPS_MAX)', 'if (p->drops >= AW4_DROPS_MAX)'),
    ('fatal ignored', '    if (p->fatal) return -650;\n', ''),
    ('SMMU fault ignored', '    if (p->gfsr) return -651;\n', ''),
    ('link down ignored', '    if (p->link_down) return -652;\n', ''),
    ('en0 failure ignored', '    if (p->net_rc) return p->net_rc;\n', ''),
    ('control failure ignored', '    if (p->control_rc) return p->control_rc;\n', ''),
    ('launch failure ignored', '    if (p->launch_rc) return p->launch_rc;\n', ''),
    ('keys state counts as up', 'const int up = state == AW4_STA_UP;', 'const int up = state >= AW4_STA_UP - 1;'),
    ('staying up restarts the hold', 'if (up && !p->up_since) {', 'if (up) {'),
    ('drop not counted', '{p->up_since = 0; ++p->drops; p->join_at', '{p->up_since = 0; p->join_at'),
    ('drop keeps the old connect timer', '++p->drops; p->join_at = now ? now : 1;}', '++p->drops;}'),
    ('join keeps the old timer', 'static inline void aw4_join(struct Aw4Progress *p, uint64_t now) {p->join_at = now ? now : 1; ++p->joins;}',
     'static inline void aw4_join(struct Aw4Progress *p, uint64_t now) {if (!p->join_at) p->join_at = now ? now : 1; ++p->joins;}'),
    ('zero time rise lost', '{p->up_since = now ? now : 1; ++p->ups;}', '{p->up_since = now; ++p->ups;}'),
    ('universal address accepted', 'if ((m[0] & 0x03) != 0x02) return 0;', 'if ((m[0] & 0x01) != 0) return 0;'),
    ('multicast address accepted', 'if ((m[0] & 0x03) != 0x02) return 0;', 'if ((m[0] & 0x02) != 0x02) return 0;'),
    ('any length address', 'if (!m || n != 6) return 0;', 'if (!m || n < 6) return 0;'),
    ('mac text one short', 'if (!out || cap < need + 1) return 0;', 'if (!out || cap < need) return 0;'),
    ('mac text nibbles swapped', "out[8 + 2 * i] = hex[m[i] >> 4]; out[9 + 2 * i] = hex[m[i] & 15];", "out[8 + 2 * i] = hex[m[i] & 15]; out[9 + 2 * i] = hex[m[i] >> 4];"),
]
# Mutants of WifiNet.cpp itself: the leaks the canary must catch and the refusals the table test must catch.
JOIN_LOG = 'log(6, "wifi-net: join: layout %u, ssid length %u, bssid given %d, key length %u cipher %u", rq.req_len, a.ssid_length, hasBssid, a.key_length, a.key_cipher);'
WIFINET_MUTANTS = [
    ('passphrase in the join row', JOIN_LOG, 'log(6, "wifi-net: join: key %s", pass);'),
    ('key bytes in the join row', JOIN_LOG, 'log(6, "wifi-net: join: key %.*s", (int)a.key_length, reinterpret_cast<const char *>(a.key));'),
    ('PMK as hex in the join row', JOIN_LOG, JOIN_LOG + ' log(6, "wifi-net: key %.16s", pass);'),
    ('SSID in the join row', JOIN_LOG, 'log(6, "wifi-net: join %.*s", (int)a.ssid_length, reinterpret_cast<const char *>(a.ssid));'),
    ('raw SSID in scan results', 'log(6, "wifi-net: scan result %u: %u MHz, %d dBm, ssid len %u h=%08x", gScanCursor, b.freq_mhz, b.signal_dbm, b.ssid_len, name_hash(b.ssid, b.ssid_len));',
     'log(6, "wifi-net: scan result %u: %u MHz, %d dBm, %.*s", gScanCursor, b.freq_mhz, b.signal_dbm, b.ssid_len, reinterpret_cast<const char *>(b.ssid));'),
    ('BSSID in scan results', 'name_hash(b.ssid, b.ssid_len)); }\n#else',
     'name_hash(b.ssid, b.ssid_len)); log(6, "bss %02x%02x%02x%02x%02x%02x", b.bssid[0], b.bssid[1], b.bssid[2], b.bssid[3], b.bssid[4], b.bssid[5]); }\n#else'),
    ('passphrase of 64 accepted', '(a.key_cipher == 10 && a.key_length >= 8 && a.key_length <= 63)', '(a.key_cipher == 10 && a.key_length >= 8 && a.key_length <= 64)'),
    ('passphrase of 7 accepted', '(a.key_cipher == 10 && a.key_length >= 8 && a.key_length <= 63)', '(a.key_cipher == 10 && a.key_length >= 7 && a.key_length <= 63)'),
    ('PMK of 31 accepted', '(a.key_cipher == 6 && a.key_length == 32)', '(a.key_cipher == 6 && a.key_length >= 31)'),
    ('any layout accepted', 'if (rq.req_len != sizeof(assoc_request) && rq.req_len != sizeof(assoc_request27) && rq.req_len != sizeof(assoc_request17)) {', 'if (0) {'),
    ('iPadOS 17 layout refused', 'if (rq.req_len != sizeof(assoc_request) && rq.req_len != sizeof(assoc_request27) && rq.req_len != sizeof(assoc_request17)) {', 'if (rq.req_len != sizeof(assoc_request) && rq.req_len != sizeof(assoc_request27)) {'),
    ('iPadOS 17 version ignored', 'if (wire.ios17.version != 1) error = EINVAL;', 'if (0) error = EINVAL;'),
    ('iPadOS 17 read at the 24A446 offsets', 'else { out = wire.ios17.network;', 'else { out = wire.current.network;'),
    ('iPadOS 17 result as a 24A446 event', 'gAssocModern = rq.req_len == sizeof(assoc_request27);', 'gAssocModern = rq.req_len != sizeof(assoc_request);'),
    ('version ignored', 'if (wire.current.version != 1) error = EINVAL;', 'if (0) error = EINVAL;'),
    ('radio off join accepted', '      if (!gPower) return ENETDOWN;\n      // Consult', '      // Consult'),
    ('open network sent a password', 'hasKey ? pass : nullptr, hasKey ? keyLength : 0', 'pass, hasKey ? keyLength : 0'),
    ('PMK not hex-encoded', 'keyLength = 64; }', 'keyLength = 32; }'),
    ('copy_out ignores the buffer length', 'if (rq.req_kernel) { memcpy(reinterpret_cast<void *>(rq.req_data), src, n); return 0; }',
     'if (rq.req_kernel) { memcpy(reinterpret_cast<void *>(rq.req_data), src, size); return 0; }'),
    ('answer_bytes ignores the buffer length', 'rq.req_len = size; return copyout(src, rq.req_data, n);', 'rq.req_len = size; return copyout(src, rq.req_data, size);'),
    ('scan results never end', '{ gScanCursor = 0; return EIO; }   // after the last record', '{ gScanCursor = 0; return 0; }'),
]


def sh(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=True, **kw).stdout


def run_mutants(label, base_ok, mutants, build_run):
    r = build_run(None)
    if r.returncode: print(r.stdout[-3000:], r.stderr[-3000:]); raise SystemExit(f'{label} failed')
    print(r.stdout.strip(), flush=True)
    caught = 0
    for i, (what, old, new) in enumerate(mutants):
        try:
            ok = build_run((old, new, what)).returncode != 0
        except subprocess.CalledProcessError as e:
            print(f'  mutant {i + 1:2} {what}: DOES NOT COMPILE (proves nothing; fix the mutant)\n{e.stderr[-800:]}', flush=True)
            continue
        except subprocess.TimeoutExpired:
            ok = True
        print(f'  mutant {i + 1:2} {what}: {"caught" if ok else "SURVIVED"}', flush=True)
        caught += ok
    if caught != len(mutants): raise SystemExit(f'{label}: {len(mutants) - caught} mutants survived or did not compile')
    print(f'PASS {label} mutants: {caught}/{len(mutants)} caught', flush=True)


# ---- 1. W4 logic
def w4_build_run(m):
    with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
        t = Path(tmp)
        header = (KIT / 'AmethystWifiW4.h').read_text()
        if m:
            if header.count(m[0]) != 1: raise SystemExit(f'check-wifi-w4 mutant "{m[2]}": anchor found {header.count(m[0])} times')
            header = header.replace(m[0], m[1])
        (t / 'AmethystWifiW4.h').write_text(header)
        (t / 'check-wifi-w4.c').write_text((KIT / 'check-wifi-w4.c').read_text())
        relax = ['-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-unused-function'] if m else []
        subprocess.run(['clang', '-Wall', '-Wextra', '-Werror', *relax, *SAN, '-I', t, t / 'check-wifi-w4.c', '-o', t / 'x'], check=True, capture_output=True, text=True)
        return subprocess.run([t / 'x'], capture_output=True, text=True, timeout=60)
run_mutants('check-wifi-w4', True, W4_MUTANTS, w4_build_run)


# ---- 1b. W4b: the touch-position log (log only) on the press logic; and the press logic's own host check, which no gate ran before
TOUCH_POS_MUTANTS = [
    # W5 boot 2: the "123" probe (first 3 bottom presses in the window ask the display; panel pixels from the grid's long side)
    ('kb probes unlimited', 'if (p->full && t->kbProbes < TouchKbProbes) {', 'if (p->full) {'),
    ('kb probe after the window', 'if (p->full && t->kbProbes < TouchKbProbes) {', 'if (t->kbProbes < TouchKbProbes) {'),
    ('kb probe never asks the display', 'if (&amethyst_kb_probe_request) amethyst_kb_probe_request = n;', ''),
    ('kb panel long from y', '(int)((int64_t)x * TouchPanelLong / GoodixTouchStateW)', '(int)((int64_t)y * TouchPanelLong / GoodixTouchStateH)'),
    ('positions never close', 'if (t->downs < TouchPosFull) {\n            snprintf', 'if (1) {\n            snprintf'),
    ('dip positions after the window', 'if (t->downs >= TouchPosFull || count > TouchPosRefusedFull) return;', 'if (count > TouchPosRefusedFull) return;'),
    ('up positions after the window', 'if (t->ups <= TouchPosFull) {', 'if (1) {'),
    ('refused counted every frame', 'if (lone && !t->prevLone) {', 'if (lone) {'),
    ('regions with rows and columns swapped', 'return (unsigned)(r * 3 + c);', 'return (unsigned)(c * 3 + r);'),
    ('edge flag never set', 'return r == 0 || r + 1 == s->rows || c == 0 || c + 1 == s->cols;', 'return 0;'),
    ('points scaled by the wrong axis', 'return (int)((int64_t)v * points / range);', 'return (int)((int64_t)v * points / GoodixTouchStateH);'),
    ('log on when off', 'if (!t->on || !s->cols || !s->rows) return;', 'if (!s->cols || !s->rows) return;'),
    ('misses never counted', '++s->misses; s->cand_low = 0;', 's->cand_low = 0;'),
    ('a miss on the press frame', 'if (before && !s->candidate) {', 'if (before && s->candidate < GoodixDiffHold) {'),
    ('refused depth never recorded', 'if (d < s->lone_low) { s->lone_low', 'if (0) { s->lone_low'),
    # G8a boot 4 (owner 2026-12-12): the bottom-row phase rows (amethyst-touch-pos=2, log only)
    ('phase rows without the =2 switch', '    if (!t->phase) return;\n', '\n'),
    ('phase rows for every press', 'if (started && py >= TouchPosPointsH - TouchPhaseBandPt) {', 'if (started) {'),
    ('phase band 240 pt', 'TouchPhaseBandPt = 120,', 'TouchPhaseBandPt = 240,'),
    ('phase band 100 pt', 'TouchPhaseBandPt = 120,', 'TouchPhaseBandPt = 100,'),
    ('phase positions after the window', 'p->full = t->downs < TouchPosFull;', 'p->full = 1;'),
    ('phase lost never logged', 'if (ms - p->downMs >= TouchPhaseLostMs) touch_phase_row(t, "lost (no release in 2 s)", ms, emit);', ''),
    ('phase release never logged', '} else if (t->wasPressed) touch_phase_row(t, "up", ms, emit);', '}'),
    ('phase max-move ignores x', 'if (dx > p->maxMove) p->maxMove = dx;', ''),
    ('phase max-move ignores y', 'if (dy > p->maxMove) p->maxMove = dy;', ''),
    ('phase third from y', 'int c = px * 3 / TouchPosPointsW;', 'int c = py * 3 / TouchPosPointsH;'),
    ('phase row cap ignored', 'if (t->phaseRows >= TouchPhaseRows) return;', ''),
    ('phase path never grows', 'if (p->npts < TouchPhasePoints) {p->pts[p->npts][0] = px; p->pts[p->npts][1] = py; ++p->npts;} else ++p->more;', '++p->more;'),
    ('phase moving never set', 'if (s->moving) p->moving = 1;', ''),
    # G8b-1: t= the down time
    ('phase t= is the release time', '(unsigned long long)p->downMs, (unsigned long long)(ms - p->downMs), p->reports,', '(unsigned long long)ms, (unsigned long long)(ms - p->downMs), p->reports,'),
    ('phase t= missing', 'third, t=%llu ms, %llu ms, %u reports', 'third, %llu ms, %llu ms, %u reports'),
]
def touch_pos_build_run(m):
    with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
        t = Path(tmp)
        files = {n: (KIT / n).read_text() for n in ('AmethystTouchPos.h', 'GoodixBerlinDiff.h', 'check-touch-pos.c')}
        if m:
            hits = [n for n in ('AmethystTouchPos.h', 'GoodixBerlinDiff.h') if files[n].count(m[0]) == 1]
            if len(hits) != 1 or sum(files[n].count(m[0]) for n in files) != 1: raise SystemExit(f'check-touch-pos mutant "{m[2]}": anchor not unique')
            files[hits[0]] = files[hits[0]].replace(m[0], m[1])
        for n, body in files.items(): (t / n).write_text(body)
        relax = ['-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-unused-function', '-Wno-unused-but-set-variable'] if m else []
        subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', '-Werror', *relax, *SAN, '-I', t, t / 'check-touch-pos.c', '-o', t / 'x'], check=True, capture_output=True, text=True)
        return subprocess.run([t / 'x'], capture_output=True, text=True, timeout=120)
run_mutants('check-touch-pos', True, TOUCH_POS_MUTANTS, touch_pos_build_run)
with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
    subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', *SAN, '-I', KIT, KIT / 'check-goodix-diff.c', '-o', Path(tmp) / 'x'], check=True, capture_output=True, text=True)
    r = subprocess.run([Path(tmp) / 'x'], capture_output=True, text=True, timeout=120)
    if r.returncode or not r.stdout.startswith('PASS'): print(r.stdout[-2000:]); raise SystemExit('check-goodix-diff failed (the press logic with the W4b diagnostic fields)')
    print('PASS check-goodix-diff (press logic unchanged by the W4b diagnostic fields): ' + r.stdout.strip()[6:160], flush=True)


# ---- 2. WifiNet's request table with the canary
def slice_of(src):
    a = src.index('extern "C" void native_wifi_logf(int level, const char *fmt, ...);')
    b = src.index('}  // namespace', a) + len('}  // namespace')
    return '#line %d "WifiNet.cpp"\n' % (src[:a].count('\n') + 1) + src[a:b] + '\n'
def wifinet_build_run(m):
    with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
        t = Path(tmp)
        src = WIFINET.read_text()
        if m:
            if src.count(m[0]) != 1: raise SystemExit(f'check-wifinet-w4 mutant "{m[2]}": anchor found {src.count(m[0])} times')
            src = src.replace(m[0], m[1])
        (t / 'WifiNet.slice.inc').write_text(slice_of(src))
        relax = ['-Wno-unused-but-set-variable'] if m else []
        subprocess.run(['clang++', '-std=gnu++17', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-unused-variable',
                        *relax, *SAN, *WIFINET_DEFS, '-I', t, '-I', KIT, '-I', NW_INCLUDE, KIT / 'check-wifinet-w4.cpp', '-o', t / 'x'],
                       check=True, capture_output=True, text=True)
        return subprocess.run([t / 'x'], capture_output=True, text=True, timeout=120)
if W5:
    WIFINET_MUTANTS = WIFINET_MUTANTS + [
        ('public address in clear', 'if (private4(a)) snprintf(out, size, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);', 'if (1) snprintf(out, size, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);'),
        ('172.32/12 taken as private', '(a[0] == 172 && (a[1] & 0xf0) == 16)', '(a[0] == 172 && a[1] >= 16)'),
        ('11/8 taken as private', 'return a[0] == 10 ||', 'return (a[0] & 0xfe) == 10 ||'),
        ('DNS row budget unlimited', 'if (L.dnsShown[d] < kRows) { ++L.dnsShown[d]; log(6, "wifi-net: w5 dns out', 'if (1) { ++L.dnsShown[d]; log(6, "wifi-net: w5 dns out'),
        ('a DNS answer counted as a query', 'if (out && dp == 53 && !qr) {', 'if (dp == 53 || sp == 53) {'),
        ('a DNS error counted as an answer', 'if (rcode) L.dnsFail++; else if (answers)', 'if (0) L.dnsFail++; else if (answers || rcode)'),
        ('a DNS header read past the frame', '    if (have < 8 + 12) return;', ''),
        ('an acknowledgement counted as a connect', 'else if ((flags & 0x12) == 0x02 && out)', 'else if ((flags & 0x02 || flags & 0x10) && out && !(flags & 0x10 && flags & 0x02))'),
        ('SYN-ACK port from the wrong side', 'port = out ? dp : sp;', 'port = dp;'),
        ('the internet line every time', 'if (L.internetSaid || !L.firstDnsMs || !L.firstHttpsMs) return;', 'if (!L.firstDnsMs || !L.firstHttpsMs) return;'),
        ('the internet line without DNS', 'if (L.internetSaid || !L.firstDnsMs || !L.firstHttpsMs) return;', 'if (L.internetSaid || !L.firstHttpsMs) return;'),
        ('QUIC does not complete the line', '      note_internet();\n      return;\n    }', '      return;\n    }'),
        ('a DNS answer does not complete the line', 'L.firstDnsMs = ms_now() | 1; note_internet(); }', 'L.firstDnsMs = ms_now() | 1; }'),
        ('later fragments read as TCP', '    if ((ip[6] & 0x1f) || ip[7]) return;   // not the first piece: no transport header\n', ''),
        ('payload from the frame length', 'payload = total > header ? total - header : 0;', 'payload = n > 14 + header ? static_cast<unsigned>(n - 14 - header) : 0;'),
        ('frag-needed not told apart', 'L.unreachIn++; if (t[1] == 4) L.fragNeededIn++;', 'L.unreachIn++; L.fragNeededIn++;'),
        ('an ARP request counted as a reply', 'if (n < 42 || e[21] != 2) return;', 'if (n < 42) return;'),
        ('scan time not taken', '      gLayers.scans++; gLayers.scanStartMs = ms_now() | 1;', '      gLayers.scans++;'),
        ('QUIC answers not counted', 'if (!L.quicIn++ && L.tcpShown[d] < kRows)', 'if (!L.quicIn && L.tcpShown[d] < kRows)'),
    ]
run_mutants('check-wifinet-w4', True, WIFINET_MUTANTS, wifinet_build_run)


# ---- 3. W4 source proofs
def strip(text):
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    return re.sub(r'//[^\n]*', '', text)
def args(call):   # a call's arguments without its string literals (a format may say 'passphrase'; an argument may not name one)
    return re.sub(r'"(?:\\.|[^"\\])*"', '""', call)
def body(text, head):
    return text.split(head, 1)[1].split('\n}\n', 1)[0]
w4 = strip((KIT / 'AmethystWifiW4.cpp').read_text())
w3 = strip((KIT / 'AmethystWifiW3.cpp').read_text())
net = strip(WIFINET.read_text())
# the glue: control bodies never logged; the socket privileged, named, one client; the log redacted; nothing mapped or stored to hardware
for fn in ('errno_t controlReceive(', 'int controlSend(', 'int controlReadMbuf(', 'errno_t controlGetOption('):
    if re.search(r'\blogf\(|IOLog\(|native_wifi_logf\(', body(w4, fn)): raise SystemExit(f'AmethystWifiW4.cpp {fn}: logs (control bodies carry the key on a join)')
if 'registration.ctl_flags = CTL_FLAG_PRIVILEGED | CTL_FLAG_REG_EXTENDED;' not in w4: raise SystemExit('control socket not privileged')
if 'strlcpy(registration.ctl_name, AW4_CONTROL_NAME' not in w4: raise SystemExit('control socket name not AW4_CONTROL_NAME')
if 'aw3_redact(line);' not in body(w4, 'extern "C" void native_wifi_logf(int level, const char *fmt, ...) {'): raise SystemExit('WifiNet lines not redacted')
if 'aw3_redact(line);' not in body(w4, 'void logf(const char *fmt, ...) {'): raise SystemExit('W4 lines not redacted')
for bad in ('withRange(', 'IOMemoryMap', 'smmuWr', 'spmi', 'sheng_smc_call', 'PE_parse_boot_argn'):
    if bad in w4: raise SystemExit(f'AmethystWifiW4.cpp contains "{bad}" (no hardware access, no boot arguments of its own)')
if re.search(r'logf\([^;]*\bm\[', w4) or re.search(r'logf\([^;]*%02x:', w4): raise SystemExit('the address printed (W4-3: hash only)')
rnd = body(w4, 'extern "C++" void amethyst_wifi_w4_round(')
if re.search(r'st\.ssid\b(?!_len)', rnd.replace('aw3_hash(st.ssid', '')) or re.search(r'st\.bssid', rnd.replace('aw3_hash(st.bssid', '')):
    raise SystemExit('an SSID/BSSID outside aw3_hash in the W4 round')
# W3's thread: W4 only with the mode, the address before anything is mapped, the real transport only in W4
if not (w3.index('amethyst_wifi_w4_mac(gW4Mac)') < w3.index('if (!stop) stop = arenaInit();')): raise SystemExit('W4: the address is not checked before the DMA window')
if 'gW4 = PE_parse_boot_argn("amethyst-wifi", &mode, sizeof mode) && mode == AW4_MODE;' not in w3: raise SystemExit('W4 not gated on amethyst-wifi=7')
# WifiNet: every log call's arguments name no key, password or passphrase buffer; no %s/%.*s on an SSID; the join test compiled out
calls = re.findall(r'\blog\(\s*\d+\s*,(.*?)\);', net, flags=re.S)
for c in calls:
    if re.search(r'\bpass\b|\bpsk\b|password|passphrase|\.key\b|\bkey\[', args(c)): raise SystemExit(f'WifiNet logs a key buffer: {c[:120]}')
hashed = net.split('#ifdef NW_LOG_HASHED')
for part in hashed[1:]:
    first = part.split('#else', 1)[0].split('#endif', 1)[0]
    if re.search(r'%\.\*s[^;]*ssid\b|%s[^;]*\bssid\b', first): raise SystemExit('WifiNet prints an SSID in its hashed branch')
if '#ifndef NW_NO_AUTOJOIN' not in net or 'void autoJoin(' not in net.split('#ifndef NW_NO_AUTOJOIN', 1)[1].split('#endif', 1)[0]:
    raise SystemExit('WifiNet: the join test is not under NW_NO_AUTOJOIN')
# the module: the password is copied into the request and the control message, never into a log call
for f in sorted((FORK / 'drivers/Ath11kWifi/src').glob('nw_*.c')):
    text = strip(f.read_text())
    for c in re.findall(r'\b(?:lx_log|printk|pr_info|pr_err|pr_warn|pr_debug|nw_log)\s*\((.*?)\);', text, flags=re.S):
        if re.search(r'password|passphrase|\bpsk\b', args(c)): raise SystemExit(f'{f.name}: a log call names the password: {c[:120]}')
# the kernel patch: the exemption is the full 20-byte CDHash, only with the argument, and never the global switch
patch = (DEV / 'patches/xnu/amethyst-wifi-w4.patch').read_text()
if 'amethyst-wifi-w4.patch' not in (DEV / 'patches/xnu/series').read_text(): raise SystemExit('amethyst-wifi-w4.patch not in the series')
if 'for (int i = 0; i < 20; i++) {' not in patch or 'strnlen(want, sizeof(want)) != 40' not in patch or 'return 0;\n+\t\t}\n+\t}' not in patch:
    raise SystemExit('the launch-constraint exemption is not a full 20-byte CDHash comparison')
if re.search(r'^\+.*sheng-no-lc', patch, flags=re.M): raise SystemExit('the W4 patch touches sheng-no-lc')
if 'amethyst_wifi == 7' not in patch or '"/usr/libexec/wifiFirmwareLoader"' not in patch or '0xa00' not in patch: raise SystemExit('the wifi-bin overlay is not as planned')
# the device tree: the wlan node and address only with UNIXNU_WLAN_NODE=1, locally administered unicast, never printed
dt = (DEV.parent / 'UniXNU/scripts/unixnu/devicetree.py').read_text()
blk = dt.split("if os.environ.get('UNIXNU_WLAN_NODE') == '1':", 1)[1].split('\n    if options.get', 1)[0]
if "wlan_mac[0] = (wlan_mac[0] & 0xfe) | 0x02" not in blk or 'print(' in blk or 'hashlib.sha256(' not in blk: raise SystemExit('devicetree.py: the wlan address is not as planned')
# the device tree, generated: the node and the address only with UNIXNU_WLAN_NODE=1 (W4's image), the same address in both places
ADT_RUN = r"""
import tomllib, struct, hashlib, sys, os
from pathlib import Path
from unixnu.devicetree import generate
from unixnu.profiles import merge
H = Path.home() / 'unixnu'
cfg = merge(tomllib.loads((H / 'UniXNU/profiles/os/ipados-17.7.11-21H461/profile.toml').read_text()), tomllib.loads((H / 'UniXNU-amethyst/board.toml').read_text()))
adt = generate(H / 'UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/device-tree/hardware.dtb', cfg, unique_chip_id='123456789abcdef0')
def prop(name):
    at = adt.find(name.encode() + b'\0')
    return adt[at + 36:at + 36 + struct.unpack_from('<I', adt, at + 32)[0]] if at >= 0 else None
want = bytearray(hashlib.sha256(b'amethyst wlan0 address ' + struct.pack('<Q', 0x123456789abcdef0)).digest()[:6]); want[0] = (want[0] & 0xfe) | 2
if os.environ.get('UNIXNU_WLAN_NODE') == '1':
    assert prop('mac-address-wifi0') == bytes(want) and prop('local-mac-address') == bytes(want) and b'qcom,wcn6750' in adt, 'W4 ADT'
else:
    assert prop('mac-address-wifi0') is None and prop('local-mac-address') is None and b'qcom,wcn6750' not in adt, 'plain ADT'
print('ok')
"""
for wlan in ('1', None):
    env = {k: v for k, v in os.environ.items() if k != 'UNIXNU_WLAN_NODE'}
    if wlan: env['UNIXNU_WLAN_NODE'] = wlan
    env['PYTHONPATH'] = str(DEV.parent / 'UniXNU/scripts')
    r = subprocess.run([sys.executable, '-c', ADT_RUN], env=env, capture_output=True, text=True)
    if r.returncode or r.stdout.strip() != 'ok': raise SystemExit(f'ADT with UNIXNU_WLAN_NODE={wlan}: {r.stderr[-600:]}')
print('PASS W4 ADT: with UNIXNU_WLAN_NODE=1 the wlan node and the same derived address in /chosen and /arm-io/wlan; without it neither')
if W5:
    raw = WIFINET.read_text()
    layer = raw.split('#ifdef NW_LAYER_LOG\n#ifndef NW_LOG_HASHED', 1)[1].split('\nvoid log_layers()', 1)[0] if '#ifdef NW_LAYER_LOG\n#ifndef NW_LOG_HASHED' in raw else ''
    for what, ok in [
        ('the layer log needs the hashed build', '#error NW_LAYER_LOG needs NW_LOG_HASHED' in raw),
        ('every layer row writes a peer through addr_text', layer.count('addr_text(where, sizeof where, peer);') == 1 and '%u.%u.%u.%u' not in layer.split('void addr_text', 1)[1].split('\n}', 1)[1]),
        ('DNS names never read (only the 12-byte header)', not re.search(r'dns\s*\+\s*12|qname|dns\[1[2-9]\]', layer)),
        ('the 10 s rows and the 300 s line wired', 'log_layers();' in raw and 'wifi-net: w5 joined 300 s without a break' in raw),
    ]:
        if not ok: raise SystemExit(f'W5 source proof failed: {what}')
    print('PASS W5 source proofs (4): hashed build required, peers only through addr_text, DNS names never read, rows wired', flush=True)
print('PASS W4 source proofs: control bodies never logged, socket privileged + named, every W4/WifiNet line redacted, no hardware access in the '
      'glue, the address only as a hash and checked before the DMA window, W4 only with amethyst-wifi=7; WifiNet: no log call names a key, '
      'no SSID printed in the hashed build, the join test compiled out; module: no log call names the password; patch: full-CDHash exemption only, '
      'no sheng-no-lc, overlay as planned; device tree: derived locally administered unicast address, never printed', flush=True)

# ---- 4. W3's gate with W4 into touch-build-w4
rc = subprocess.run([sys.executable, KIT / 'build-gpu-w3.py'], env=dict(os.environ, AMETHYST_W4='1', AMETHYST_W3_TOUCH_OUT=TOUCH_OUT)).returncode
if rc: raise SystemExit(f'build-gpu-w3.py (W4, touch {TOUCH_OUT}) failed: {rc}')

# ---- 5. W4 object facts and link check
touch = KIT / TOUCH_OUT / 'libAmethystTouch.a'
members = sh(['llvm-ar', 't', touch]).split()
for m in ('AmethystWifiW4.touch.o', 'WifiNet.touch.o', 'AmethystWifiW3.touch.o'):
    if m not in members: raise SystemExit(f'{touch.name}: {m} missing')
for m in ('AmethystWifiW4.touch.o', 'WifiNet.touch.o'):
    if '__mod_init_func' in sh(['llvm-objdump', '-h', KIT / TOUCH_OUT / m]): raise SystemExit(f'{m} has a static initializer')
defined = set(sh(['llvm-nm', '-g', '--defined-only', '-j', touch]).split())
need = {'_sheng_wifi_net_start', '__GLOBAL__sub_I_WifiNet.cpp', '_native_wifi_logf', '_sheng_wifi_wake', '_amethyst_wifi_w3_wake',
        '_sheng_wifi_request_counts', '_nw_wifi_status_get', '_amethyst_touch_snapshot'}
if not need <= defined: raise SystemExit(f'touch archive lacks {sorted(need - defined)}')
w4o = (KIT / TOUCH_OUT / 'AmethystWifiW4.touch.o').read_bytes()
for s in (b'AMETHYST WIFI: w4 %s\n', b'org.unixnu.wifi.control', b'AppleBCMWLANCoreFirmwareLoader', b'mac-address-wifi0'):
    if s not in w4o: raise SystemExit(f'AmethystWifiW4.touch.o lacks {s!r}')
w3o = (KIT / TOUCH_OUT / 'AmethystWifiW3.touch.o').read_bytes()
if b'AMETHYST WIFI: w4 done verdict=%d step=%s joins=%u' not in w3o: raise SystemExit('the W4 done line is not in the W3 object')
undef = set()
for m in ('AmethystWifiW4.touch.o', 'WifiNet.touch.o'):
    undef |= set(sh(['llvm-nm', '-u', '-j', KIT / TOUCH_OUT / m]).split())
kernel = {l.split()[-1] for l in sh(['llvm-nm', '--defined-only', KERNEL]).splitlines() if l.strip()}
missing = sorted(undef - defined - kernel)
if missing: raise SystemExit(f'W4/WifiNet imports neither in the kernel nor the archive: {missing}')
print(f'PASS W4 object facts: {touch.name} holds W3 + W4 + WifiNet (no static initializers; WifiNet\'s staged and global), the socket and '
      f'launch names, the W4 done line; {len(undef)} imports of the W4 glue and WifiNet all defined by the kernel or the archive', flush=True)
