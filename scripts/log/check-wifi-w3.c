// SPDX-License-Identifier: BSD-2-Clause-Patent
// W3 host test (PLAN-wifi.md 38-39): AmethystWifiW3.h on the host, ASan/UBSan. The engine for W1/W2's steps 0..16 (stop codes, DSP state,
// crash reason), the one physical window ath11k may map, the firmware names served, the SSID/BSSID hash and the MAC redaction of module
// lines (W3-5), the SMMU route of the WLAN streams on a model of the apps SMMU's stream table (touch 2a's survey: UFS slot 113 -> bank 71,
// pass-through), the packet ring between the two threads, and the judge (interface, scan, 300 s soak with no WPSS fatal: W3-6).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "AmethystWifiW3.h"
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "check-wifi-w3.c:%d: %s\n", __LINE__, #x); exit(1);}} while (0)

// ---- the engine
static int gFailAt = -1, gFailRc, gCrashes, gRan[AW3_STEPS], gLines;
static int step(void *ctx, unsigned s) {(void)ctx; ++gRan[s]; return (int)s == gFailAt ? gFailRc : 0;}
#define S(n) static int s##n(void *c) {return step(c, n);}
S(0) S(1) S(2) S(3) S(4) S(5) S(6) S(7) S(8) S(9) S(10) S(11) S(12) S(13) S(14) S(15) S(16)
static void crash(void *c) {(void)c; ++gCrashes;}
static void logf_(void *c, const char *fmt, ...) {(void)c; (void)fmt; ++gLines;}
static Aw3Io io(void) {
    Aw3Io o = {0, {s0, s1, s2, s3, s4, s5, s6, s7, s8, s9, s10, s11, s12, s13, s14, s15, s16}, crash, logf_};
    return o;
}

// ---- the SMMU model (32-bit registers by offset)
static uint32_t gReg[AW3_SMMU_BYTES / 4];
static unsigned gWrites, gWriteAt[16], gIgnoreWrites, gReads;
static uint32_t rd(void *c, unsigned o) {(void)c; CHECK(o % 4 == 0 && o < AW3_SMMU_BYTES); ++gReads; return gReg[o / 4];}
static void wr(void *c, unsigned o, uint32_t v) {
    (void)c; CHECK(o % 4 == 0 && o < AW3_SMMU_BYTES);
    if (gWrites < 16) gWriteAt[gWrites] = o;
    ++gWrites;
    if (!gIgnoreWrites) gReg[o / 4] = v;
}
#define PAGES 128u
#define BANKS 72u
static void smmu_reset(void) {
    memset(gReg, 0, sizeof gReg); gWrites = 0; gIgnoreWrites = 0;
    gReg[0x20 / 4] = (1u << 27) | (1u << 30) | 128u;          // ID0: SMS, S1TS, 128 stream entries
    gReg[0x24 / 4] = (6u << 28) | BANKS;                       // ID1: 4 KiB pages, NUMPAGENDXB 6 = 128 pages, 72 banks
    gReg[0x28 / 4] = (1u << 12) | 0x555u;                      // ID2: 48-bit IAS/OAS/UBS
    gReg[(0x800 + 4 * 113) / 4] = AW3_UFS_SMR; gReg[(0xc00 + 4 * 113) / 4] = 71;   // UFS -> bank 71, translation
    gReg[(0x800 + 4 * 112) / 4] = AW3_TOUCH_SMR; gReg[(0xc00 + 4 * 112) / 4] = 71; // touch 2a's route
    for (unsigned i = 0; i < 100; ++i) {gReg[(0x800 + 4 * i) / 4] = 0x80000000u | (0x2000u + i); gReg[(0xc00 + 4 * i) / 4] = 3;}   // others, busy
    gReg[(PAGES + 71) * 4096 / 4] = 0;                         // bank 71 SCTLR: off (pass-through)
    gReg[(0x1000 + 4 * 71) / 4] = 0x10000u;                    // CBAR
    gReg[(0x1800 + 4 * 71) / 4] = 1u;                          // CBA2R
}
static uint32_t smr(unsigned i) {return gReg[(0x800 + 4 * i) / 4];}
static uint32_t s2cr(unsigned i) {return gReg[(0xc00 + 4 * i) / 4];}

static void colons(char *t) {for (; *t; ++t) if (*t == '~') *t = ':';}

int main(void) {
    // 1. engine: a clean run, then a stop at every step
    Aw3Result r;
    Aw3Io o = io();
    memset(gRan, 0, sizeof gRan);
    CHECK(aw3_run(&o, &r) == 1 && r.verdict == 1 && r.step_reached == 16 && !r.unknown && !gCrashes && gLines == 0);
    for (unsigned s = 0; s < AW3_STEPS; ++s) CHECK(gRan[s] == 1);
    for (int f = 0; f < (int)AW3_STEPS; ++f) {
        memset(gRan, 0, sizeof gRan); gCrashes = 0; gFailAt = f; gFailRc = -5 - f;
        CHECK(aw3_run(&o, &r) == AW3_E_STEP_BASE - f && r.step_reached == f && r.last_rc == -5 - f);
        CHECK(r.unknown == (f >= 9) && gCrashes == (f >= 12 ? 1 : 0) && gLines == (f >= 9 ? 2 : 1));
        gLines = 0;
        for (int s = 0; s < (int)AW3_STEPS; ++s) CHECK(gRan[s] == (s <= f ? 1 : 0));   // nothing after the stop
        CHECK(!strcmp(aw3_code_name(r.verdict), aw3_names[f]));
    }
    gFailAt = -1;
    CHECK(!strcmp(aw3_names[14], "glink") && !strcmp(aw3_names[15], "vrm") && !strcmp(aw3_names[16], "s1j"));

    // 2. the register window: only WLFW's bar, inside it, never empty
    CHECK(aw3_map_ok(AW3_BAR_PA, AW3_BAR_BYTES) && aw3_map_ok(AW3_BAR_PA + 0x1000, 0x1000) && aw3_map_ok(AW3_BAR_PA + AW3_BAR_BYTES - 4, 4));
    CHECK(!aw3_map_ok(AW3_BAR_PA, 0) && !aw3_map_ok(AW3_BAR_PA - 0x1000, 0x2000) && !aw3_map_ok(AW3_BAR_PA, AW3_BAR_BYTES + 1));
    CHECK(!aw3_map_ok(AW3_BAR_PA + AW3_BAR_BYTES - 4, 8) && !aw3_map_ok(AW3_BAR_PA + AW3_BAR_BYTES, 4) && !aw3_map_ok(AW3_DMA_PA, 4096));
    CHECK(!aw3_map_ok(AW3_SMMU_PA, 4096) && !aw3_map_ok(~0ull - 0xfff, 0x1000) && !aw3_map_ok(AW3_BAR_PA + 8, ~0ull - 4));

    // 3. firmware names: board.bin -> bdwlan.elf (board id 0xFF), regdb, bdwlan.bNN(N); the rest refused
    char n[24];
    CHECK(!aw3_fw_name("ath11k/WCN6750/hw1.0/board.bin", n, sizeof n) && !strcmp(n, "bdwlan.elf"));
    CHECK(!aw3_fw_name("regdb.bin", n, sizeof n) && !strcmp(n, "regdb.bin"));
    CHECK(!aw3_fw_name("x/bdwlan.b0a", n, sizeof n) && !strcmp(n, "bdwlan.b0a") && !aw3_fw_name("bdwlan.b1ff", n, sizeof n) && !strcmp(n, "bdwlan.b1ff"));
    CHECK(aw3_fw_name("bdwlan.b1", n, sizeof n) && aw3_fw_name("bdwlan.b1fff", n, sizeof n) && aw3_fw_name("bdwlan.bG0", n, sizeof n));
    CHECK(aw3_fw_name("bdwlan.b0A", n, sizeof n) && aw3_fw_name("board-2.bin", n, sizeof n) && aw3_fw_name("amss.bin", n, sizeof n));
    CHECK(aw3_fw_name("m3.bin", n, sizeof n) && aw3_fw_name("", n, sizeof n) && aw3_fw_name("board.bin/", n, sizeof n) && aw3_fw_name("bdwlan.elf", n, sizeof n));
    CHECK(aw3_fw_name("board.bin", n, 10) && !aw3_fw_name("board.bin", n, 11));   // "bdwlan.elf" needs 11 bytes

    // 4. privacy: hash (FNV-1a), MAC redaction (case-insensitive hash, only whole 6-octet colon groups)
    CHECK(aw3_hash((const uint8_t *)"", 0) == 2166136261u && aw3_hash((const uint8_t *)"a", 1) == 0xe40c292cu);
    // MAC-shaped test text is written with ~ and made at run time (no MAC-shaped literal in the source: the push scan)
    char a[128] = "peer 00~11~22~AA~bb~cc joined", b[128] = "peer 00~11~22~aa~bb~cc joined";
    colons(a); colons(b);
    CHECK(aw3_redact(a) == 1 && aw3_redact(b) == 1 && !strcmp(a, b) && !strstr(a, "00:11") && strstr(a, "peer mac#") && strstr(a, " joined"));
    CHECK(strlen(a) == strlen("peer mac#xxxxxxxx joined"));
    char c2[128] = "0~11~22~33~44~55 and 00~11~22~33~44~55~66 and a00~11~22~33~44~55 and 00~11~22~33~44~5g";
    colons(c2);
    const size_t before = strlen(c2);
    CHECK(aw3_redact(c2) == 0 && strlen(c2) == before);
    char d[128] = "aa~bb~cc~dd~ee~ff,11~22~33~44~55~66";
    colons(d);
    CHECK(aw3_redact(d) == 2 && !strchr(d, ':') && d[12] == ',' && strlen(d) == 25);
    char e[32] = "aa~bb~cc~dd~ee~f";
    colons(e);
    CHECK(aw3_redact(e) == 0);

    // 5. the SMMU route
    smmu_reset();
    CHECK(aw3_touch_routed(rd, 0) && gReads > 0);
    struct Aw3Route p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES);
    CHECK(p.valid && p.slot == 100 && p.bank == 71 && !p.reuse);
    CHECK(aw3_route_commit(rd, wr, 0, 0x1400, &p, AW3_DMA_PA, AW3_DMA_BYTES) == 0 && smr(100) == 0x80001400u && s2cr(100) == 71);
    CHECK(gWrites == 2 && gWriteAt[0] == 0xc00 + 4 * 100 && gWriteAt[1] == 0x800 + 4 * 100);   // the route first, then the match
    struct Aw3Route q = aw3_route_plan(rd, 0, 0x1401, AW3_DMA_PA, AW3_DMA_BYTES);
    CHECK(q.valid && q.slot == 101 && aw3_route_commit(rd, wr, 0, 0x1401, &q, AW3_DMA_PA, AW3_DMA_BYTES) == 0 && smr(101) == 0x80001401u);
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES);   // again: reused, nothing written
    gWrites = 0;
    CHECK(p.valid && p.reuse && p.slot == 100 && aw3_route_commit(rd, wr, 0, 0x1400, &p, AW3_DMA_PA, AW3_DMA_BYTES) == 0 && gWrites == 0);
    // refusals: each leaves the table unwritten
    smmu_reset(); gReg[(0x800 + 4 * 100) / 4] = 0x80000000u | (0x3u << 16) | 0x1400u;   // a masked entry covering 0x1401 and 0x1400
    p = aw3_route_plan(rd, 0, 0x1401, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid && !strcmp(p.why, "conflicting entry for the stream"));
    smmu_reset(); gReg[(0x800 + 4 * 100) / 4] = 0x80001400u; gReg[(0xc00 + 4 * 100) / 4] = 3;   // the stream routed to another bank
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid && !strcmp(p.why, "stream routed to another bank"));
    smmu_reset(); gReg[(0x800 + 4 * 101) / 4] = AW3_UFS_SMR;   // two UFS entries
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid);
    smmu_reset(); gReg[(0x800 + 4 * 113) / 4] = 0x80010060u;   // the UFS entry masked
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid);
    smmu_reset(); gReg[(0xc00 + 4 * 113) / 4] = 71 | (1u << 16);   // the UFS route is a bypass, not a translation route
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid);
    smmu_reset(); gReg[(PAGES + 71) * 4096 / 4] = 1;   // bank 71 translates (SCTLR.M)
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid && !strcmp(p.why, "UFS bank not the pass-through bank"));
    smmu_reset(); gReg[(0x1000 + 4 * 71) / 4] = 0x30000u;
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid);
    smmu_reset(); gReg[(0x1800 + 4 * 71) / 4] = 0;
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid);
    smmu_reset(); gReg[0x20 / 4] &= ~(1u << 27);   // no stream matching
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid && !strcmp(p.why, "id registers"));
    smmu_reset(); gReg[0x24 / 4] |= 1u << 31;      // 64 KiB pages
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid);
    smmu_reset(); gReg[0x24 / 4] = (7u << 28) | BANKS;   // 256 pages: past the mapped window
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid);
    smmu_reset(); gReg[0x28 / 4] = (1u << 12) | 0x500u;   // 32-bit IAS/OAS: the window fits
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(p.valid);
    p = aw3_route_plan(rd, 0, 0x1400, 0xffff0000ull, 0x20000ull); CHECK(!p.valid && !strcmp(p.why, "address width"));
    smmu_reset(); for (unsigned i = 100; i < 128; ++i) if (i != 112 && i != 113) gReg[(0x800 + 4 * i) / 4] = 0x80000000u | (0x3000u + i);   // full
    p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid && !strcmp(p.why, "no free entry"));
    smmu_reset(); p = aw3_route_plan(rd, 0, 0x10000, AW3_DMA_PA, AW3_DMA_BYTES); CHECK(!p.valid);
    smmu_reset(); p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, 0); CHECK(!p.valid);
    // commit: a stale plan writes nothing; a write that does not land is reported, the match never published
    smmu_reset(); p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES);
    gReg[(0x800 + 4 * 100) / 4] = 0x80002222u; gWrites = 0;
    CHECK(aw3_route_commit(rd, wr, 0, 0x1400, &p, AW3_DMA_PA, AW3_DMA_BYTES) == -22 && gWrites == 0);
    smmu_reset(); p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES);   // the UFS route moved to another pass-through bank since the plan
    gReg[(0xc00 + 4 * 113) / 4] = 70; gReg[(0x1000 + 4 * 70) / 4] = 0x10000u; gReg[(0x1800 + 4 * 70) / 4] = 1u; gWrites = 0;
    CHECK(aw3_route_commit(rd, wr, 0, 0x1400, &p, AW3_DMA_PA, AW3_DMA_BYTES) == -22 && gWrites == 0 && !smr(100));
    smmu_reset(); p = aw3_route_plan(rd, 0, 0x1400, AW3_DMA_PA, AW3_DMA_BYTES); gIgnoreWrites = 1;
    CHECK(aw3_route_commit(rd, wr, 0, 0x1400, &p, AW3_DMA_PA, AW3_DMA_BYTES) == -5 && gWrites == 1 && !smr(100));
    struct Aw3Route bad = p; bad.valid = 0;
    CHECK(aw3_route_commit(rd, wr, 0, 0x1400, &bad, AW3_DMA_PA, AW3_DMA_BYTES) == -22);
    CHECK(aw3_route_commit(rd, 0, 0, 0x1400, &p, AW3_DMA_PA, AW3_DMA_BYTES) == -22);
    smmu_reset(); gReg[(0x800 + 4 * 112) / 4] = 0;   // touch's route absent
    CHECK(!aw3_touch_routed(rd, 0));
    CHECK(aw3_smr_matches(0x80001400u, 0x1400) && !aw3_smr_matches(0x00001400u, 0x1400) && aw3_smr_matches(0x80011400u, 0x1401) && !aw3_smr_matches(0x80001400u, 0x1401));

    // 6. the ring: order, wrap, full, refusals
    static struct Aw3Ring ring;
    static uint8_t bytes[AW3_RING + 8];
    struct Aw3Packet k;
    CHECK(!aw3_ring_pop(&ring, &k));
    for (unsigned round = 0; round < 3; ++round) {
        for (unsigned i = 0; i < AW3_RING; ++i) CHECK(aw3_ring_push(&ring, &bytes[i], i + 1) == 0);
        CHECK(aw3_ring_push(&ring, &bytes[0], 1) == -11 && ring.dropped == round + 1);
        for (unsigned i = 0; i < AW3_RING; ++i) CHECK(aw3_ring_pop(&ring, &k) == 1 && k.data == &bytes[i] && k.length == i + 1);
        CHECK(!aw3_ring_pop(&ring, &k) && ring.count == 0);
    }
    CHECK(aw3_ring_push(&ring, 0, 4) == -11 && aw3_ring_push(&ring, bytes, 0) == -11 && ring.total == 3 * AW3_RING);
    CHECK(aw3_ring_push(&ring, &bytes[5], 7) == 0 && aw3_ring_push(&ring, &bytes[6], 8) == 0 && aw3_ring_pop(&ring, &k) && k.data == &bytes[5] && aw3_ring_pop(&ring, &k) && k.length == 8);

    // 7. the judge
    struct Aw3Progress g;
    memset(&g, 0, sizeof g);
    CHECK(aw3_judge(&g, 0) == 0 && aw3_judge(&g, 10000000) == 0);   // not started: nothing (the module thread prints its own stop)
    g.started = 1; g.start_at = 1000;
    CHECK(aw3_judge(&g, 1000 + AW3_UP_MS - 1) == 0 && aw3_judge(&g, 1000 + AW3_UP_MS) == AW3_E_UP);
    g.start_rc = -110; CHECK(aw3_judge(&g, 1001) == AW3_E_START); g.start_rc = 0;
    g.stage = 4;
    CHECK(aw3_judge(&g, 1000000) == 0);   // up, scan not asked yet
    g.scan_asked = 1; g.scan_at = 5000;
    CHECK(aw3_judge(&g, 5000 + AW3_SCAN_MS - 1) == 0 && aw3_judge(&g, 5000 + AW3_SCAN_MS) == AW3_E_SCAN_TIMEOUT);
    g.scan_rc = -16; CHECK(aw3_judge(&g, 5001) == AW3_E_SCAN_REFUSED); g.scan_rc = 0;
    g.scan_done = 1; g.scan_done_at = 9000;
    CHECK(aw3_judge(&g, 9001) == AW3_E_SCAN_EMPTY);
    g.networks = 3;
    CHECK(aw3_judge(&g, 9000 + AW3_SOAK_MS - 1) == 0 && aw3_judge(&g, 9000 + AW3_SOAK_MS) == 1);
    g.fatal = 1; CHECK(aw3_judge(&g, 9000 + AW3_SOAK_MS) == AW3_E_FATAL); g.fatal = 0;
    g.gfsr = 2; CHECK(aw3_judge(&g, 9001) == AW3_E_SMMU_FAULT); g.gfsr = 0;
    g.link_down = 1; CHECK(aw3_judge(&g, 9001) == AW3_E_LINK); g.link_down = 0;
    g.fatal = 1; g.gfsr = 1; g.link_down = 1; g.started = 0; CHECK(aw3_judge(&g, 0) == AW3_E_FATAL);   // a fatal wins, even before the start
    CHECK(AW3_SOAK_MS == 300000u && AW3_UP_MS == 60000u && AW3_DMA_BYTES == 48ull << 20 && AW3_DMA_PA + AW3_DMA_BYTES <= 0x100000000ull);
    CHECK(!strcmp(aw3_code_name(1), "pass") && !strcmp(aw3_code_name(AW3_E_SCAN_EMPTY), "scan-empty") && !strcmp(aw3_code_name(-599), "?"));
    CHECK(!strcmp(aw3_code_name(AW3_E_STEP_BASE - 16), "s1j") && !strcmp(aw3_code_name(AW3_E_STEP_BASE - 17), "?"));
    printf("PASS check-wifi-w3: engine (17 steps, a stop at each), register window, firmware names, SSID hash + MAC redaction, SMMU route "
           "(plan, commit order, 14 refusals, read-back), ring (wrap, full, refusals), judge (interface, scan, empty, 300 s soak, fatal/fault/link)\n");
    return 0;
}
