// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of AmethystGpuCapture.h: the register lists, the verdicts, the rows; and of the probe's real g7iTrack (cut out by check-boot1.py into
// track.inc): after a recovered hang an idle GPU must not count as stuck. argv[1] "track-old": only that, with the switch off (the old rule: must fail).
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
static std::string out;
static size_t longest;
__attribute__((format(printf, 1, 2))) static void hostLog(const char *f, ...) {
    char b[2048]; va_list a; va_start(a, f); const int n = vsnprintf(b, sizeof b, f, a); va_end(a);
    if (n < 0 || (size_t)n >= sizeof b) abort();
    if ((size_t)n > longest) longest = (size_t)n;
    out += b;
}
#define IOLog hostLog
#include "AmethystGpuCapture.h"
#define CHECK(x) do {if (!(x)) {printf("FAIL line %d: %s\n", __LINE__, #x); return 1;}} while (0)
static uint64_t nat_tag_host(const char *n) {uint64_t t = 0; memcpy(&t, n, 8); return t;}
static bool has(const char *s) {return out.find(s) != std::string::npos;}
struct NativeAdrenoSubmitStats {uint32_t submissions, completed, timeouts, poisoned_jobs, hangs, restarts, killed;};
static struct {NativeAdrenoSubmitStats s; NativeAdrenoSubmitStats stats() {return s;}} gSubmit7;
struct ag7i_live {uint32_t submits, completed, stuck_s, stuck, stuck_at, ring_dead, dead_at, leak_s, leak_at, pending;} amethyst_gpu_g7i;
static struct {unsigned seconds;} amethyst_gpu_g7d;
static void (*amethyst_gpu_g7i_stats)(ag7i_live *);
static void (*amethyst_gpu_g7i_diag)(unsigned, unsigned);
static void (*amethyst_gpu_g7i_slot)(ag7i_live *, unsigned, int, uint32_t *, uint32_t *);
static int gG7iVerdict;
static bool gG7kWptrSync, gG7kWptrTwice;
static uint32_t gG7kSync[4], gG7kTwice[4];
#define AG7I_STUCK_S 10u
#define AG7I_LEAK_S 10u
#define AMETHYST_HAVE_GR2 1
#include "track.inc"
static unsigned track(uint32_t lc, uint32_t sent, uint32_t done, uint32_t killed) {
    amethyst_gpu_g7i = {}; gG7iLastCompleted = 0; TRACK_LC = lc; gSubmit7.s = {sent, done, 0, 0, 0, 0, killed};
    for (unsigned i = 0; i < 20; ++i) {++amethyst_gpu_g7d.seconds; g7iTrack();}
    return amethyst_gpu_g7i.stuck;
}
static NacCapture c;
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "track-old")) {CHECK(!track(0, 100, 99, 1)); return 0;}
    if (argc > 1 && !strcmp(argv[1], "track-new")) {CHECK(!track(AMS_KILLED, 100, 99, 1)); CHECK(track(AMS_KILLED, 101, 99, 1)); CHECK(track(0, 100, 99, 1)); return 0;}
    // the lists: every register the driver's reader uses, nothing else in the whole window
    unsigned reads = 0;
    for (uint32_t r = 0; r < 0x40000; ++r) {
        reads += agc2_read_ok(r);
        for (uint32_t v : {0u, 1u, 0x1000u, 0x2000u, 0x3000u, 0x7004u, 0x7005u, 0x7010u, 0x7011u, 0xffffffffu}) {
            agc2_guard shut = {0, 0x3000, 1, 0x41, 1, 0}, blind = {1, 0, 0, 0, 0, 0}, g = {1, 0x3000, 1, 0x41, 1, 0};
            CHECK(!agc2_write_ok(&shut, r, v) && !agc2_write_ok(&blind, r, v));   // outside a look, or the old value not read: nothing
            CHECK(agc2_write_ok(&g, r, v) == ((r == 0x81c && (v == 0x3000 || v == 0x1000 || v == 0x2000)) || (r == 0x8f8 && (v == 0x7005 || v == 0x7010))));
        }
    }
    CHECK(reads == NAC_GLOBALS + NAC_PIPES + 5);
    {   // the first read of a look is the old value; another pipe has its own debug choice
        agc2_guard g = {1, 0, 0, 0, 0, 0};
        agc2_note_read(&g, 0x81c, 7); agc2_note_read(&g, 0x81c, 8); CHECK(agc2_write_ok(&g, 0x81c, 7) && !agc2_write_ok(&g, 0x81c, 8));
        agc2_note_read(&g, 0x8f8, 5); CHECK(agc2_write_ok(&g, 0x8f8, 5)); CHECK(agc2_write_ok(&g, 0x81c, 0x2000) && !agc2_write_ok(&g, 0x8f8, 5) && !agc2_write_ok(&g, 0x8f8, 0x7005));
    }
    // when: the sample from its fixed second on, until done or 100 calls; slow looks 400 ms apart, 240 in a boot, each with its own switch
    CHECK(!agc2_sample_due(AMS_ALL, AGC2_SAMPLE_AT - 1, 0, 0) && agc2_sample_due(AMS_CAPTURE, AGC2_SAMPLE_AT, 0, 0) && !agc2_sample_due(AMS_ALL, AGC2_SAMPLE_AT, 0, 1) && !agc2_sample_due(AMS_ALL, AGC2_SAMPLE_AT, 100, 0) && !agc2_sample_due(AMS_SHADOW, AGC2_SAMPLE_AT, 0, 0));
    CHECK(!agc2_look_due(AMS_ALL, true, 0, 9000, 0, 0) && agc2_look_due(AMS_SHADOW, true, 5, 9000, 0, 0) && !agc2_look_due(AMS_SHADOW, true, 5, 9000, 8601, 0) && agc2_look_due(AMS_SHADOW, true, 5, 9000, 8600, 0) && !agc2_look_due(AMS_ALL, true, 5, 9000, 0, 240) && !agc2_look_due(AMS_CAPTURE, true, 5, 9000, 0, 0));
    // no look at a slow job before the healthy sample is over (owner 2026-12-25: a hang on the Google page must not be blamed on our writes)
    CHECK(!agc2_look_due(AMS_ALL, false, 5, 9000, 0, 0) && !agc2_sample_over(AMS_ALL, AGC2_SAMPLE_AT - 1, 0, 1) && !agc2_sample_over(AMS_ALL, AGC2_SAMPLE_AT, 0, 0) && !agc2_sample_over(AMS_ALL, AGC2_SAMPLE_AT, 99, 0)
          && agc2_sample_over(AMS_ALL, AGC2_SAMPLE_AT, 100, 0) && agc2_sample_over(AMS_ALL, AGC2_SAMPLE_AT, 1, 1) && agc2_sample_over(AMS_SHADOW, AGC2_SAMPLE_AT, 0, 0) && !agc2_sample_over(AMS_SHADOW, AGC2_SAMPLE_AT - 1, 0, 0));
    CHECK(agc2_gate_at(false, 0x12, 0) && agc2_gate_at(false, NAC_INT0, 0) && !agc2_gate_at(true, 0x81c, 0x1000) && !agc2_gate_at(true, 0x81c, 0) && !agc2_gate_at(false, 0x900, 0) && !agc2_gate_at(true, 0x8f8, 0x7005));
    // each switch turns on its own part only
    CHECK(!agc2_watch(AMS_ALL & ~(AMS_CAPTURE | AMS_SHADOW)) && agc2_watch(AMS_CAPTURE) == NAC_WATCH_CAPTURE && agc2_watch(AMS_SHADOW) == NAC_WATCH_SHADOW);
    // verdicts
    NacSample s = {}; NacWatch w = {};
    CHECK(agc2_capture_verdict(AMS_ALL & ~AMS_CAPTURE, 5, 0, 1, 1, &s) == 0 && agc2_capture_verdict(AMS_CAPTURE, 0, 0, 0, 0, &s) == 0 && agc2_capture_verdict(AMS_CAPTURE, 1, 0, 0, 0, &s) == -874);
    CHECK(agc2_capture_verdict(AMS_CAPTURE, 1, 1, 0, 0, &s) == 1 && agc2_capture_verdict(AMS_CAPTURE, 0, 0, 1, 0, &s) == -876);
    CHECK(agc2_capture_verdict(AMS_CAPTURE, 1, 1, 0, 1, &s) == -880);   // gr2b: the capture could not read a mapped buffer
    s.done = 2; CHECK(agc2_capture_verdict(AMS_CAPTURE, 1, 1, 0, 0, &s) == -875); s.done = 1; CHECK(agc2_capture_verdict(AMS_CAPTURE, 0, 0, 0, 0, &s) == 1);
    s.left = 1; CHECK(agc2_capture_verdict(AMS_CAPTURE, 0, 0, 0, 0, &s) == -876);
    const uint32_t good[4] = {10, 7, 1, 2}, none[4] = {10, 8, 0, 2}, bad[4] = {10, 7, 0, 2};
    CHECK(agc2_killed_verdict(AMS_KILLED, good) == 1 && !agc2_killed_verdict(AMS_KILLED, none) && agc2_killed_verdict(AMS_KILLED, bad) == -879 && !agc2_killed_verdict(AMS_CAPTURE, bad));
    CHECK(!agc2_shadow_verdict(AMS_SHADOW, &w)); w.slow_count = 1; CHECK(agc2_shadow_verdict(AMS_SHADOW, &w) == 1); w.wrong = 1; CHECK(agc2_shadow_verdict(AMS_SHADOW, &w) == -878 && !agc2_shadow_verdict(AMS_CAPTURE, &w));
    CHECK(agc2_ended(AMS_KILLED, 5, 2) == 7 && agc2_ended(AMS_CAPTURE, 5, 2) == 5);
    // the slow rows: each once, what both rules say, a list that ran over
    w = {}; uint32_t shown = 0;
    w.slow[0] = {4545, nat_tag_host("com.appl"), 2600, 2000, 2100, 2, 0, 2100, 0, 5, 0, 2}; w.slow[1] = {4600, nat_tag_host("backboar"), 3100, 2000, 0, 0, 0, 0, 6, 6, 0, 1}; w.slow_count = 2;
    agc2_slow_rows(&w, &shown); CHECK(shown == 2 && has("slow job fence 4545 of com.appl: 2600 ms, KILLED") && has("old rule: HANG at 2000 ms; new rule: HANG at 2100 ms (not moving)"));
    CHECK(has("fence 4600 of backboar: 3100 ms, finished by itself; old rule: HANG at 2000 ms; new rule: slow; moved 6 of 6") && !has("-878"));
    out.clear(); agc2_slow_rows(&w, &shown); CHECK(out.empty());
    w.slow_count = 2 + NAC_SLOW_ROWS + 3; agc2_slow_rows(&w, &shown); CHECK(shown == w.slow_count && has("3 slow jobs not shown"));
    w.slow[0].end = 1; out.clear(); agc2_slow_row(&w.slow[0]); CHECK(has("code -878"));
    // a full capture at its limits, every string from the phone at its longest
    out.clear(); memset(&c, 0, sizeof c);
    c.ok = 1; c.fence = 4545; c.done = 4544; c.last = 4552; c.pid = 321; memset(c.name, 'n', sizeof c.name); c.tag = c.before_tag = ~0ull; c.jobs = NAC_JOBS; c.ib_count = NAC_IBS + 5; c.windows = NAC_WINDOWS; c.waits = NAC_WAITS;
    for (auto &r : c.regs) {memset(&r, 0xff, sizeof r); r.refused = 0;}
    for (unsigned i = 0; i < NAC_WINDOWS; ++i) {NacWindow &q = c.window[i]; q.ok = 1; q.pipe = i / 7; q.level = i % 7 ? (i % 7 + 1) / 2 : 0; q.source = i % 7 ? !(i % 2) : 0; q.n = NAC_WORDS; q.stop = NAC_BACK; q.first = 0x1000 * i; q.pos.base = ~0ull; q.at = q.before = -1; memset(q.word, 0xff, sizeof q.word);}
    c.window[2].first = c.window[1].first; c.window[3].ok = 0; c.window[4].ok = 0; c.window[4].unread = 1; CHECK(agc2_unread(&c) == 1);
    c.window[1].word[27] = 0x70bc8005 | 0; c.window[1].at = 27;
    for (auto &x : c.wait) {x.w = {1, 3, 0x55, 0xffffffff, 0x1234000}; x.cpu = 0x55; x.ram = 0x44; x.over = 1; x.live = 1; x.late = 1; x.history = 1; x.last.kind = NAC_UNMAPPED;}
    c.wait[1].live = 2; c.wait[2].live = 0; c.wait[3].w.kind = 2;
    c.life.n = NAC_LIFE_ROWS; for (unsigned i = 0; i < NAC_LIFE_ROWS; ++i) {c.life.cls[i] = 1 + i % 6; c.life.row[i].kind = 1 + i % 3; c.life.row[i].bytes = ~0ull;}
    const agc2_board b = {1234, 763000, {612, 598}, 512};
    agc2_capture_rows(&c, &b, &c, 5000);
    CHECK(has("CPU sees 00000055 (over), RAM 00000044 (not over)") && has("HANG DETECTOR") && has("UNMAPPED WHILE THE JOB COULD STILL USE IT") && has("NO BUFFER of this process there") && has("a buffer is there, READING IT FAILED, code -880") && has("the same place as window 1"));
    CHECK(has("the driver's own fence page") && has("NOTHING MAPPED THERE") && has("mapped AFTER the job was sent") && has(">ffffffff") && has("not visible here") && has("-876") && has("61.2 C 59.8 C"));
    CHECK(longest < 480);
    unsigned rows = 0; for (char x : out) rows += x == '\n';
    // gr2c: BV's way to its place and the groups; not found, not readable, not from the start, commands that do not chain
    CHECK(has("BV stands in no buffer of this process"));
    c.lead_at = c.lead_base = 0x5000; c.lead_unread = 1; out.clear(); agc2_lead_rows(&c); CHECK(has("BV's buffer 5000: READING IT FAILED"));
    c.lead_unread = 0; c.lead_n = 9; c.lead[8] = 0xabcdef01; out.clear(); agc2_lead_rows(&c); CHECK(has("9 words from word 0 to its place; the state groups they set UNKNOWN") && has("lead 0.008 abcdef01\n"));
    c.lead_at = 0x5040; c.groups_known = 1; c.group[2] = {1, 2u << 24 | 1u << 20 | 1u << 22 | 5, 2, 0, 0x9000, {0x11, 0x22}}; c.group[3] = {1, 3u << 24 | 9, 0, 1, 0x9100, {}}; c.group[4] = {0, 4, 4, 0, 0x9200, {}};
    out.clear(); agc2_lead_rows(&c); CHECK(has("from word 16 to its place (not from its start); the state groups they set follow") && has("group 2 at 9000: 5 words, passes bs\n") && has("group 2.000 00000011 00000022\n") && has("group 3 at 9100: 9 words, passes , COULD NOT BE READ") && !has("group 4"));
    // gr2b: the most one capture can print (no two windows alike, every number at its widest): with the log's 20 bytes of time per row under 96 KiB (gr2c: all 64 groups full; until gr2b 48), so 2.3 % of the 4 MiB log
    for (unsigned i = 0; i < NAC_WINDOWS; ++i) {NacWindow &q = c.window[i]; q.ok = 1; q.unread = 0; q.first = i; q.pos.base = ~0ull; q.pos.reached = q.pos.size = ~0u;}
    for (auto &x : c.wait) {x.w.kind = 1; x.live = 1; x.last.iova = x.last.bytes = x.last.page = x.last.handle = ~0ull; x.last.need = x.last.done = ~0u; x.last.imported = 1; x.last.kind = NAC_FREE_ASKED;}
    for (unsigned i = 0; i < NAC_LIFE_ROWS; ++i) {NacLife &e = c.life.row[i]; e.iova = e.page = e.handle = ~0ull; e.need = e.done = ~0u; e.imported = 1; e.kind = NAC_FREE_ASKED; c.life.cls[i] = NAC_L_PAGE;}
    for (auto &x : c.life.total) x = NAC_LIFE;
    c.life.complete = 0; c.life.cut = 1;
    c.lead_n = NAC_LEAD; c.lead_at = c.lead_base = ~0ull; for (unsigned i = 0; i < NAC_GROUPS; ++i) {c.group[i].set = 1; c.group[i].header = 0x70ffffu; c.group[i].n = NAC_GROUP_WORDS; c.group[i].at = ~0ull;}
    out.clear(); agc2_capture_rows(&c, &b, &b, 5000);
    unsigned most = 0; for (char x : out) most += x == '\n';
    const size_t bytes = out.size() + most * 20u;
    CHECK(has("NOT ALL COMPARED") && most > rows && bytes < 96u * 1024u);
    c.regs[0] = {}; c.regs[0].refused = 0x918; c.life = {}; c.waits = 0; c.windows = 0; out.clear(); agc2_capture_rows(&c, &b, &c, 5000);
    CHECK(has("NOT READ: register 0918 refused") && has("no wait at the place") && has("TOO SHORT"));
    out.clear(); s = {}; s.done = 2; agc2_sample_row(&s, 60); CHECK(has("-875")); s.done = 1; s.by = 3; out.clear(); agc2_sample_row(&s, 60); CHECK(has("RIGHT") && has("registers debug") && has(" of ? (pid 0) "));
    s.pid = 327; memcpy(s.name, "com.apple.WebKit.GP", 20); out.clear(); agc2_sample_row(&s, 60); CHECK(has(" of com.apple.WebKit.GP (pid 327) "));
    printf("PASS check-gpu-gr2: %u readable registers, 2 writable; verdicts; slow rows once; a capture is at most %u rows, %zu bytes in the log, the longest %zu characters\n", reads, most, bytes, longest);
    return 0;
}
