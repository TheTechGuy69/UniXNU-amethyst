#!/usr/bin/env python3
"""touch3-4 host test: AmethystHomeOnce.cpp native_hid_input_requested (the real body, compiled against mocks).
The widget-keyed Home press waits for the first frame (press at the later of widget + delay and the first frame); the 240 s-after-first-
frame and 420 s fallbacks are unchanged; the touch gate still holds a press until 2a/2b PASS."""
from pathlib import Path
import subprocess, tempfile, re

kit = Path(__file__).resolve().parent
source = (kit.parents[1] / 'package' / 'AmethystHomeOnce.cpp').read_text()
body = source.split('bool native_hid_input_requested(void) {', 1)[1].split('\n}\n', 1)[0]
program = r'''#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
typedef void *proc_t;
static uint64_t t_ms; static unsigned frames, widget_pid, wanted_n = 5, delay_s = 10, gate_n = 2, prints;
static volatile int amethyst_touch_2a_verdict = 1, amethyst_touch_2b_verdict = 1, amethyst_gpu_read_verdict = 1;   // + G1 gate 3 (was missing)
static volatile unsigned native_legacy_transfer_calls, amethyst_home_presses, amethyst_home_requests;
static unsigned amethyst_home_wanted(void) { return wanted_n; }
static uint64_t amethyst_now_ms(void) { return t_ms; }
static unsigned amethyst_home_widget_delay(void) { return delay_s; }
static unsigned amethyst_home_touch_gate(void) { return gate_n; }
static bool amethyst_home_touched(bool, unsigned, unsigned) { return false; }   // W5c A4 helper: check-home-touch-stop.py tests it
static int amethyst_widget_callout(proc_t, void *arg) { *static_cast<int *>(arg) = (int)widget_pid; return 0; }
static void proc_iterate(int, int (*cb)(proc_t, void *), void *arg, void *, void *) { if (widget_pid) cb(nullptr, arg); }
static int my_printf(const char *, ...) { ++prints; return 0; }
#define printf my_printf
static bool req(void) {''' + body + r'''
}
// one call per simulated second (NativeHidInput's timer), from `from` to `to` s; returns the time of the first press or 0
static uint64_t run(uint64_t from, uint64_t to, uint64_t widget_at, uint64_t frame_at) {
    for (uint64_t s = from; s <= to; s++) {
        t_ms = s * 1000; widget_pid = s >= widget_at ? 77 : 0; native_legacy_transfer_calls = s >= frame_at ? 1 : 0;
        if (req()) return s;
    }
    return 0;
}
int main() {
    // 1. widget at 60 s, first frame at 120 s: no press before the frame; the press comes at the first frame (later than 60+10)
    assert(run(0, 400, 60, 120) == 120);
    return 0;
}
'''
cases = [
    ('widget 60, frame 120 -> press at 120', 'assert(run(0, 400, 60, 120) == 120);'),
    ('widget 60, frame 65 -> press at 70 (widget + 10)', 'assert(run(0, 400, 60, 65) == 70);'),
    ('widget 60, no frame -> 420 s fallback', 'assert(run(0, 500, 60, 100000) == 420);'),
    ('no widget, frame 100 -> 240 s after the frame (340)', 'assert(run(0, 500, 100000, 100) == 340);'),
    ('gate hold: 2b = -8 never presses before 420 s', 'amethyst_touch_2b_verdict = -8; assert(run(0, 419, 60, 65) == 0);'),
    ('3-3 timeline: no widget, no frame up to 106 s -> no press', 'assert(run(0, 106, 100000, 100000) == 0);'),
]
scratch = kit.parents[1] / '.scratch'
scratch.mkdir(exist_ok=True)
ok = 0
for name, check in cases:
    prog = re.sub(r'// 1\. .*?\n    assert\(run\(0, 400, 60, 120\) == 120\);', '// case\n    ' + check, program, flags=re.S)
    with tempfile.TemporaryDirectory(dir=scratch) as work:
        path = Path(work)
        (path / 'check.cpp').write_text(prog)
        subprocess.run(['c++', '-std=c++17', '-Wall', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-address', str(path / 'check.cpp'), '-o', str(path / 'check')], check=True)
        subprocess.run([str(path / 'check')], check=True)
    ok += 1
    print('PASS', name)
print(f'PASS check-home-widget-gate: {ok}/{len(cases)} cases (widget press gated on the first frame, fallbacks and touch gate unchanged)')
