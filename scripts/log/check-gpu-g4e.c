// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G4e (AmethystGpuG4e.h). The REAL ShengGmuColdStart (ShengGmu.c), AdrenoHfi.c, AdrenoHfiStartup.c and the real command DB parser and
// startup builder run against a simulated GMU that answers on the response queue, with every store asked of ag4e_allow, as in the probe. Proves:
//   1 a successful cold start + reassert is exactly 168 stores equal to an independently written list; acked 0xc6, 4 commands; the four announced
//     packets have the expected headers and payloads;
//   2 each failure at each of the 4 commands (no reply, error reply, wrong sequence, corrupt response queue, fault bit, HFI ready lost, doorbell access
//     failure) ends with a verified reset, no further ring and the right verdict; failures of the load keep G4d's codes;
//   3 the guard refuses a ring before the plan, a fifth ring, a ring after a reset assert, other values/offsets, and a ring over any altered message
//     (every word of the performance table, core start and start; the structural rules of the bandwidth table; padding, write index, queue header);
//   4 the verdicts, including a failed reassert (-43) and an unverified reset (-42).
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
#include "check-gpu-db-fixture.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
extern void check_g4d_sha256(const uint8_t *bytes, size_t length, uint8_t digest[32]);

#define OFF(r) ag4d_core_offset(r)
enum failure {NONE, NOREPLY, ERRORREPLY, WRONGSEQ, CORRUPT, FAULTBIT, HFILOST, BELLFAIL};
static const char *const kFailure[] = {"none", "no reply", "error reply", "wrong sequence", "corrupt queue", "fault bit", "hfi ready lost", "doorbell access"};

struct logent {unsigned w; uint32_t off, value;};
static uint32_t mem_icache[0xffc000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_dummy[0x4000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_debug[0x7000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_log[0x4000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_hfi[0x4000 / 4] __attribute__((aligned(4096)));
static struct sim {
    uint32_t *win[5]; size_t words[5];
    struct ag4d_guard load; struct ag4e_guard g;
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
        const int hit = s.rings_seen == s.fail_ring;
        if (hit && s.fail == NOREPLY) continue;
        uint32_t *out = m + 2048 + f2h[11];
        out[0] = (3u << 8) | 0x7e;
        out[1] = hit && s.fail == WRONGSEQ ? header ^ (7u << 20) : header;
        out[2] = hit && s.fail == ERRORREPLY ? 5 : 0;
        out[3] = 0xfafafafa;
        f2h[11] = (f2h[11] + 4) % 1024;
        if (hit && s.fail == CORRUPT) f2h[3] = 0;
    }
}
static int s_read(void *c, unsigned w, size_t off, uint32_t *v) {
    (void)c;
    CHECK(w == 0 || (w == 1 && off == 0x404));
    if (!ag4d_read_allowed(&s.load, w, (uint32_t)off)) return 1;
    *v = *W(w, (uint32_t)off);
    if (w == 0 && off == OFF(REG_GMU_CM3_FW_INIT_RESULT) && s.released && !s.never_fw_ready) *v = 0x100;
    if (w == 0 && off == OFF(REG_GMU_CM3_SYSRESET) && s.reset_sticks_low) *v = 0;
    return 0;
}
static int s_write(void *c, unsigned w, size_t off, uint32_t v) {
    (void)c;
    const int bell = w == 0 && off == AG4E_DOORBELL;
    if (bell && s.fail == BELLFAIL && s.rings_seen + 1 == s.fail_ring) return 1;   // the access fails before it is accepted
    if (!ag4e_allow(&s.g, w, (uint32_t)off, v)) return 1;
    CHECK(s.nlog < 256);
    s.log[s.nlog++] = (struct logent){w, (uint32_t)off, v};
    *W(w, (uint32_t)off) = v;
    if (w == 0 && off == OFF(REG_GMU_CM3_SYSRESET)) s.released = v == 0;
    if (w == 0 && off == OFF(REG_GMU_HFI_CTRL_INIT) && v == 1) *W(0, OFF(REG_GMU_HFI_CTRL_STATUS)) = 1;
    if (bell) {
        ++s.rings_seen;
        answer();
        if (s.rings_seen == s.fail_ring && s.fail == FAULTBIT) *W(0, OFF(REG_GMU_AO_HOST_INTERRUPT_STATUS)) = 1;
        if (s.rings_seen == s.fail_ring && s.fail == HFILOST) *W(0, OFF(REG_GMU_HFI_CTRL_STATUS)) = 0;
    }
    return 0;
}
static int s_barrier(void *c) {(void)c; return 0;}
static int sv_sha(void *c, const void *b, size_t n, uint8_t d[32]) {(void)c; check_g4d_sha256(b, n, d); return 0;}
static int sv_now(void *c, uint64_t *t) {(void)c; *t = ++s.clock; return 0;}
static int sv_wait(void *c, unsigned us) {(void)c; s.clock += us; return 0;}

static AdrenoHfiStartupConfig gConfig;
struct run_out {ShengGmuStatus status; ShengGmuStartupResult r; unsigned reassert;};
static void sim_reset(enum failure fail, unsigned ring) {
    for (unsigned w = 0; w < 5; ++w) free(s.win[w]);
    memset(&s, 0, sizeof s);
    for (unsigned w = 0; w < 5; ++w) {s.words[w] = sheng_gmu_window_bytes[w] / 4; s.win[w] = calloc(s.words[w] ? s.words[w] : 1, 4);}
    s.fail = fail; s.fail_ring = ring;
    *W(0, OFF(REG_GMU_CM3_SYSRESET)) = 1;
    *W(0, OFF(REG_GMU_CM3_CFG)) = 0x4052;
}
// the probe's order: guard, cold start, reassert after success
static struct ag4e_result_view run(struct run_out *o) {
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
    const ShengGmuStartupLimits limits = {1000, 100, 100000, 1000000};
    o->status = ShengGmuColdStart(&d, &c, &gConfig, &limits, &o->r);
    o->reassert = 0;
    if (o->status == ShengGmuSuccess) {
        uint32_t rb = 0;
        if (!s_write(0, 0, AG4D_SYSRESET, 1) && !s_read(0, 0, AG4D_SYSRESET, &rb) && rb == 1) o->reassert = 1;
    }
    const ShengGmuResult *l = &o->r.load;
    const AdrenoHfiStartupResult *p = &o->r.protocol;
    return (struct ag4e_result_view){{o->status, l->phase, l->complete_hash_verified, l->reset_verified, l->firmware_ready_observed, l->hfi_ready_observed,
                                      l->firmware_init_result, l->hfi_status},
                                     o->r.protocol_status, o->r.protocol_status != AdrenoHfiStartupInvalid, p->transport_status, p->stage, p->acknowledged_stages,
                                     p->published_commands, o->r.health_status};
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
static unsigned count_bells(void) {unsigned n = 0; for (unsigned i = 0; i < s.nlog; ++i) n += s.log[i].w == 0 && s.log[i].off == 0x47650; return n;}
// message n alone in a fresh view of the queue left by a successful run
static unsigned check_at(unsigned n) {
    struct ag4e_guard g;
    ag4e_init(&g, &s.load, mem_hfi, 0x60008000u);
    unsigned end = 0;
    for (unsigned i = 0; i <= n; ++i) end += ag4e_padded(i);
    const uint32_t saved = mem_hfi[6 + 11];
    if (mem_hfi[6 + 11] == 212) mem_hfi[6 + 11] = end;
    const unsigned bad = ag4e_check_queue(&g, n);
    mem_hfi[6 + 11] = saved;
    return bad;
}
int main(void) {
    // the startup table, from the real parser and builder over the fixture DB
    static uint8_t db[SHENG_GMU_COMMAND_DB_BYTES];
    seed_command_db(db);
    ShengGmuVoteInputs in; memset(&in, 0, sizeof in); in.chip_id = SHENG_GMU_CHIP_ID;
    CHECK(ShengGmuCommandDbInputs(db, sizeof db, 1, &in) == ShengGmuDbSuccess);
    CHECK(ShengGmuBuildStartup(&in, &gConfig) == AdrenoHfiStartupSuccess);
    static uint32_t enc[4][159];
    for (unsigned n = 0; n < 4; ++n) {
        static const AdrenoHfiStartupStage st[4] = {AdrenoHfiStagePerformance, AdrenoHfiStageBandwidth, AdrenoHfiStageCoreStart, AdrenoHfiStageStart};
        uint32_t id; size_t words;
        CHECK(AdrenoHfiStartupEncode(&gConfig, st[n], &id, enc[n], 159, &words) == AdrenoHfiStartupSuccess);
        CHECK(id == ag4e_id[n] && words == ag4e_words[n] && ag4e_check_message(n, enc[n]) == 0);
    }
    CHECK(ag4e_header(0) == 0x00102b0fu && ag4e_header(1) == 0x0020a003u && ag4e_header(2) == 0x0030020eu && ag4e_header(3) == 0x0040010au);
    CHECK(AG4E_STORES == 168u);
    // ---- 1: success ----
    struct run_out o; struct ag4e_result_view v; static struct logent ex[256];
    sim_reset(NONE, 0); v = run(&o);
    CHECK(o.status == ShengGmuSuccess && o.reassert && o.r.protocol_status == AdrenoHfiStartupSuccess && o.r.protocol.stage == AdrenoHfiStageComplete);
    CHECK(o.r.protocol.acknowledged_stages == 0xc6 && o.r.protocol.published_commands == 4 && o.r.health_status == ShengGmuSuccess);
    CHECK(s.g.rings == 4 && s.load.refused == 0 && s.g.queue_refused == 0 && s.load.post_pass == 1 && s.load.extra_reset == 0 && ag4e_stores(&s.g) == 168);
    CHECK(expect_list(ex) == 168 && s.nlog == 168);
    for (unsigned i = 0; i < 168; ++i) CHECK(s.log[i].w == ex[i].w && s.log[i].off == ex[i].off && s.log[i].value == ex[i].value);
    for (unsigned n = 0; n < 4; ++n) CHECK(s.g.packet[n][0] == ag4e_header(n) && !memcmp(s.g.packet[n] + 1, enc[n], 4 * ag4e_words[n]));
    CHECK(enc[0][4 + 3] == 0x00380201u && enc[0][4 + 3 * 9] == 0x01a00d09u && enc[1][31 + 2] == 0x40000000u && enc[1][31 + 8 + 2] == 0x60000004u && enc[2][0] == 0);
    CHECK(ag4e_verdict(&s.g, &v, 1) == 1);
    CHECK(ag4e_verdict(&s.g, &v, 0) == -43);                                   // 4: the reassert failed
    {struct ag4e_result_view w = v; w.acked = 0xc2; CHECK(ag4e_verdict(&s.g, &w, 1) == -44); w = v; w.sent = 3; CHECK(ag4e_verdict(&s.g, &w, 1) == -44);
     w = v; w.stage = 7; CHECK(ag4e_verdict(&s.g, &w, 1) == -44); w = v; w.health = 9; CHECK(ag4e_verdict(&s.g, &w, 1) == -44);}
    // ---- 3: refusals, on the state the successful run left ----
    CHECK(!ag4e_allow(&s.g, 0, 0x47650, 1) && s.load.refused == 1 && s.g.rings == 4);   // a fifth ring (and after the reassert)
    for (unsigned n = 0; n < 4; ++n) CHECK(check_at(n) == 0);
    unsigned altered = 0;
    for (unsigned n = 0, at = 0; n < 4; at += ag4e_padded(n), ++n) {
        uint32_t *packet = mem_hfi + 1024 + at;
        for (unsigned i = 0; i < ag4e_padded(n); ++i) {
            if (n == 1 && i >= 1) break;   // the bandwidth payload: the rules below
            packet[i] ^= 1; CHECK(check_at(n) != 0); packet[i] ^= 1; ++altered;
        }
        CHECK(check_at(n) == 0);
    }
    {
        uint32_t *p = mem_hfi + 1024 + 44 + 1;   // the bandwidth payload
        const struct {unsigned at; uint32_t flip;} bad[] = {{0,1},{1,1},{2,1},{3,1},{4,4},{4,8},{5,4},{6,1},{10,1},{11,1},{12,1},{17,1},{22,1},{23,1},{24,2},
            {26,4},{30,4},{31,0x20000000},{33,4},{31 + 8,0x20000000},{31 + 8,0x80000000},{31 + 8,1},{31 + 8 + 1,0x4000},{31 + 8 + 2,1},{31 + 8 + 2,0x20000000},
            {31 + 8 + 3,1},{31 + 56 + 2,8},{31 + 64,0x40000000},{158,1}};
        for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
            p[bad[i].at] ^= bad[i].flip;
            if (!check_at(1)) {fprintf(stderr, "bandwidth word %u flip %08x accepted\n", bad[i].at, bad[i].flip); return 1;}
            p[bad[i].at] ^= bad[i].flip; ++altered;
        }
        const uint32_t a = p[23]; p[23] = p[24]; CHECK(check_at(1)); p[23] = AG4E_CN0; CHECK(check_at(1)); p[23] = 0; CHECK(check_at(1)); p[23] = a;
        const uint32_t lo = p[31 + 16], hi = p[31 + 8]; p[31 + 16] = (lo & 0xf0000000u) | 1u | (1u << 14); if ((hi & 0x3fffu) > 1) CHECK(check_at(1)); p[31 + 16] = lo;
        CHECK(check_at(1) == 0);
    }
    for (unsigned i = 0; i < 6; ++i) {mem_hfi[i] ^= 1; CHECK(check_at(0)); mem_hfi[i] ^= 1;}
    {static const unsigned q[3] = {0, 1, 3}; for (unsigned i = 0; i < 3; ++i) {mem_hfi[6 + q[i]] ^= 4; CHECK(check_at(0)); mem_hfi[6 + q[i]] ^= 4;}}
    {struct ag4e_guard g; ag4e_init(&g, &s.load, mem_hfi, 0x60008000u); mem_hfi[6 + 11] = 48; CHECK(ag4e_check_queue(&g, 0) == 2);   // write index
     mem_hfi[6 + 11] = 204; CHECK(ag4e_check_queue(&g, 0) != 0); mem_hfi[6 + 11] = 212;}                                            // wrong order
    {struct ag4d_guard fresh; struct ag4e_guard g; sim_reset(NONE, 0); (void)run(&o);   // a full guard to copy the plan from
     fresh = s.load; fresh.next = 100; fresh.post_pass = 0; fresh.refused = 0; ag4e_init(&g, &fresh, mem_hfi, 0x60008000u); mem_hfi[6 + 11] = 44;
     CHECK(!ag4e_allow(&g, 0, 0x47650, 1));                                              // before the plan is complete
     fresh.next = AG4D_PLAN_TOTAL; fresh.refused = 0;
     CHECK(ag4e_allow(&g, 0, 0x47650, 1) && g.rings == 1);                               // the same queue, plan complete: allowed
     g.rings = 0; fresh.post_pass = 1; CHECK(!ag4e_allow(&g, 0, 0x47650, 1)); fresh.post_pass = 0; fresh.refused = 0;   // after a reset assert
     fresh.extra_reset = 1; CHECK(!ag4e_allow(&g, 0, 0x47650, 1)); fresh.extra_reset = 0; fresh.refused = 0;
     static const struct {unsigned w; uint32_t off, value;} bad[] = {{0,0x47650,0},{0,0x47650,2},{0,0x47650,0x40000000u},{0,0x47650,0x80000000u},{0,0x47644,0xffffffffu},
         {0,0x4764c,0xff7fffffu},{1,0x47650,1},{3,0x47650,1},{0,0x47654,1}};
     for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {fresh.refused = 0; CHECK(!ag4e_allow(&g, bad[i].w, bad[i].off, bad[i].value) && fresh.refused == 1 && g.rings == 0);}
     mem_hfi[1024 + 5] ^= 1; fresh.refused = 0; CHECK(!ag4e_allow(&g, 0, 0x47650, 1) && g.queue_refused == 1 && g.bad_ring == 1 && g.bad_word >= 100);}
    // ---- 2: failures at each command ----
    static const int want[8] = {0, -36, -46, -36, -45, -47, -47, -45};
    for (unsigned f = NOREPLY; f <= BELLFAIL; ++f)
        for (unsigned k = 1; k <= 4; ++k) {
            sim_reset(f, k); v = run(&o);
            CHECK(o.status != ShengGmuSuccess && o.r.load.reset_verified == 1 && *W(0, 0x47000) == 1 && !s.released);
            CHECK(count_bells() == (f == BELLFAIL ? k - 1 : k) && s.g.rings == count_bells() && s.load.refused == 0);
            CHECK(s.log[s.nlog - 1].off == 0x47000 && s.log[s.nlog - 1].value == 1);
            const int got = ag4e_verdict(&s.g, &v, 0);
            if (got != want[f]) {fprintf(stderr, "%s at command %u: verdict %d, want %d\n", kFailure[f], k, got, want[f]); return 1;}
        }
    // a failed load keeps G4d's codes and rings nothing; an unverified reset is -42
    sim_reset(NONE, 0); s.never_fw_ready = 1; v = run(&o); CHECK(count_bells() == 0 && ag4e_verdict(&s.g, &v, 0) == -36 && o.r.load.reset_verified == 1);
    sim_reset(NOREPLY, 2); v = run(&o); v.load.reset_verified = 0; CHECK(ag4e_verdict(&s.g, &v, 0) == -42);
    sim_reset(NONE, 0); *W(0, OFF(REG_GMU_HFI_CTRL_STATUS)) = 1; v = run(&o); CHECK(s.nlog == 0 && o.status == ShengGmuStateMismatch && ag4e_verdict(&s.g, &v, 0) == -39);
    printf("PASS check-gpu-g4e: 168 stores = independent list, acked 0xc6; 7 failure kinds at each of 4 commands end in a verified reset; %u altered messages and the "
           "out-of-plan rings refused; verdicts\n", altered);
    return 0;
}
