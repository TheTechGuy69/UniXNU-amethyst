// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G5-0 (AmethystGpuG5.h): G4f's sequence (the real ShengGmuColdStart, AdrenoHfi and ag4f_run), then the real ag5_slumber, against a
// simulated GMU, with every store asked of ag5_allow and every read of ag5_read_allowed, as in the probe. Proves:
//   1 a pass is exactly 185 stores: G4f's 173 and the 12 slumber stores in Linux's order, written out independently;
//   2 every wait failing, every slumber access failing, a fault bit, a reset or GX that does not read as expected: the verdict, the CM3 held in reset,
//     nothing further of the table (but the RSC sleep request is withdrawn);
//   3 refusals: before the release, out of order, other values/offsets/windows, an altered slumber message, RSCC and GPU-block reads out of place;
//   4 the verdicts.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SHENG_GMU_HOST_TEST 1
#include "ShengGmu.h"
#include "ShengGmuSource.h"
#include "ShengGmuFirmware.h"
#include "ShengGmuCommandDb.h"
#include "ShengGmuCommandDbSource.h"
#include "ShengGmuVotes.h"
#include "AdrenoFirmware.h"
#include "AmethystGpuG4e.h"
#include "AmethystGpuG4f.h"
#include "AmethystGpuG5.h"
#include "check-gpu-db-fixture.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
extern void check_g4d_sha256(const uint8_t *bytes, size_t length, uint8_t digest[32]);

#define OFF(r) ag4d_core_offset(r)
enum failure {NONE, NOREPLY, ERRORREPLY, WRONGSEQ, CORRUPT, NOACK, GXOFF, GXDROPS, FAULT_AT, STOREFAIL, STUCKRESET};

struct logent {unsigned w; uint32_t off, value;};
static uint32_t mem_icache[0xffc000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_dummy[0x4000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_debug[0x7000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_log[0x4000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_hfi[0x4000 / 4] __attribute__((aligned(4096)));
enum slfail {SL_NONE, SL_NOT_IDLE, SL_NOACK1, SL_NOACK2, SL_NOREPLY, SL_ERRREPLY, SL_WRONGSEQ, SL_CORRUPT, SL_CXBUSY, SL_NOSLEEP, SL_GXON, SL_FAULT, SL_STORE, SL_RESET};
static enum slfail gSl;
static unsigned gSlAt;      // SL_STORE / SL_FAULT: after or at which slumber store (1..12)
static struct ag5_guard g5;
static struct sim {
    uint32_t *win[5]; size_t words[5];
    struct ag4d_guard load; struct ag4e_guard g; struct ag4f_guard f;
    unsigned bells, rbbm_reads, bad_gpu_reads;
    struct logent log[256]; unsigned nlog;
    enum failure fail; unsigned fail_ring, rings_seen;
    int never_fw_ready, reset_sticks_low, released;
    uint64_t clock;
} s;
static uint32_t *W(unsigned w, uint32_t off) {CHECK(w < 5 && off / 4 < s.words[w]); return &s.win[w][off / 4];}
static void answer(void) {
    uint32_t *m = mem_hfi, *h2f = m + 6, *f2h = m + 18;
    while (h2f[10] != h2f[11]) {
        const uint32_t header = m[1024 + h2f[10]], count = (header >> 8) & 255;
        h2f[10] = (h2f[10] + ((count + 3) & ~3u)) % 1024;
        const int vote = (header & 255) == 30;
        if (vote && s.fail == NOREPLY) continue;
        const int sl = (header & 255) == 33;
        if (sl && gSl == SL_NOREPLY) continue;
        uint32_t *out = m + 2048 + f2h[11];
        out[0] = (3u << 8) | 0x7e;
        out[1] = (vote && s.fail == WRONGSEQ) || (sl && gSl == SL_WRONGSEQ) ? header ^ (7u << 20) : header;
        out[2] = (vote && s.fail == ERRORREPLY) || (sl && gSl == SL_ERRREPLY) ? 5 : 0;
        out[3] = 0xfafafafa;
        f2h[11] = (f2h[11] + 4) % 1024;
        *W(0, AG4F_INTR_INFO) |= 1u;
        if ((vote && s.fail == CORRUPT) || (sl && gSl == SL_CORRUPT)) f2h[3] = 0;
    }
}
static int s_read(void *c, unsigned w, size_t off, uint32_t *v) {
    (void)c;
    if (!ag5_read_allowed(&g5, w, (uint32_t)off)) return 1;
    CHECK(w == 0 || (w == 1 && (off == 0x404 || off == 0x10)) || w == 3);
    if (w == 3 && off != AG5_GBIF_HALT_ACK) {++s.rbbm_reads; if (*W(0, AG4F_PWR_CLK_STATUS) & 3) ++s.bad_gpu_reads; if (s.rbbm_reads == 4 && s.fail == GXDROPS) *W(0, AG4F_PWR_CLK_STATUS) = 3;}
    *v = *W(w, (uint32_t)off);
    if (w == 0 && off == OFF(REG_GMU_CM3_FW_INIT_RESULT) && s.released && !s.never_fw_ready) *v = 0x100;
    if (w == 0 && off == OFF(REG_GMU_CM3_SYSRESET) && s.reset_sticks_low) *v = 0;
    ag4f_note_read(&s.f, w, (uint32_t)off, *v);
    return 0;
}
// s.fail_ring for FAULT_AT: after which of the stage's own stores (1..6) a fatal AO bit appears; for STOREFAIL: which of S1..S6 fails on the bus
static unsigned stage_store(unsigned w, uint32_t off, uint32_t v) {
    if (w != 0) return 0;
    if (off == AG4F_INTR_CLR && v == 0xffffffffu) return 1;
    if (off == AG4F_INTR_MASK) return 2;
    if (off == AG4E_DOORBELL && v == 1 && s.bells >= 4) return 3;
    if (off == AG4E_DOORBELL && v == AG4F_OOB_SET) return 4;
    if (off == AG4F_INTR_CLR && v == AG4F_OOB_ACK) return 5;
    if (off == AG4E_DOORBELL && v == AG4F_OOB_CLEAR) return 6;
    return 0;
}
static int s_write(void *c, unsigned w, size_t off, uint32_t v) {
    (void)c;
    const unsigned mine = stage_store(w, (uint32_t)off, v);
    if (mine && s.fail == STOREFAIL && mine == s.fail_ring) return 1;
    const unsigned next_sl = g5.enabled && g5.next < 12 && w == ag5_plan[g5.next].window && off == ag5_plan[g5.next].offset && v == ag5_plan[g5.next].value ? g5.next + 1 : 0;
    if (next_sl && gSl == SL_STORE && next_sl == gSlAt) return 1;
    if (!ag5_allow(&g5, w, (uint32_t)off, v)) return 1;
    CHECK(s.nlog < 256);
    s.log[s.nlog++] = (struct logent){w, (uint32_t)off, v};
    if (w == 0 && off == AG4F_INTR_CLR) *W(0, AG4F_INTR_INFO) &= ~v; else *W(w, (uint32_t)off) = v;
    if (w == 0 && off == OFF(REG_GMU_CM3_SYSRESET)) s.released = v == 0;
    if (w == 0 && off == OFF(REG_GMU_HFI_CTRL_INIT) && v == 1) *W(0, OFF(REG_GMU_HFI_CTRL_STATUS)) = 1;
    if (w == 0 && off == AG4E_DOORBELL) {
        if (v == 1) {++s.bells; answer();}
        else if (v == AG4F_OOB_SET) {if (s.fail != NOACK && s.fail != STUCKRESET) {*W(0, AG4F_INTR_INFO) |= AG4F_OOB_ACK; if (s.fail != GXOFF) *W(0, AG4F_PWR_CLK_STATUS) = 0;}}
    }
    if (s.fail == FAULT_AT && mine == s.fail_ring) *W(0, AG4F_AO_STATUS) = 1;
    if (s.fail == STUCKRESET && mine == 6) s.reset_sticks_low = 1;
    if (w == 3 && off == AG5_GBIF_HALT) *W(3, AG5_GBIF_HALT_ACK) = (gSl == SL_NOACK1 && v == 1) || (gSl == SL_NOACK2 && v == 2) ? 0 : v;
    if (w == 0 && off == AG5_RSCC_CONTROL_REQ && v == 1) {if (gSl != SL_NOSLEEP) *W(1, AG5_RSC_STATUS0) = AG5_RSC_SLEEP_BIT; if (gSl != SL_GXON) *W(0, AG4F_PWR_CLK_STATUS) = 3;}
    if (next_sl && gSl == SL_FAULT && next_sl == gSlAt) *W(0, AG4F_AO_STATUS) = 1;
    if (next_sl == 9 && gSl == SL_RESET) s.reset_sticks_low = 1;
    return 0;
}
static int s_barrier(void *c) {(void)c; return 0;}
static int sv_sha(void *c, const void *b, size_t n, uint8_t d[32]) {(void)c; check_g4d_sha256(b, n, d); return 0;}
static int sv_now(void *c, uint64_t *t) {(void)c; *t = ++s.clock; return 0;}
static int sv_wait(void *c, unsigned us) {(void)c; s.clock += us; return 0;}

static AdrenoHfiStartupConfig gConfig;
struct run_out {ShengGmuStatus status; ShengGmuStartupResult r; struct ag4f_result x; int cold;};
static struct ag5_result gY;
static void sim_reset(enum failure fail, unsigned at) {
    for (unsigned w = 0; w < 5; ++w) free(s.win[w]);
    memset(&s, 0, sizeof s);
    for (unsigned w = 0; w < 5; ++w) {s.words[w] = sheng_gmu_window_bytes[w] / 4; s.win[w] = calloc(s.words[w] ? s.words[w] : 1, 4);}
    s.fail = fail; s.fail_ring = at;
    *W(0, OFF(REG_GMU_CM3_SYSRESET)) = 1;
    *W(0, OFF(REG_GMU_CM3_CFG)) = 0x4052;
    *W(0, AG4F_PWR_CLK_STATUS) = 3;
    if (gSl == SL_NOT_IDLE) *W(0, AG5_RPMH_POWER_STATE) = 2;
    if (gSl == SL_CXBUSY) *W(0, AG5_CX_BUSY) = AG5_CX_BUSY_BIT;
}
static int io_read(void *c, unsigned w, uint32_t off, uint32_t *v) {(void)c; return s_read(0, w, off, v);}
static int io_write(void *c, unsigned w, uint32_t off, uint32_t v) {(void)c; return s_write(0, w, off, v);}
static void io_delay(void *c, unsigned us) {(void)c; s.clock += us;}
static uint64_t io_now(void *c) {(void)c; return ++s.clock;}
static const struct ag4f_io kIo = {0, io_read, io_write, s_barrier, io_delay, io_now, 0};
// the probe's order: guards, cold start, then the sequence if the start is clean
static int run(struct run_out *o) {
    memset(mem_hfi, 0xa5, sizeof mem_hfi);
    static ShengGmuDevice d;
    memset(&d, 0, sizeof d);
    d.io.read32 = s_read; d.io.write32 = s_write; d.io.barrier = s_barrier;
    for (unsigned w = 0; w < ShengGmuWindows; ++w) d.io.bytes[w] = sheng_gmu_window_bytes[w];
    d.services = (ShengGmuServices){0, sv_sha, sv_now, sv_wait};
    ShengGmuConfig c; memset(&c, 0, sizeof c);
    c.chip_id = SHENG_GMU_CHIP_ID; c.firmware = sheng_gmu_firmware; c.firmware_bytes = sizeof sheng_gmu_firmware; c.poll_budget = 100;
    c.icache = (ShengGmuMemory){mem_icache, sizeof mem_icache, 0x4000};
    c.dummy = (ShengGmuMemory){mem_dummy, sizeof mem_dummy, 0x60000000};
    c.debug = (ShengGmuMemory){mem_debug, sizeof mem_debug, 0x60400000};
    c.log = (ShengGmuMemory){mem_log, sizeof mem_log, 0x60004000};
    c.hfi = (ShengGmuMemory){mem_hfi, sizeof mem_hfi, 0x60008000};
    const AdrenoFirmwareRegion regions[] = {{0, 0x4000, 1}, {0x4000, 0xffc000, 2}, {0x10004000, 0x4000, 3}};
    AdrenoFirmwareBlock blocks[32]; size_t count = 0;
    CHECK(AdrenoFirmwarePlanGmu(sheng_gmu_firmware, sizeof sheng_gmu_firmware, regions, 3, blocks, 32, &count) == AdrenoFirmwareSuccess);
    CHECK(ag4d_init(&s.load, sheng_gmu_firmware, sizeof sheng_gmu_firmware, blocks, count, 0x60008000u, 0x60004000u));
    ag4e_init(&s.g, &s.load, mem_hfi, 0x60008000u);
    ag4f_init(&s.f, &s.g);
    ag5_init(&g5, &s.f);
    memset(&gY, 0, sizeof gY);
    const ShengGmuStartupLimits limits = {1000, 100, 100000, 1000000};
    o->status = ShengGmuColdStart(&d, &c, &gConfig, &limits, &o->r);
    const ShengGmuResult *l = &o->r.load;
    const AdrenoHfiStartupResult *p = &o->r.protocol;
    const struct ag4e_result_view v = {{o->status, l->phase, l->complete_hash_verified, l->reset_verified, l->firmware_ready_observed, l->hfi_ready_observed,
                                        l->firmware_init_result, l->hfi_status},
                                       o->r.protocol_status, o->r.protocol_status != AdrenoHfiStartupInvalid, p->transport_status, p->stage, p->acknowledged_stages,
                                       p->published_commands, o->r.health_status};
    o->cold = o->status == ShengGmuSuccess && ag4f_cold_ok(&s.g, &v);
    memset(&o->x, 0, sizeof o->x);
    if (!o->cold) return ag4e_verdict(&s.g, &v, 0);
    ag4f_run(&kIo, &s.f, &d.hfi, &o->x);
    const int v4f = ag4f_verdict(&s.f, o->cold, &o->x);
    if (v4f != 1) return v4f;
    g5.enabled = 1;
    ag5_slumber(&kIo, &g5, &d.hfi, &gY);
    return ag5_verdict(&g5, &gY);
}
// independent expectation of the 168 stores
static unsigned expect_list(struct logent *out) {
    const AdrenoFirmwareRegion regions[] = {{0, 0x4000, 1}, {0x4000, 0xffc000, 2}, {0x10004000, 0x4000, 3}};
    AdrenoFirmwareBlock b[32]; size_t count = 0;
    CHECK(AdrenoFirmwarePlanGmu(sheng_gmu_firmware, sizeof sheng_gmu_firmware, regions, 3, b, 32, &count) == AdrenoFirmwareSuccess);
    unsigned n = 0;
    out[n++] = (struct logent){0, 0x46fb4, 1}; out[n++] = (struct logent){0, 0x46fb0, 1};
    for (size_t i = 0; i < count; ++i) {
        if (!b[i].bytes || b[i].region_identifier == 2) continue;
        for (uint32_t at = 0; at < b[i].bytes; at += 4) {
            const uint8_t *p = sheng_gmu_firmware + b[i].payload_offset + at;
            const uint32_t word = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
            out[n++] = (struct logent){0, b[i].region_identifier == 1 ? 0x36000u + b[i].address + at : 0x3a000u + (b[i].address - 0x10004000u) + at, word};
        }
    }
    static const struct logent tail[27] = {{0,0x47070,0},{0,0x47004,2},{0,0x47614,0x60008000u},{0,0x47610,1},{0,0x57c44,0x80c808c0u},{0,0x470b4,0x4052},
        {0,0x47728,0x8030000u},{0,0x47720,0x60004003u},{3,0xf00c,0x71e20},{3,0xf010,0x71e20},{3,0xf014,0x71e20},{3,0xf018,0x71e20},{3,0xf000,0x20023000u},
        {3,0xf000,0x20023000u},{0,0x4642c,0x33},{0,0x4603c,1},{0,0x46000,1},{0,0x46004,1},{0,0x47000,1},{0,0x47724,0},{0,0x47000,0},{0,0x47618,1},
        {0,0x47650,1},{0,0x47650,1},{0,0x47650,1},{0,0x47650,1},{0,0x47000,1}};
    for (unsigned i = 0; i < 27; ++i) out[n++] = tail[i];
    return n;
}
static unsigned count_value(uint32_t off, uint32_t value) {unsigned n = 0; for (unsigned i = 0; i < s.nlog; ++i) n += s.log[i].w == 0 && s.log[i].off == off && s.log[i].value == value; return n;}
int main(void) {
    static uint8_t db[SHENG_GMU_COMMAND_DB_BYTES];
    seed_command_db(db);
    ShengGmuVoteInputs in; memset(&in, 0, sizeof in); in.chip_id = SHENG_GMU_CHIP_ID;
    CHECK(ShengGmuCommandDbInputs(db, sizeof db, 1, &in) == ShengGmuDbSuccess);
    CHECK(ShengGmuBuildStartup(&in, &gConfig) == AdrenoHfiStartupSuccess);
    CHECK(AG5_STORES == 185u && AG5_SLUMBER_HEADER == ((6u << 20) | (3u << 8) | 33u));
    // ---- 1: the pass ----
    struct run_out o; static struct logent ex[256];
    gSl = SL_NONE; sim_reset(NONE, 0);
    CHECK(run(&o) == 1 && gY.step == 9 && !gY.failed && gY.reset_verified && gY.gx_after == 3 && gY.wire_header == 0x00600321u && s.bells == 6 && s.bad_gpu_reads == 0);
    unsigned n = expect_list(ex) - 1;
    static const struct logent tail[18] = {{0,0x47644,0xffffffffu},{0,0x4764c,0xff7fffffu},{0,0x47650,1},{0,0x47650,0x40000000u},{0,0x47644,0x80000000u},{0,0x47650,0x80000000u},
        {3,0xf114,1},{3,0xf114,2},{3,0xf114,0},{0,0x48040,0},{0,0x47650,1},{0,0x57c40,0},{0,0x46fb4,1},{0,0x57c18,0xffffffffu},{0,0x4764c,0xffffffffu},{0,0x47000,1},
        {0,0x57c1c,1},{0,0x57c1c,0}};
    for (unsigned i = 0; i < 18; ++i) ex[n++] = tail[i];
    CHECK(n == 185 && s.nlog == 185 && ag5_total_stores(&g5) == 185 && s.load.refused == 0);
    for (unsigned i = 0; i < 185; ++i) CHECK(s.log[i].w == ex[i].w && s.log[i].off == ex[i].off && s.log[i].value == ex[i].value);
    CHECK(*W(0, 0x47000) == 1 && *W(0, 0x57c1c) == 0);
    {struct ag5_result w = gY; w.step = 8; CHECK(ag5_verdict(&g5, &w) == -44); w = gY; w.fw_error = 1; CHECK(ag5_verdict(&g5, &w) == -44);
     w = gY; w.reset_verified = 0; CHECK(ag5_verdict(&g5, &w) == -44); w = gY; w.failed = AG5_GX_ON; w.reset_verified = 0; CHECK(ag5_verdict(&g5, &w) == -42);}
    // ---- 3: refusals ----
    unsigned refusals = 0;
    {
        struct ag4d_guard d = s.load; struct ag4e_guard e = s.g; struct ag4f_guard f = s.f; struct ag5_guard g;
        d.refused = 0; d.post_pass = 0; e.load = &d; e.queue = mem_hfi; f.e = &e; ag5_init(&g, &f);
        // not enabled: G4f's guard decides, which knows none of these
        for (unsigned i = 0; i < 4; ++i, ++refusals) {CHECK(!ag5_allow(&g, 3, 0xf114, 1) || (fprintf(stderr, "x"), 0)); d.refused = 0;}
        g.enabled = 1; f.released = 0; CHECK(!ag5_allow(&g, 3, 0xf114, 1)); d.refused = 0; f.released = 1; ++refusals;      // before the release
        static const struct logent bad[] = {{3,0xf114,2},{3,0xf114,0},{3,0xf114,3},{0,0xf114,1},{3,0xf118,1},{0,0x48040,0},{0,0x47650,1},{0,0x47650,0x40000000u},
            {0,0x57c40,0},{0,0x57c40,1},{0,0x46fb4,1},{0,0x57c18,0xffffffffu},{0,0x4764c,0xffffffffu},{0,0x57c1c,1},{0,0x57c1c,0},{1,0x10,0},{3,0xf000,0},{4,0,0}};
        for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i, ++refusals) {CHECK(!ag5_allow(&g, bad[i].w, bad[i].off, bad[i].value) && g.next == 0); d.refused = 0;}
        CHECK(!ag5_read_allowed(&g, 1, 0x10) && ag5_read_allowed(&g, 3, 0xf118) && !ag5_read_allowed(&g, 3, 0xf11c) && !ag5_read_allowed(&g, 1, 0x14));
        CHECK(ag5_allow(&g, 3, 0xf114, 1) && ag5_allow(&g, 3, 0xf114, 2) && ag5_allow(&g, 3, 0xf114, 0) && ag5_allow(&g, 0, 0x48040, 0) && g.next == 4);
        // the slumber ring only over the exact message
        uint32_t *p = mem_hfi + 1024 + AG5_SLUMBER_AT;
        for (unsigned i = 0; i < 4; ++i, ++refusals) {p[i] ^= 1; CHECK(!ag5_allow(&g, 0, 0x47650, 1) && g.bad_message == 3); p[i] ^= 1; d.refused = 0;}
        mem_hfi[6 + 11] = 216; CHECK(!ag5_allow(&g, 0, 0x47650, 1) && g.bad_message == 2); mem_hfi[6 + 11] = 220; d.refused = 0; ++refusals;
        CHECK(ag5_allow(&g, 0, 0x47650, 1) && g.next == 5);
        CHECK(!ag5_allow(&g, 0, 0x47650, 1)); d.refused = 0; ++refusals;
        CHECK(ag5_allow(&g, 0, 0x47000, 1) && d.post_pass == 1 && g.next == 5);      // recovery reset stays possible
        CHECK(!ag5_allow(&g, 0, 0x57c40, 0) && g.next == 5); ++refusals;             // nothing of the table after a recovery reset
        d.refused = 0; d.post_pass = 0; d.extra_reset = 1; CHECK(!ag5_allow(&g, 0, 0x57c40, 0)); ++refusals; d.extra_reset = 0; d.refused = 0; CHECK(ag5_allow(&g, 0, 0x57c40, 0));
    }
    // ---- 2: failures ----
    static const struct {enum slfail f; unsigned at; int want; unsigned stores; const char *name;} fails[] = {
        {SL_NOT_IDLE,0,-51,0,"not idle"}, {SL_NOACK1,0,-52,1,"no client-halt ack"}, {SL_NOACK2,0,-52,2,"no arb-halt ack"}, {SL_NOREPLY,0,-53,5,"no reply"},
        {SL_ERRREPLY,0,-54,5,"error reply"}, {SL_WRONGSEQ,0,-53,5,"wrong sequence"}, {SL_CORRUPT,0,-54,5,"corrupt queue"}, {SL_CXBUSY,0,-55,7,"cx busy"},
        {SL_NOSLEEP,0,-56,12,"no rsc sleep"}, {SL_GXON,0,-57,12,"gx stays on"}, {SL_FAULT,5,-47,5,"fault during the slumber message"}, {SL_RESET,0,-42,10,"reset not read back"},
        {SL_STORE,1,-37,0,"P1 access"}, {SL_STORE,2,-37,1,"P2"}, {SL_STORE,3,-37,2,"P3"}, {SL_STORE,4,-37,3,"P4"}, {SL_STORE,5,-54,4,"P5 doorbell"}, {SL_STORE,6,-37,5,"P6"},
        {SL_STORE,7,-37,6,"P7"}, {SL_STORE,8,-37,7,"P8"}, {SL_STORE,9,-37,8,"P9"}, {SL_STORE,10,-42,9,"P10: the reset store never lands, so it cannot be verified"}, {SL_STORE,11,-37,10,"P11"}, {SL_STORE,12,-37,11,"P12"}};
    for (unsigned i = 0; i < sizeof fails / sizeof *fails; ++i) {
        gSl = fails[i].f; gSlAt = fails[i].at; sim_reset(NONE, 0);
        const int got = run(&o);
        if (got != fails[i].want || g5.next != fails[i].stores) {fprintf(stderr, "%s: verdict %d (want %d), %u stores (want %u), failed=%u step=%u\n", fails[i].name, got, fails[i].want, g5.next, fails[i].stores, gY.failed, gY.step); return 1;}
        if (fails[i].f != SL_RESET && fails[i].want != -42) CHECK(*W(0, 0x47000) == 1 || fails[i].stores >= 10);   // held in reset (for P11/P12 the table's own reset did it)
        if (fails[i].f == SL_NOSLEEP) CHECK(*W(0, 0x57c1c) == 0);
        CHECK(s.bad_gpu_reads == 0);
    }
    // a failure in G4f's part never reaches the slumber
    gSl = SL_NONE; sim_reset(NOACK, 0); CHECK(run(&o) == -49 && g5.next == 0 && g5.enabled == 0);
    printf("PASS check-gpu-g5: 185 stores = G4f's 173 + Linux's 12-store power-down; %zu failure cases; %u refusals\n", sizeof fails / sizeof *fails, refusals);
    return 0;
}
