// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8a boot 2 (owner 2026-12-11): the on-screen status shows the current stage's own verdict, not G7f-1's. The stage is named by the boot
// argument amethyst-stage=<name> (letters, digits, '-', at most 8, shown upper-case); a stage that reports a status (amethyst_stage_status,
// e.g. the G8 presenter) shows presenter on/off, its live verdict (1, or its first failure code) and its CPU-fallback count. Without
// amethyst-stage the screen keeps G7f-1's lines (older images). g7f1's code stays in the log. Two lines of AG5S_COLS (25) characters; the
// screen font has no '.', '+' or ':' (drawn blank). Pure C; host-tested by check-stage-screen.c.
#ifndef AMETHYST_STAGE_SCREEN_H
#define AMETHYST_STAGE_SCREEN_H
#include <stddef.h>
#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#include <string.h>
#else
#include <stdio.h>
#include <string.h>
#endif

#define AGS_NAME_MAX 8u

// The boot argument's text -> the shown name (upper-case letters, digits, '-'). 0 when empty, too long or any other character.
static inline int ags_name(const char *arg, char out[AGS_NAME_MAX + 1]) {
    size_t n = 0;
    out[0] = 0;
    if (!arg) return 0;
    for (; arg[n]; ++n) {
        char c = arg[n];
        if (n >= AGS_NAME_MAX) {out[0] = 0; return 0;}
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) {out[0] = 0; return 0;}
        out[n] = c;
    }
    out[n] = 0;
    return n > 0;
}

// G8d boot 2: does the shown name (ags_name's upper-case output) start with this stage prefix, in any case? Boot 1 compared the
// shown "G8D" with "g8d" and never matched (no bandwidth raise, wrong add-on file count).
static inline int ags_stage_is(const char *shown, const char *prefix) {
    size_t n = 0;
    if (!shown || !prefix || !prefix[0]) return 0;
    for (; prefix[n]; ++n) {
        char a = shown[n], b = prefix[n];
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (!a || a != b) return 0;
    }
    return 1;
}

// g9a-nm-fix-6: the name on the screen only. With NativeMetal switched on (bit 38) that is G9A; the stage itself stays what amethyst-stage says, because
// ags_stage_is() decides the bandwidth raise, the panel driver, the clock climb and the add-on file count by it, and the log names it.
static inline const char *ags_shown(const char *stage, int native) {return native ? "G9A" : stage;}

// line1: "<STAGE> P=ON V=1 T=120" (with a status) or "<STAGE> LIVE T=120"; line2: "CPU=12 63.5 64.3 HOT" or "GPU 63.5 C 64.3 C HOT".
static inline void ags_lines(char *l1, size_t n1, char *l2, size_t n2, const char *stage, int have, int on, int verdict, uint64_t cpu,
                             unsigned seconds, const char *t1, const char *t2, int hot) {
    if (have) {
        snprintf(l1, n1, "%s P=%s V=%d T=%u", stage, on ? "ON" : "OFF", verdict, seconds);
        snprintf(l2, n2, "CPU=%llu %s %s%s", (unsigned long long)cpu, t1, t2, hot ? " HOT" : "");
    } else {
        snprintf(l1, n1, "%s LIVE T=%u", stage, seconds);
        snprintf(l2, n2, hot ? "GPU %s C %s C HOT" : "GPU %s C %s C", t1, t2);
    }
}
// g9a: line 2 begins with the driver whose frames backboardd shows: "NM" NativeMetal, "TP" Turnip, "NO" none has finished a frame yet; after the way back
// the code follows ("TP-886"). drawn: a frame finished since backboardd opened the GPU. NULL or "" = the lines of the stages before.
static inline void ags_driver(char out[8], int native, int drawn, int trip) {
    const char *d = !drawn ? "NO" : native ? "NM" : "TP";
    if (trip) snprintf(out, 8, "%s-%u", d, (trip < 0 ? 0u - (unsigned)trip : (unsigned)trip) % 10000u);
    else snprintf(out, 8, "%s", d);
}
// With a code there is room for one temperature: the higher one ("9.5" < "63.5" < "100.0": longer, or the same length and later in order).
static inline void ags_driver_line(char *l2, size_t n2, const char *tag, int have, uint64_t cpu, const char *t1, const char *t2, int hot, unsigned late, unsigned last_t) {
    const size_t a = strlen(t1), b = strlen(t2);
    const char *high = a > b || (a == b && strcmp(t1, t2) > 0) ? t1 : t2;
    if (late) snprintf(l2, n2, "%s 803 X%u T=%u", tag, late, last_t);
    else if (have && strlen(tag) <= 2) snprintf(l2, n2, "%s CPU=%llu %s %s%s", tag, (unsigned long long)cpu, t1, t2, hot ? " HOT" : "");
    else if (have) snprintf(l2, n2, "%s CPU=%llu %s%s", tag, (unsigned long long)cpu, high, hot ? " HOT" : "");
    else snprintf(l2, n2, "%s GPU %s C%s", tag, high, hot ? " HOT" : "");
}
// gr2c: every other draw once frames were lost (-803), so an old one is never taken for a new one: how many, and the second of the last.
static inline void ags_late_line(char *l2, size_t n2, unsigned count, unsigned last_t) {snprintf(l2, n2, "803 X%u LAST T=%u", count, last_t);}
#endif
