#!/usr/bin/env python3
"""Check offline-legacy=1 (PLAN-gpu-G7d.md section 11) against the arguments every display image has carried since display6.

1. NativeLegacyDisplay.cpp and AmethystDisplayOnlyProbe.cpp read none of the seven offline-legacy-* names directly: only through legacyArg().
2. Every legacyArg("offline-legacy-<name>", preset, fallback) has preset = the value in the reference image's arguments (G7d-2's build script).
3. The image script given (default G7d-2 + preset) carries offline-legacy=1 and none of the seven, and everything else exactly as the reference.
4. The helper itself, compiled on the host with a boot-argument parser that matches names exactly as XNU's bootargs.c does: an explicit
   value wins, the preset applies only with offline-legacy=1, otherwise the site's default; offline-legacy-x does not count as offline-legacy.
Usage: check-display-preset.py [REFERENCE_SCRIPT [NEW_SCRIPT]]"""
import re, subprocess, sys, tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
NAMES = ('phase', 'gop', 'pm', 'unit-scale', 'validate', 'transfer', 'cpu-present')
FILES = [REPO / 'drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp', REPO / 'package/AmethystDisplayOnlyProbe.cpp']
ref = Path(sys.argv[1] if len(sys.argv) > 1 else Path.home() / 'unixnu/verify-g7d2/build-g7d2.sh')
new = Path(sys.argv[2] if len(sys.argv) > 2 else Path.home() / 'unixnu/verify-g7d2p/build-g7d2p.sh')


def base(script):
    return re.search(r'^BASE="([^"]*)"', script.read_text(), re.M).group(1).split()


def fail(why):
    raise SystemExit(f'FAIL check-display-preset: {why}')


ref_args = base(ref)
want = {}
for n in NAMES:
    hit = [a for a in ref_args if a.startswith(f'offline-legacy-{n}=')]
    if len(hit) != 1: fail(f'{ref.name} has {len(hit)} offline-legacy-{n}=')
    want[n] = int(hit[0].split('=')[1])
calls = 0
helpers = []
for f in FILES:
    s = f.read_text()
    direct = re.findall(r'PE_parse_boot_argn\("offline-legacy-(%s)"' % '|'.join(NAMES), s)
    if direct: fail(f'{f.name} still reads {sorted(set(direct))} directly')
    for name, preset in re.findall(r'legacyArg\("offline-legacy-([a-z-]+)",(\d+),\w+\)', s):
        if name not in want: fail(f'{f.name}: legacyArg for unknown offline-legacy-{name}')
        if int(preset) != want[name]: fail(f'{f.name}: offline-legacy-{name} preset {preset}, the images carry {want[name]}')
        calls += 1
    m = re.search(r'static unsigned legacyArg\(.*?\n}\n', s, re.S)
    if not m: fail(f'{f.name}: no legacyArg helper')
    helpers.append(m.group(0))
if calls != 12: fail(f'{calls} legacyArg sites, expected 12 (8 in NativeLegacyDisplay.cpp, 4 in the probe)')
if helpers[0] != helpers[1]: fail('the two legacyArg helpers differ')
if new.exists():
    new_args = base(new)
    expected = [a for a in ref_args if not any(a.startswith(f'offline-legacy-{n}=') for n in NAMES)]
    rest = [a for a in new_args if a != 'offline-legacy=1']
    if new_args.count('offline-legacy=1') != 1 or rest != expected: fail(f'{new.name}: arguments are not the reference minus the seven plus offline-legacy=1')

# the helper's behaviour, with XNU's exact-name matching (pexpert/gen/bootargs.c: strncmp over the name's length and equal length)
harness = r'''
#include <cstdio>
#include <cstring>
#include <cstdlib>
static const char *gArgs;
static bool PE_parse_boot_argn(const char *name, void *out, unsigned) {
    const char *a = gArgs;
    while (*a) {
        while (*a == ' ') ++a;
        const char *e = a; while (*e && *e != ' ' && *e != '=') ++e;
        if ((size_t)(e - a) == strlen(name) && !strncmp(a, name, e - a)) {
            unsigned v = 1; if (*e == '=') v = (unsigned)strtoul(e + 1, nullptr, 0);
            memcpy(out, &v, 4); return true;
        }
        while (*e && *e != ' ') ++e;
        a = e;
    }
    return false;
}
HELPER
#define T(args, name, preset, fallback, want) do {gArgs = args; unsigned got = legacyArg(name, preset, fallback); \
    if (got != want) {printf("FAIL \"%s\" %s -> %u, want %u\n", args, name, got, (unsigned)want); return 1;}} while (0)
int main() {
    T("offline-legacy=1", "offline-legacy-phase", 4, 0, 4);
    T("offline-legacy=1", "offline-legacy-phase", 4, 1, 4);
    T("", "offline-legacy-phase", 4, 1, 1);                              // nothing given: the site's own default
    T("offline-legacy=0", "offline-legacy-gop", 1, 0, 0);
    T("offline-legacy=2", "offline-legacy-gop", 1, 0, 0);
    T("offline-legacy=1 offline-legacy-phase=3", "offline-legacy-phase", 4, 0, 3);   // explicit wins
    T("offline-legacy-phase=4", "offline-legacy-gop", 1, 0, 0);          // another name is not the preset
    T("offline-legacy-x=1", "offline-legacy-pm", 1, 0, 0);               // offline-legacy-x is not offline-legacy
    T("offline-legacyx=1", "offline-legacy-pm", 1, 0, 0);
    printf("ok\n"); return 0;
}
'''.replace('HELPER', helpers[0])
with tempfile.TemporaryDirectory() as t:
    (Path(t) / 'h.cpp').write_text(harness)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-o', f'{t}/h', f'{t}/h.cpp'], check=True)
    out = subprocess.run([f'{t}/h'], capture_output=True, text=True)
    if out.returncode or out.stdout.strip() != 'ok': fail(out.stdout.strip())
print(f'PASS check-display-preset: 12 sites, presets = {ref.name} ({", ".join(f"{n}={v}" for n, v in want.items())}), helper behaviour 9 cases'
      + (f', {new.name} = reference - 7 + offline-legacy=1' if new.exists() else ''))
