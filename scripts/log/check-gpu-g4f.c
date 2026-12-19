// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G4f (AmethystGpuG4f.h). The REAL ShengGmuColdStart, AdrenoHfi and the real startup builder, then the real ag4f_run, against a simulated
// GMU, with every store asked of ag4f_allow and every read of ag4f_read_allowed, as in the probe. Proves:
//   1 a pass is exactly 173 stores equal to an independently written list, no reset, the release last;
//   2 failures (vote: no reply, error, wrong sequence, corrupt queue; OOB: no ack; GX: stays off, drops; fault bit at each step; a failing access at
//     each of S1..S6; a reset that does not read back) end as PLAN-gpu-G4f.md section 7 says; S6 never without S4;
//   3 the guard refuses altered bandwidth and vote words, other levels, a second vote, S4 before the reply, S6 before S4, other values and offsets,
//     and GPU-block reads while GX is off;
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
        uint32_t *out = m + 2048 + f2h[11];
        out[0] = (3u << 8) | 0x7e;
        out[1] = vote && s.fail == WRONGSEQ ? header ^ (7u << 20) : header;
        out[2] = vote && s.fail == ERRORREPLY ? 5 : 0;
        out[3] = 0xfafafafa;
        f2h[11] = (f2h[11] + 4) % 1024;
        *W(0, AG4F_INTR_INFO) |= 1u;
        if (vote && s.fail == CORRUPT) f2h[3] = 0;
    }
}
static int s_read(void *c, unsigned w, size_t off, uint32_t *v) {
    (void)c;
    if (!ag4f_read_allowed(&s.f, w, (uint32_t)off)) return 1;
    CHECK(w == 0 || (w == 1 && off == 0x404) || w == 3);
    if (w == 3) {++s.rbbm_reads; if (*W(0, AG4F_PWR_CLK_STATUS) & 3) ++s.bad_gpu_reads; if (s.rbbm_reads == 4 && s.fail == GXDROPS) *W(0, AG4F_PWR_CLK_STATUS) = 3;}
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
    if (!ag4f_allow(&s.f, w, (uint32_t)off, v)) return 1;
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
    return 0;
}
static int s_barrier(void *c) {(void)c; return 0;}
static int sv_sha(void *c, const void *b, size_t n, uint8_t d[32]) {(void)c; check_g4d_sha256(b, n, d); return 0;}
static int sv_now(void *c, uint64_t *t) {(void)c; *t = ++s.clock; return 0;}
static int sv_wait(void *c, unsigned us) {(void)c; s.clock += us; return 0;}

static AdrenoHfiStartupConfig gConfig;
struct run_out {ShengGmuStatus status; ShengGmuStartupResult r; struct ag4f_result x; int cold;};
static void sim_reset(enum failure fail, unsigned at) {
    for (unsigned w = 0; w < 5; ++w) free(s.win[w]);
    memset(&s, 0, sizeof s);
    for (unsigned w = 0; w < 5; ++w) {s.words[w] = sheng_gmu_window_bytes[w] / 4; s.win[w] = calloc(s.words[w] ? s.words[w] : 1, 4);}
    s.fail = fail; s.fail_ring = at;
    *W(0, OFF(REG_GMU_CM3_SYSRESET)) = 1;
    *W(0, OFF(REG_GMU_CM3_CFG)) = 0x4052;
    *W(0, AG4F_PWR_CLK_STATUS) = 3;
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
    return ag4f_verdict(&s.f, o->cold, &o->x);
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
    // the fixture DB gives exactly the phone's bandwidth table, and level 1 is the one the plan names
    static uint32_t bw[159]; uint32_t id; size_t words;
    CHECK(AdrenoHfiStartupEncode(&gConfig, AdrenoHfiStageBandwidth, &id, bw, 159, &words) == AdrenoHfiStartupSuccess && words == 159);
    for (unsigned i = 0; i < 159; ++i) if (bw[i] != ag4f_bandwidth_table[i]) {fprintf(stderr, "bandwidth word %u: built %08x, phone %08x\n", i, bw[i], ag4f_bandwidth_table[i]); return 1;}
    CHECK(ag4f_check_bandwidth(bw) == 0 && gConfig.gpu[1].hz == 264000000ull && gConfig.gpu[1].vote == 0x00380201u && gConfig.gpu_dependency[1] == 0x0fffc2ffu);
    unsigned best = 0; CHECK(ShengGmuPerfVote(1, &best) == 1 && best == 1 && AG4F_VOTE_PERF == 1 && AG4F_VOTE_BW == 1);
    // G7b: the closed level table agrees with what the kit builds from this phone's command DB and with upstream's bandwidth rule
    for (unsigned i = 0; i < AG4F_LEVELS; ++i) {
        const struct ag4f_level *l = &ag4f_levels[i];
        unsigned row = 0;
        CHECK(ag4f_level_for(l->perf) == l && ShengGmuPerfVote(l->perf, &row) == l->perf && row == l->bw);
        CHECK(gConfig.gpu[l->perf].hz == l->khz * 1000ull && gConfig.gpu[l->perf].vote == l->vote && gConfig.gpu_dependency[l->perf] == l->dep);
        for (unsigned k = 0; k < 3; ++k) CHECK(ag4f_bandwidth_table[39 + 8 * (l->bw - 1) + k] == l->row[k]);
    }
    CHECK(AG4F_LEVELS == 3 && ag4f_level_for(6)->khz == 763000u);
    // G8d: the raised entry = 763 MHz's performance words with bandwidth row 7 of the phone's table (words 87-89), above row 5
    CHECK(ag4f_raised.perf == 6 && ag4f_raised.bw == 7 && ag4f_raised.khz == 763000u && ag4f_raised.vote == ag4f_levels[2].vote && ag4f_raised.dep == ag4f_levels[2].dep);
    for (unsigned k = 0; k < 3; ++k) CHECK(ag4f_bandwidth_table[39 + 8 * (ag4f_raised.bw - 1) + k] == ag4f_raised.row[k] && 39 + 8 * 6 + k == 87 + k);
    CHECK(!ag4f_level_for(7) && ag4f_level_for(ag4f_raised.perf) == &ag4f_levels[2] && ag4f_vote_level(AG4F_RAISED) == &ag4f_raised);
    for (unsigned perf = 0; perf < 32; ++perf) CHECK(!!ag4f_level_for(perf) == (perf == 1 || perf == 3 || perf == 6));
    CHECK(ag4f_bandwidth_table[39] == 0x60fe43f9u && ag4f_bandwidth_table[40] == 0x629b8a6eu && ag4f_bandwidth_table[41] == 0x60000004u);
    CHECK(AG4F_STORES == 173u && AG4F_VOTE_HEADER == ((5u << 20) | (4u << 8) | 30u));
    // ---- 1: the pass ----
    struct run_out o; static struct logent ex[256];
    sim_reset(NONE, 0);
    CHECK(run(&o) == 1 && o.cold && o.x.step == 8 && !o.x.failed && o.x.rbbm_read == 4 && s.bad_gpu_reads == 0);
    CHECK(o.x.gx_before == 3 && o.x.gx_after == 0 && o.x.gx_later == 0 && o.x.wire_header == 0x0050041eu && o.x.fw_error == 0 && s.bells == 5);
    unsigned n = expect_list(ex);
    CHECK(n == 168);
    n -= 1;   // G4f makes no reset after the four startup commands
    static const struct logent tail[6] = {{0,0x47644,0xffffffffu},{0,0x4764c,0xff7fffffu},{0,0x47650,1},{0,0x47650,0x40000000u},{0,0x47644,0x80000000u},{0,0x47650,0x80000000u}};
    for (unsigned i = 0; i < 6; ++i) ex[n++] = tail[i];
    CHECK(n == 173 && s.nlog == 173 && ag4f_total_stores(&s.f) == 173 && s.load.refused == 0);
    for (unsigned i = 0; i < 173; ++i) CHECK(s.log[i].w == ex[i].w && s.log[i].off == ex[i].off && s.log[i].value == ex[i].value);
    CHECK(count_value(0x47000, 1) == 1 && s.released);   // the only SYSRESET = 1 is the load's held-reset config store; the core stays running
    CHECK(*W(0, 0x47000) == 0);
    {struct ag4f_result w = o.x; w.fw_error = 1; CHECK(ag4f_verdict(&s.f, 1, &w) == -44); w = o.x; w.rbbm_read = 3; CHECK(ag4f_verdict(&s.f, 1, &w) == -44);
     w = o.x; w.step = 7; CHECK(ag4f_verdict(&s.f, 1, &w) == -44); CHECK(ag4f_verdict(&s.f, 0, &o.x) == -44);}
    // ---- 3: refusals ----
    unsigned refusals = 0;
    {
        static const struct {unsigned w; uint32_t off, value;} bad[] = {{0,0x47650,1},{0,0x47650,0x40000000u},{0,0x47650,0x80000000u},{0,0x47650,0x20000000u},
            {0,0x47644,0xffffffffu},{0,0x47644,1},{0,0x47644,0x80000000u},{0,0x4764c,0xff7fffffu},{0,0x4764c,0},{3,0xf000,0x20023000u},{1,0x404,0},{0,0x47000,0}};
        for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i, ++refusals) {s.load.refused = 0; CHECK(!ag4f_allow(&s.f, bad[i].w, bad[i].off, bad[i].value) && s.load.refused == 1);}
    }
    // G7b: a guard set to level 3 takes only level 3's vote, and the level-1 guard does not take it
    {
        struct ag4d_guard d = s.load; struct ag4e_guard e = s.g; struct ag4f_guard f;
        d.refused = 0; e.load = &d; e.queue = mem_hfi;
        uint32_t *vote = mem_hfi + 1024 + AG4F_VOTE_AT;
        const uint32_t was[2] = {vote[2], vote[3]};
        CHECK(was[0] == 1 && was[1] == 1);
        for (unsigned set = 0; set < AG4F_LEVELS; ++set)
            for (unsigned perf = 0; perf < 8; ++perf)
                for (unsigned bw = 0; bw < 8; ++bw, ++refusals) {
                    d.refused = 0; ag4f_init(&f, &e); f.level = &ag4f_levels[set];
                    CHECK(ag4f_allow(&f, 0, 0x47644, 0xffffffffu) && ag4f_allow(&f, 0, 0x4764c, AG4F_MASK_VALUE));
                    vote[2] = perf; vote[3] = bw;
                    CHECK(ag4f_allow(&f, 0, 0x47650, 1) == (perf == ag4f_levels[set].perf && bw == ag4f_levels[set].bw));
                }
        vote[2] = was[0]; vote[3] = was[1];
    }
    // a fresh guard stopped just before each stage store, over the queue the pass left (the vote still in it)
    {
        struct ag4d_guard d = s.load; struct ag4e_guard e = s.g; struct ag4f_guard f;
        d.refused = 0; e.load = &d; e.queue = mem_hfi; ag4f_init(&f, &e);
        CHECK(!ag4f_allow(&f, 0, 0x47650, 1));                  d.refused = 0;   // the vote before S1 and S2
        CHECK(!ag4f_allow(&f, 0, 0x4764c, AG4F_MASK_VALUE));    d.refused = 0;   // S2 before S1
        CHECK(!ag4f_allow(&f, 0, 0x47650, AG4F_OOB_SET));       d.refused = 0;   // S4 before the vote
        CHECK(!ag4f_allow(&f, 0, 0x47650, AG4F_OOB_CLEAR));     d.refused = 0;   // S6 before S4
        CHECK(ag4f_allow(&f, 0, 0x47644, 0xffffffffu) && ag4f_allow(&f, 0, 0x4764c, AG4F_MASK_VALUE));
        uint32_t *vote = mem_hfi + 1024 + AG4F_VOTE_AT;
        for (unsigned i = 0; i < 4; ++i) for (unsigned bit = 0; bit < 2; ++bit, ++refusals) {vote[i] ^= 1u << bit; CHECK(!ag4f_allow(&f, 0, 0x47650, 1) && f.bad_vote == 3); vote[i] ^= 1u << bit; d.refused = 0;}
        vote[2] = 6; vote[3] = 5; CHECK(!ag4f_allow(&f, 0, 0x47650, 1)); vote[2] = 1; vote[3] = 1; d.refused = 0;   // level 6 (V41's)
        mem_hfi[6 + 11] = 220; CHECK(!ag4f_allow(&f, 0, 0x47650, 1) && f.bad_vote == 2); mem_hfi[6 + 11] = 216; d.refused = 0;
        CHECK(ag4f_allow(&f, 0, 0x47650, 1) && f.vote_rung);
        CHECK(!ag4f_allow(&f, 0, 0x47650, 1)); d.refused = 0;                                                      // a second vote
        const uint32_t end = mem_hfi[18 + 11];
        mem_hfi[18 + 11] = 16; CHECK(!ag4f_allow(&f, 0, 0x47650, AG4F_OOB_SET)); d.refused = 0; mem_hfi[18 + 11] = end;   // S4 before the reply
        mem_hfi[2048 + 16 + 2] = 7; CHECK(!ag4f_allow(&f, 0, 0x47650, AG4F_OOB_SET)); d.refused = 0; mem_hfi[2048 + 16 + 2] = 0;   // error reply
        CHECK(ag4f_allow(&f, 0, 0x47650, AG4F_OOB_SET));
        CHECK(!ag4f_allow(&f, 0, 0x47644, AG4F_OOB_ACK)); d.refused = 0;                                           // S5 before the ack was read
        CHECK(!ag4f_read_allowed(&f, 3, 0x048));                                                                    // GPU block before GX reads on
        ag4f_note_read(&f, 0, AG4F_PWR_CLK_STATUS, 3); CHECK(!ag4f_read_allowed(&f, 3, 0x048));
        ag4f_note_read(&f, 0, AG4F_PWR_CLK_STATUS, 1); CHECK(!ag4f_read_allowed(&f, 3, 0x048));
        ag4f_note_read(&f, 0, AG4F_PWR_CLK_STATUS, 0); CHECK(ag4f_read_allowed(&f, 3, 0x048) && !ag4f_read_allowed(&f, 3, 0x04c) && !ag4f_read_allowed(&f, 3, 0xf000));
        ag4f_note_read(&f, 0, AG4F_PWR_CLK_STATUS, 2); CHECK(!ag4f_read_allowed(&f, 3, 0x048));
        d.refused = 3; CHECK(ag4f_allow(&f, 0, 0x47650, AG4F_OOB_CLEAR));                                           // the release stays possible after refusals
        CHECK(!ag4f_allow(&f, 0, 0x47650, AG4F_OOB_CLEAR));                                                          // once
        refusals += 14;
    }
    // altered bandwidth words stop the second ring (and the load's rings are counted)
    for (unsigned i = 0; i < 159; ++i, ++refusals) {
        struct ag4d_guard d = s.load; struct ag4e_guard e = s.g; struct ag4f_guard f;
        d.refused = 0; d.post_pass = 0; e.load = &d; e.queue = mem_hfi; e.rings = 1; ag4f_init(&f, &e);
        const uint32_t saved = mem_hfi[6 + 11]; mem_hfi[6 + 11] = 204;
        mem_hfi[1024 + 44 + 1 + i] ^= 1u << 2;
        CHECK(!ag4f_allow(&f, 0, 0x47650, 1) && e.rings == 1 && e.bad_ring == 2 && e.bad_word == 200);
        mem_hfi[1024 + 44 + 1 + i] ^= 1u << 2; d.refused = 0;
        CHECK(ag4f_allow(&f, 0, 0x47650, 1) && e.rings == 2);
        mem_hfi[6 + 11] = saved;
    }
    // ---- 2: failures ----
    static const struct {enum failure f; unsigned at; int want; unsigned oob; const char *name;} fails[] = {
        {NOREPLY, 0, -36, 0, "vote no reply"}, {ERRORREPLY, 0, -46, 0, "vote error"}, {WRONGSEQ, 0, -36, 0, "vote wrong seq"}, {CORRUPT, 0, -45, 0, "corrupt queue"},
        {NOACK, 0, -49, 1, "no ack"}, {GXOFF, 0, -50, 1, "gx stays off"}, {GXDROPS, 0, -50, 1, "gx drops"},
        {FAULT_AT, 1, -47, 0, "fault after S1"}, {FAULT_AT, 2, -47, 0, "fault after S2"}, {FAULT_AT, 3, -47, 0, "fault after S3"}, {FAULT_AT, 4, -47, 1, "fault after S4"},
        {FAULT_AT, 5, -47, 1, "fault after S5"}, {FAULT_AT, 6, -47, 1, "fault after S6"},
        {STOREFAIL, 1, -37, 0, "S1 access"}, {STOREFAIL, 2, -37, 0, "S2 access"}, {STOREFAIL, 3, -45, 0, "S3 access"}, {STOREFAIL, 4, -37, 0, "S4 access"},
        {STOREFAIL, 5, -37, 1, "S5 access"}, {STOREFAIL, 6, -37, 1, "S6 access"}, {STUCKRESET, 0, -42, 1, "reset not verified"}};
    for (unsigned i = 0; i < sizeof fails / sizeof *fails; ++i) {
        sim_reset(fails[i].f, fails[i].at);
        const int got = run(&o);
        if (got != fails[i].want) {fprintf(stderr, "%s: verdict %d, want %d (failed=%u step=%u)\n", fails[i].name, got, fails[i].want, o.x.failed, o.x.step); return 1;}
        CHECK(o.cold && count_value(0x47650, AG4F_OOB_SET) == fails[i].oob && s.bad_gpu_reads == 0);
        const unsigned s6_fails = fails[i].f == STOREFAIL && fails[i].at == 6;
        CHECK(count_value(0x47650, AG4F_OOB_CLEAR) == (s6_fails ? 0u : fails[i].oob));            // S6 iff S4 (unless S6 itself cannot be stored)
        CHECK(o.x.release_failed == s6_fails);
        CHECK(s.log[s.nlog - 1].off == 0x47000 && s.log[s.nlog - 1].value == 1 && o.x.reset_asserted);
        CHECK(o.x.reset_verified == (fails[i].f != STUCKRESET));
    }
    // a failed cold start keeps G4e's behaviour and never reaches the vote
    sim_reset(NONE, 0); s.never_fw_ready = 1; CHECK(run(&o) == -36 && !o.cold && s.bells == 0 && count_value(0x47650, AG4F_OOB_SET) == 0);
    printf("PASS check-gpu-g4f: 173 stores = independent list, no reset, release last; %zu failure cases end as section 7; %u refusals; fixture table = the phone's\n",
           sizeof fails / sizeof *fails, refusals);
    return 0;
}
