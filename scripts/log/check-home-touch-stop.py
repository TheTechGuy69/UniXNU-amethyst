#!/usr/bin/env python3
"""W5c A4 host test (owner 2026-12-23): AmethystHomeOnce.cpp's touch stop (amethyst-webkit-lc bit 128), the real helper and the real
native_hid_input_requested body compiled against mocks. Touches before Home press 1 never stop the presses (the lock screen still gets a
press); a touch after press 1 stops the rest; without the bit all amethyst-home-once presses come; never more than amethyst-home-once."""
from pathlib import Path
import re, subprocess, tempfile

kit = Path(__file__).resolve().parent
source = (kit.parents[1] / 'package' / 'AmethystHomeOnce.cpp').read_text()
helpers = source.split('static bool amethyst_home_touch_stop_on(void) {', 1)[1].split('bool native_hid_input_requested(void) {', 1)[0]
body = source.split('bool native_hid_input_requested(void) {', 1)[1].split('\n}\n', 1)[0]
program = r'''#include <cassert>
#include <cstdint>
#include <cstdio>
typedef void *proc_t;
static uint64_t t_ms; static unsigned frames, widget_pid, wanted_n = 5, delay_s = 3, gate_n = 3, prints, lc;
static volatile int amethyst_touch_2a_verdict = 1, amethyst_touch_2b_verdict = 1, amethyst_gpu_read_verdict = 1;
static volatile unsigned native_legacy_transfer_calls, amethyst_home_presses, amethyst_home_requests;
static volatile uint32_t native_touch_edge_stats[4];
static bool PE_parse_boot_argn(const char *, unsigned *out, unsigned) { *out = lc; return true; }
static unsigned amethyst_home_wanted(void) { return wanted_n; }
static uint64_t amethyst_now_ms(void) { return t_ms; }
static unsigned amethyst_home_widget_delay(void) { return delay_s; }
static unsigned amethyst_home_touch_gate(void) { return gate_n; }
static int amethyst_widget_callout(proc_t, void *arg) { *static_cast<int *>(arg) = (int)widget_pid; return 0; }
static void proc_iterate(int, int (*cb)(proc_t, void *), void *arg, void *, void *) { if (widget_pid) cb(nullptr, arg); }
static int my_printf(const char *, ...) { ++prints; return 0; }
#define printf my_printf
static bool amethyst_home_touch_stop_on(void) {''' + helpers + r'''
static bool req(void) {''' + body + r'''
}
// widget at 60 s, first frame at 61 s: press 1 at 63 s, then every 15 s. touch_at: one contact begins at that second (0 = none).
static unsigned run(unsigned touch_before, unsigned touch_at) {
    unsigned presses = 0;
    native_touch_edge_stats[1] = touch_before;
    for (uint64_t s = 0; s <= 600; s++) {
        t_ms = s * 1000; widget_pid = s >= 60 ? 77 : 0; native_legacy_transfer_calls = s >= 61 ? 1 : 0;
        if (touch_at && s == touch_at) native_touch_edge_stats[1] = native_touch_edge_stats[1] + 1;
        if (req()) ++presses;
    }
    return presses;
}
int main() {
    // CASE
    return 0;
}
'''
cases = [
    ('bit off: all 5 presses, a touch after press 1 changes nothing', 'lc = 7; assert(run(0, 70) == 5);'),
    ('bit on, no touch: all 5 presses', 'lc = 247; assert(run(0, 0) == 5);'),
    ('bit on, touches before press 1 (lock screen not up): all 5 presses', 'lc = 503; assert(run(4, 0) == 5);'),
    ('bit on, a touch at 62 s (before press 1 at 63 s): all 5 presses', 'lc = 128; assert(run(0, 62) == 5);'),
    ('bit on, a touch at 70 s (after press 1): press 1 only', 'lc = 128; assert(run(0, 70) == 1);'),
    ('bit on, a touch at 80 s (after press 2 at 78 s): presses 1 and 2 only', 'lc = 128; assert(run(3, 80) == 2);'),
    ('bit on, never more than amethyst-home-once', 'lc = 128; wanted_n = 2; assert(run(0, 0) == 2);'),
]
scratch = kit.parents[1] / '.scratch'
scratch.mkdir(exist_ok=True)
for name, check in cases:
    prog = program.replace('    // CASE\n', '    ' + check + '\n')
    with tempfile.TemporaryDirectory(dir=scratch) as work:
        path = Path(work)
        (path / 'check.cpp').write_text(prog)
        subprocess.run(['c++', '-std=c++17', '-Wall', '-Werror', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-address',
                        str(path / 'check.cpp'), '-o', str(path / 'check')], check=True)
        r = subprocess.run([str(path / 'check')])
        if r.returncode: raise SystemExit(f'FAIL: {name}')
    print('PASS:', name)
print(f'PASS check-home-touch-stop ({len(cases)} cases)')
