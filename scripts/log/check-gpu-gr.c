// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for GR-1a (AmethystGpuGR.h), on check-gpu-g5.c's simulated GMU with the real ShengGmuColdStart, AdrenoHfi, ag4f_run and ag5_slumber.
// The boot runs as on the phone (cold start, ag4f_run; the live hold is ag4f_run's held callback), and inside the hold the planned reset:
//   1 down: the OOB release and G5's 12 slumber stores through agz_down only (in Linux's order, the moved slumber packet found where it ends);
//   2 the GPUCC guard: the collapse and the power-up request, each once, in order; the collapse resets the simulated GMU (RETAIN_FF off);
//   3 the replay: a fresh cold start and agz_gx_on store EXACTLY the boot's stores up to the hold (172), and leave GX kept;
//   4 a GMU that kept its HFI ready bit over the collapse is refused by the cold start (the stale-ready rule), GX that does not come on:
//     agz_gx_on's clean stop (request withdrawn, CM3 in reset);
//   5 refusals of the down guard, the GPUCC guard and the CP replay guard; the SMMU classes; the verdicts.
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
#include "AmethystGpuCx.h"
#include "AmethystGpuGR.h"
#include "check-gpu-db-fixture.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
extern void check_g4d_sha256(const uint8_t *bytes, size_t length, uint8_t digest[32]);

#define OFF(r) ag4d_core_offset(r)
struct logent {unsigned w; uint32_t off, value;};
static uint32_t mem_icache[0xffc000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_dummy[0x4000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_debug[0x7000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_log[0x4000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_hfi[0x4000 / 4] __attribute__((aligned(4096)));
enum crash {C_NONE, C_RETAIN, C_GXOFF, C_SLUMBER_NOREPLY, C_GXLATE};
static struct sim {
    uint32_t *win[5]; size_t words[5];
    struct ag4d_guard load; struct ag4e_guard g; struct ag4f_guard f;
    struct agz_down down; unsigned down_route;
    struct logent log[1024]; unsigned nlog;
    enum crash crash; unsigned replaying, released, bad_gpu_reads, cx_off, settles;
    uint64_t clock;
} s;
static struct ag5_guard g5;
static uint32_t *W(unsigned w, uint32_t off) {CHECK(w < 5 && off / 4 < s.words[w]); return &s.win[w][off / 4];}
static void answer(void) {
    uint32_t *m = mem_hfi, *h2f = m + 6, *f2h = m + 18;
    while (h2f[10] != h2f[11]) {
        const uint32_t header = m[1024 + h2f[10]], count = (header >> 8) & 255;
        h2f[10] = (h2f[10] + ((count + 3) & ~3u)) % 1024;
        if ((header & 255) == 33 && s.crash == C_SLUMBER_NOREPLY) continue;
        uint32_t *out = m + 2048 + f2h[11];
        out[0] = (3u << 8) | 0x7e; out[1] = header; out[2] = 0; out[3] = 0xfafafafa;
        f2h[11] = (f2h[11] + 4) % 1024;
        *W(0, AG4F_INTR_INFO) |= 1u;
    }
}
static int s_read(void *c, unsigned w, size_t off, uint32_t *v) {
    (void)c;
    if (s.cx_off) return 1;
    if (!(s.down_route ? agz_down_read_allowed(&s.down, w, (uint32_t)off) : ag5_read_allowed(&g5, w, (uint32_t)off))) return 1;
    CHECK(w == 0 || (w == 1 && (off == 0x404 || off == 0x10)) || w == 3);
    if (w == 3 && off != AG5_GBIF_HALT_ACK && (*W(0, AG4F_PWR_CLK_STATUS) & 3)) ++s.bad_gpu_reads;
    *v = *W(w, (uint32_t)off);
    if (w == 0 && off == OFF(REG_GMU_CM3_FW_INIT_RESULT) && s.released) *v = 0x100;
    ag4f_note_read(&s.f, w, (uint32_t)off, *v);
    return 0;
}
static int s_write(void *c, unsigned w, size_t off, uint32_t v) {
    (void)c;
    if (s.cx_off) return 1;
    if (!(s.down_route ? agz_down_allow(&s.down, w, (uint32_t)off, v) : ag5_allow(&g5, w, (uint32_t)off, v))) return 1;
    CHECK(s.nlog < 1024);
    s.log[s.nlog++] = (struct logent){w, (uint32_t)off, v};
    if (w == 0 && off == AG4F_INTR_CLR) *W(0, AG4F_INTR_INFO) &= ~v; else *W(w, (uint32_t)off) = v;
    if (w == 0 && off == OFF(REG_GMU_CM3_SYSRESET)) s.released = v == 0;
    if (w == 0 && off == OFF(REG_GMU_HFI_CTRL_INIT) && v == 1) *W(0, OFF(REG_GMU_HFI_CTRL_STATUS)) = 1;
    if (w == 0 && off == AG4E_DOORBELL) {
        if (v == 1) answer();
        else if (v == AG4F_OOB_SET) {*W(0, AG4F_INTR_INFO) |= AG4F_OOB_ACK; if (!(s.replaying && s.crash == C_GXOFF)) *W(0, AG4F_PWR_CLK_STATUS) = 0;}
    }
    if (w == 3 && off == AG5_GBIF_HALT) *W(3, AG5_GBIF_HALT_ACK) = v;
    if (w == 0 && off == AG5_RSCC_CONTROL_REQ && v == 1) {*W(1, AG5_RSC_STATUS0) = AG5_RSC_SLEEP_BIT; *W(0, AG4F_PWR_CLK_STATUS) = 3;}
    return 0;
}
static int s_barrier(void *c) {(void)c; return 0;}
static int sv_sha(void *c, const void *b, size_t n, uint8_t d[32]) {(void)c; check_g4d_sha256(b, n, d); return 0;}
static int sv_now(void *c, uint64_t *t) {(void)c; *t = ++s.clock; return 0;}
static int sv_wait(void *c, unsigned us) {(void)c; s.clock += us; return 0;}
static int io_read(void *c, unsigned w, uint32_t off, uint32_t *v) {(void)c; return s_read(0, w, off, v);}
static int io_write(void *c, unsigned w, uint32_t off, uint32_t v) {(void)c; return s_write(0, w, off, v);}
static void io_delay(void *c, unsigned us) {   // C_GXLATE: GX drops during the replay's 100 ms settle
    (void)c; s.clock += us;
    if (us == AG4F_SETTLE_US && s.replaying) {++s.settles; if (s.crash == C_GXLATE) *W(0, AG4F_PWR_CLK_STATUS) = 3;}
}
static uint64_t io_now(void *c) {(void)c; return ++s.clock;}

// the simulated GPUCC: the collapse resets the GMU's windows (the CX flops), unless C_RETAIN keeps the HFI ready bit
static uint32_t gCx = 0x00228800u;
static unsigned gCcStores;
static void power_on_values(void) {
    for (unsigned w = 0; w < 5; ++w) memset(s.win[w], 0, s.words[w] * 4);
    *W(0, OFF(REG_GMU_CM3_SYSRESET)) = 1;
    *W(0, OFF(REG_GMU_CM3_CFG)) = 0x4052;
    *W(0, AG4F_PWR_CLK_STATUS) = 3;
}
static int cc_write(uint32_t off, uint32_t v) {
    if (!agz_cc_allowed(&gCcStores, off, v)) return 1;
    gCx = v;
    if (v == AGZ_CX_COLLAPSE) {
        const uint32_t ready = *W(0, OFF(REG_GMU_HFI_CTRL_STATUS));
        s.cx_off = 1; power_on_values(); s.released = 0;
        if (s.crash == C_RETAIN) *W(0, OFF(REG_GMU_HFI_CTRL_STATUS)) = ready;
    } else s.cx_off = 0;
    return 0;
}

static AdrenoHfiStartupConfig gConfig;
static ShengGmuDevice d;
static ShengGmuConfig gC;
static AdrenoFirmwareBlock gBlocks[32];
static size_t gCount;
static const struct ag4f_io kIo = {0, io_read, io_write, s_barrier, io_delay, io_now, 0};
static void sim_reset(enum crash crash) {
    for (unsigned w = 0; w < 5; ++w) free(s.win[w]);
    memset(&s, 0, sizeof s);
    for (unsigned w = 0; w < 5; ++w) {s.words[w] = sheng_gmu_window_bytes[w] / 4; s.win[w] = calloc(s.words[w] ? s.words[w] : 1, 4);}
    s.crash = crash;
    power_on_values();
    gCx = 0x00228800u; gCcStores = 0;
}
// the cold start the probe runs at boot and again in the replay (fresh guards, the device re-armed); 1 = clean
static int cold(ShengGmuStatus *st) {
    CHECK(ag4d_init(&s.load, sheng_gmu_firmware, sizeof sheng_gmu_firmware, gBlocks, gCount, 0x60008000u, 0x60004000u));
    ag4e_init(&s.g, &s.load, mem_hfi, 0x60008000u);
    ag4f_init(&s.f, &s.g);
    ag5_init(&g5, &s.f);
    d.boot_attempted = 0;
    memset(&d.startup, 0, sizeof d.startup);
    ShengGmuStartupResult r;
    const ShengGmuStartupLimits limits = {1000, 100, 100000, 1000000};
    *st = ShengGmuColdStart(&d, &gC, &gConfig, &limits, &r);
    const ShengGmuResult *l = &r.load;
    const AdrenoHfiStartupResult *p = &r.protocol;
    const struct ag4e_result_view v = {{*st, l->phase, l->complete_hash_verified, l->reset_verified, l->firmware_ready_observed, l->hfi_ready_observed,
                                        l->firmware_init_result, l->hfi_status},
                                       r.protocol_status, r.protocol_status != AdrenoHfiStartupInvalid, p->transport_status, p->stage, p->acknowledged_stages,
                                       p->published_commands, r.health_status};
    return *st == ShengGmuSuccess && ag4f_cold_ok(&s.g, &v);
}
// ---- the planned reset, inside the hold ----
struct gr_out {unsigned boot_stores, down_stores, slumber_ok, cold, kept, cx_off_reached; ShengGmuStatus st; struct ag5_result y; struct ag4f_result x; struct ag4f_guard f_boot, f_end; unsigned end_stores; uint32_t gx_end, reset_end;};
static struct gr_out gO;
static unsigned held(void *c) {
    (void)c;
    gO.boot_stores = s.nlog;
    gO.f_boot = s.f;
    // 1 down
    agz_down_init(&s.down, &s.f); s.down.enabled = 1; s.down_route = 1;
    if (ag4f_store(&kIo, &s.f, AG4E_DOORBELL, AG4F_OOB_CLEAR)) return AG4F_REFUSED;
    struct ag5_guard tmp; ag5_init(&tmp, &s.f);
    ag5_slumber(&kIo, &tmp, &d.hfi, &gO.y);
    s.down.enabled = 0; s.down_route = 0;
    gO.down_stores = s.nlog - gO.boot_stores;
    gO.slumber_ok = gO.y.step == 9 && !gO.y.failed && !s.down.refused && s.down.next == AG5_ENTRIES;
    if (!gO.slumber_ok) return AG4F_FAULT;
    // 2 CX
    CHECK(!cc_write(AGC_CX_GDSCR, AGZ_CX_COLLAPSE));
    gO.cx_off_reached = s.cx_off;
    uint32_t v = 0; CHECK(s_read(0, 0, 0, &v) == 1);   // nothing reachable while CX is off
    CHECK(!cc_write(AGC_CX_GDSCR, AGZ_CX_ON));
    // 3 replay
    s.replaying = 1;
    gO.cold = cold(&gO.st);
    gO.end_stores = s.nlog;
    if (!gO.cold) return AG4F_FAULT;
    agz_gx_on(&kIo, &s.f, &d.hfi, &gO.x);
    gO.kept = agz_gx_kept(&s.f, &gO.x);
    gO.end_stores = s.nlog; gO.f_end = s.f; gO.gx_end = *W(0, AG4F_PWR_CLK_STATUS); gO.reset_end = *W(0, OFF(REG_GMU_CM3_SYSRESET));
    return AG4F_FAULT;   // the test ends the boot's run here (on the phone the hold goes on)
}
static void boot(enum crash crash) {
    sim_reset(crash);
    memset(&gO, 0, sizeof gO);
    memset(mem_hfi, 0xa5, sizeof mem_hfi);
    ShengGmuStatus st;
    CHECK(cold(&st));
    struct ag4f_io io = kIo; io.held = held;
    struct ag4f_result x;
    ag4f_run(&io, &s.f, &d.hfi, &x);
    CHECK(gO.boot_stores == 172u);   // the boot reached the hold: cold start + 4 + the OOB request + its ack clear
}

static void check_cp(void);
static void check_smmu_and_verdicts(void);
int main(void) {
    static uint8_t db[SHENG_GMU_COMMAND_DB_BYTES];
    seed_command_db(db);
    ShengGmuVoteInputs in; memset(&in, 0, sizeof in); in.chip_id = SHENG_GMU_CHIP_ID;
    CHECK(ShengGmuCommandDbInputs(db, sizeof db, 1, &in) == ShengGmuDbSuccess);
    CHECK(ShengGmuBuildStartup(&in, &gConfig) == AdrenoHfiStartupSuccess);
    d.io.read32 = s_read; d.io.write32 = s_write; d.io.barrier = s_barrier;
    for (unsigned w = 0; w < ShengGmuWindows; ++w) d.io.bytes[w] = sheng_gmu_window_bytes[w];
    d.services = (ShengGmuServices){0, sv_sha, sv_now, sv_wait};
    gC.chip_id = SHENG_GMU_CHIP_ID; gC.firmware = sheng_gmu_firmware; gC.firmware_bytes = sizeof sheng_gmu_firmware; gC.poll_budget = 100;
    gC.icache = (ShengGmuMemory){mem_icache, sizeof mem_icache, 0x4000};
    gC.dummy = (ShengGmuMemory){mem_dummy, sizeof mem_dummy, 0x60000000};
    gC.debug = (ShengGmuMemory){mem_debug, sizeof mem_debug, 0x60400000};
    gC.log = (ShengGmuMemory){mem_log, sizeof mem_log, 0x60004000};
    gC.hfi = (ShengGmuMemory){mem_hfi, sizeof mem_hfi, 0x60008000};
    const AdrenoFirmwareRegion regions[] = {{0, 0x4000, 1}, {0x4000, 0xffc000, 2}, {0x10004000, 0x4000, 3}};
    CHECK(AdrenoFirmwarePlanGmu(sheng_gmu_firmware, sizeof sheng_gmu_firmware, regions, 3, gBlocks, 32, &gCount) == AdrenoFirmwareSuccess);
    CHECK(AGZ_CX_COLLAPSE == 0x00228001u && AGZ_CX_ON == 0x00228800u && AGZ_BUDGET_US == 2000000u && AGZ_AFTER_S == 300u && AGZ_AT_S == 240u && AGZ_BIT_RECOVERY == 1048576u && AGZ_BIT_PLANNED == 2097152u);
    CHECK(agz_step_code[AGZ_SECURE] == -859 && agz_step_code[AGZ_CX_OFF] == -852 && agz_step_code[AGZ_IDLE] == -850 && agz_step_code[AGZ_AFTER] == -863);

    // ---- 1-3: the pass ----
    boot(C_NONE);
    CHECK(gO.slumber_ok && gO.down_stores == 13u && gO.cx_off_reached && gO.cold && gO.kept && gO.x.step == 8 && !gO.x.failed && gCcStores == 2u);
    CHECK(s.log[172].w == 0 && s.log[172].off == AG4E_DOORBELL && s.log[172].value == AG4F_OOB_CLEAR);
    for (unsigned i = 0; i < AG5_ENTRIES; ++i) CHECK(s.log[173 + i].w == ag5_plan[i].window && s.log[173 + i].off == ag5_plan[i].offset && s.log[173 + i].value == ag5_plan[i].value);
    CHECK(gO.end_stores == 185u + 172u);
    for (unsigned i = 0; i < 172; ++i) CHECK(s.log[185 + i].w == s.log[i].w && s.log[185 + i].off == s.log[i].off && s.log[185 + i].value == s.log[i].value);
    CHECK(gO.f_end.oob_requested && gO.f_end.ack_seen && gO.f_end.gx_on_seen && !gO.f_end.released && gO.gx_end == 0 && gO.reset_end == 0);
    CHECK(s.bad_gpu_reads == 0 && s.load.refused == 0 && s.settles == 1u);
    // the kept state is exactly that: each part required
    {const struct ag4f_guard f0 = gO.f_end; struct ag4f_guard f = f0; struct ag4f_result x = gO.x;
     CHECK(agz_gx_kept(&f, &x));
     f.released = 1; CHECK(!agz_gx_kept(&f, &x)); f = f0; f.gx_on_seen = 0; CHECK(!agz_gx_kept(&f, &x)); f = f0; f.oob_requested = 0; CHECK(!agz_gx_kept(&f, &x));
     f = f0; f.ack_cleared = 0; CHECK(!agz_gx_kept(&f, &x)); f = f0; f.vote_rung = 0; CHECK(!agz_gx_kept(&f, &x)); f = f0;
     x.step = 7; CHECK(!agz_gx_kept(&f, &x)); x = gO.x; x.failed = 1; CHECK(!agz_gx_kept(&f, &x)); x = gO.x; x.rbbm_read = 3; CHECK(!agz_gx_kept(&f, &x));
     x = gO.x; x.fw_error = 1; CHECK(!agz_gx_kept(&f, &x)); x = gO.x; x.wire_header ^= 1u << 20; CHECK(!agz_gx_kept(&f, &x));}
    // ---- 4: the GMU kept its ready bit over the collapse: the cold start refuses (nothing of the load stored); GX does not come on ----
    boot(C_RETAIN);
    CHECK(gO.slumber_ok && !gO.cold && gO.st == ShengGmuStateMismatch && gO.end_stores == 185u);
    boot(C_GXOFF);
    CHECK(gO.cold && !gO.kept && gO.x.failed == AG4F_GX_NOT_ON && gO.x.step == 5 && gO.f_end.released && gO.x.reset_verified && gO.reset_end == 1);
    CHECK(s.bad_gpu_reads == 0);
    boot(C_GXLATE);   // GX on at first, off 100 ms later: not kept, a clean stop
    CHECK(gO.cold && !gO.kept && gO.x.failed == AG4F_GX_NOT_ON && gO.x.step == 6 && gO.x.rbbm_read == 4 && s.settles == 1u && gO.x.reset_verified && gO.reset_end == 1);
    boot(C_SLUMBER_NOREPLY);
    CHECK(!gO.slumber_ok && gO.y.failed == AG5_REPLY_TIMEOUT && gCcStores == 0 && *W(0, OFF(REG_GMU_CM3_SYSRESET)) == 1 && s.down.recovery_reset);

    // ---- 5: the down guard's refusals (on the pass's state, rebuilt) ----
    unsigned refusals = 0;
    boot(C_NONE);
    {
        struct ag4f_guard f = gO.f_boot; struct agz_down g;
        f.e = &s.g;
        agz_down_init(&g, &f);
        CHECK(!agz_down_allow(&g, 0, AG4E_DOORBELL, AG4F_OOB_CLEAR) && g.refused == 1); ++refusals;   // not enabled
        agz_down_init(&g, &f); g.enabled = 1;
        static const struct logent before[] = {{3, 0xf114, 1}, {0, AG4E_DOORBELL, 1}, {0, AG4E_DOORBELL, AG4F_OOB_SET}, {1, AG4E_DOORBELL, AG4F_OOB_CLEAR}, {0, 0x47654, AG4F_OOB_CLEAR}};
        for (unsigned i = 0; i < sizeof before / sizeof *before; ++i, ++refusals) {agz_down_init(&g, &f); g.enabled = 1; CHECK(!agz_down_allow(&g, before[i].w, before[i].off, before[i].value) && !g.released && !f.released);}
        f.oob_requested = 0; agz_down_init(&g, &f); g.enabled = 1; CHECK(!agz_down_allow(&g, 0, AG4E_DOORBELL, AG4F_OOB_CLEAR)); ++refusals; f.oob_requested = 1;   // no request out
        f.released = 1; agz_down_init(&g, &f); g.enabled = 1; CHECK(!agz_down_allow(&g, 0, AG4E_DOORBELL, AG4F_OOB_CLEAR)); ++refusals; f.released = 0;        // already released
        agz_down_init(&g, &f); g.enabled = 1;
        CHECK(agz_down_allow(&g, 0, AG4E_DOORBELL, AG4F_OOB_CLEAR) && g.released && f.released);
        CHECK(!agz_down_allow(&g, 0, AG4E_DOORBELL, AG4F_OOB_CLEAR)); ++refusals;                                      // a second release
        g.refused = 0;
        for (unsigned i = 1; i < AG5_ENTRIES; ++i, ++refusals) {struct agz_down h = g; CHECK(!agz_down_allow(&h, ag5_plan[i].window, ag5_plan[i].offset, ag5_plan[i].value) || (i == AG5_E_RESET && h.recovery_reset));}   // out of order
        refusals -= 1;   // the reset entry out of order is the recovery rule, counted below
        {struct agz_down h = g; CHECK(!agz_down_allow(&h, ag5_plan[0].window, ag5_plan[0].offset, ag5_plan[0].value + 1u)); ++refusals;}
        {struct agz_down h = g; CHECK(!agz_down_allow(&h, ag5_plan[0].window, ag5_plan[0].offset + 4u, ag5_plan[0].value)); ++refusals;}
        {struct agz_down h = g; CHECK(!agz_down_allow(&h, 4u, ag5_plan[0].offset, ag5_plan[0].value)); ++refusals;}
        for (unsigned i = 0; i < AG5_E_DOORBELL; ++i) CHECK(agz_down_allow(&g, ag5_plan[i].window, ag5_plan[i].offset, ag5_plan[i].value));
        // the slumber packet: where the write index ends, exactly
        uint32_t *m = mem_hfi, *q = m + AG4E_QUEUE_WORDS;
        const uint32_t write = m[17], at = (write - 4u) & (AG4E_QUEUE_WORDS - 1u);
        q[at] = (q[at] & ~0xfffffu) | (AG5_SLUMBER_HEADER & 0xfffffu); q[at + 1] = 0; q[at + 2] = 0; q[at + 3] = AG4E_PAD;
        {struct agz_down h = g; CHECK(agz_down_allow(&h, 0, AG4E_DOORBELL, 1u) && h.next == AG5_E_DOORBELL + 1u);}
        {struct agz_down h = g; q[at] = (q[at] & 0xfff00000u) | 0x0030Eu; CHECK(!agz_down_allow(&h, 0, AG4E_DOORBELL, 1u) && h.bad_message == 3); ++refusals;}   // a vote, not a slumber
        q[at] = (q[at] & ~0xfffffu) | (AG5_SLUMBER_HEADER & 0xfffffu);
        for (unsigned i = 1; i < 4; ++i, ++refusals) {struct agz_down h = g; q[at + i] ^= 1u; CHECK(!agz_down_allow(&h, 0, AG4E_DOORBELL, 1u) && h.bad_message == 3); q[at + i] ^= 1u;}
        {struct agz_down h = g; m[17] = write + 1u; CHECK(!agz_down_allow(&h, 0, AG4E_DOORBELL, 1u) && h.bad_message == 2); m[17] = write; ++refusals;}
        {struct agz_down h = g; m[17] = AG4E_QUEUE_WORDS; CHECK(!agz_down_allow(&h, 0, AG4E_DOORBELL, 1u) && h.bad_message == 2); m[17] = write; ++refusals;}
        {struct agz_down h = g; m[0] = 1; CHECK(!agz_down_allow(&h, 0, AG4E_DOORBELL, 1u) && h.bad_message == 1); m[0] = 0; ++refusals;}
        {struct agz_down h = g; m[1] = 0; CHECK(!agz_down_allow(&h, 0, AG4E_DOORBELL, 1u) && h.bad_message == 1); m[1] = 168; ++refusals;}
        {struct agz_down h = g; m[7] ^= 4096u; CHECK(!agz_down_allow(&h, 0, AG4E_DOORBELL, 1u) && h.bad_message == 1); m[7] ^= 4096u; ++refusals;}
        // wrap: a packet across the queue's end is found
        {struct agz_down h = g; const uint32_t saved17 = m[17]; uint32_t savedq[4]; for (unsigned i = 0; i < 4; ++i) savedq[i] = q[i];
         m[17] = 2u; const uint32_t a2 = (2u - 4u) & (AG4E_QUEUE_WORDS - 1u);
         CHECK(a2 == AG4E_QUEUE_WORDS - 2u);
         // the check reads 4 words from a2 without wrapping the index: the HFI layer never splits a packet (it pads the end), so the packet must be whole
         m[17] = 4u; q[0] = AG5_SLUMBER_HEADER; q[1] = 0; q[2] = 0; q[3] = AG4E_PAD;
         CHECK(agz_down_allow(&h, 0, AG4E_DOORBELL, 1u));
         m[17] = saved17; for (unsigned i = 0; i < 4; ++i) q[i] = savedq[i];}
        CHECK(agz_down_allow(&g, 0, AG4E_DOORBELL, 1u) && g.next == AG5_E_DOORBELL + 1u);
        for (unsigned i = AG5_E_DOORBELL + 1u; i < AG5_E_RESET; ++i) CHECK(agz_down_allow(&g, ag5_plan[i].window, ag5_plan[i].offset, ag5_plan[i].value));
        // after an out-of-plan reset nothing more of the plan; reads
        CHECK(!agz_down_read_allowed(&g, 1, AG5_RSC_STATUS0) && agz_down_read_allowed(&g, 3, AG5_GBIF_HALT_ACK) && !agz_down_read_allowed(&g, 3, AG5_GBIF_HALT));
        {struct agz_down h = g; CHECK(agz_down_allow(&h, 0, AG4D_SYSRESET, 1u) && h.next == AG5_E_RESET + 1u && !h.recovery_reset);
         CHECK(agz_down_read_allowed(&h, 1, AG5_RSC_STATUS0) && !agz_down_read_allowed(&h, 1, AG5_RSC_STATUS0 + 4u));}
        {struct agz_down h = g; h.next = 2; CHECK(agz_down_allow(&h, 0, AG4D_SYSRESET, 1u) && h.recovery_reset && h.next == 2);
         CHECK(!agz_down_allow(&h, ag5_plan[2].window, ag5_plan[2].offset, ag5_plan[2].value)); ++refusals;
         CHECK(!agz_down_allow(&h, 0, AG4D_SYSRESET, 0u)); ++refusals;}
        {struct agz_down h = g; h.refused = 1; CHECK(!agz_down_allow(&h, ag5_plan[AG5_E_RESET].window, ag5_plan[AG5_E_RESET].offset + 4u, 1u)); ++refusals;}
        unsigned before_refused = s.load.refused; struct agz_down h = g; (void)agz_down_allow(&h, 0, 0x1234, 5); CHECK(s.load.refused == before_refused + 1u);   // counted where ag5_slumber looks
    }
    // ---- the GPUCC guard ----
    {unsigned n = 0;
     CHECK(!agz_cc_allowed(&n, AGC_CX_GDSCR, AGZ_CX_ON) && n == 0); ++refusals;                     // power-up before the collapse
     CHECK(!agz_cc_allowed(&n, AGC_CX_GDSCR + 4u, AGZ_CX_COLLAPSE)); ++refusals;
     CHECK(!agz_cc_allowed(&n, AGC_CX_GDSCR, 0x00228000u)); ++refusals;
     CHECK(agz_cc_allowed(&n, AGC_CX_GDSCR, AGZ_CX_COLLAPSE) && n == 1);
     CHECK(!agz_cc_allowed(&n, AGC_CX_GDSCR, AGZ_CX_COLLAPSE)); ++refusals;
     CHECK(agz_cc_allowed(&n, AGC_CX_GDSCR, AGZ_CX_ON) && n == 2);
     CHECK(!agz_cc_allowed(&n, AGC_CX_GDSCR, AGZ_CX_ON) && !agz_cc_allowed(&n, AGC_CX_GDSCR, AGZ_CX_COLLAPSE)); refusals += 2;}
    check_cp();
    check_smmu_and_verdicts();
    printf("PASS check-gpu-gr: planned reset = the release + G5's 12 slumber stores, CX collapse/power-up, the replay's 172 stores identical to the boot's, GX kept; "
           "stale ready and GX-off refused; %u refusals\n", refusals);
    return 0;
}

// ---- the CP replay guard ----
static uint32_t gRing[AG5F_RING_BYTES / 4], gPwrup[AG5G_LIST_WORDS], gList[AG5G_LIST_WORDS];
static void cp_init(struct agz_cp *g) {
    memset(g, 0, sizeof *g); g->enabled = 1; g->ring = gRing; g->pwrup = gPwrup; g->list = gList;
    memset(gRing, 0, sizeof gRing);
    for (unsigned i = 0; i < AG5G_LIST_WORDS; ++i) gPwrup[i] = gList[i] = 0x1000u + i * 7u;
}
static void ring_put(uint32_t used) {memset(gRing, 0, sizeof gRing); for (uint32_t i = 0; i < used; ++i) gRing[i] = i < 10 ? ag5f_ring[i] : ag5g_ring_tail[i - 10];}
static int cp_store(struct agz_cp *g, unsigned i) {uint32_t o, v; agz_cp_store_at(i, &o, &v); return agz_cp_allow(g, o, v);}
static void check_cp(void) {
    struct agz_cp g;
    // the pass: 12 + WPTR 10 + WPTR 16 + aperture, GMEM, aperture
    cp_init(&g);
    for (unsigned i = 0; i < AGZ_CP_PREFIX; ++i) CHECK(cp_store(&g, i) == 2);
    CHECK(!agz_cp_allow(&g, AG5F_WPTR, 10)); cp_init(&g);                 // the ring still empty: refused
    for (unsigned i = 0; i < AGZ_CP_PREFIX; ++i) CHECK(cp_store(&g, i) == 2);
    ring_put(10); CHECK(agz_cp_allow(&g, AG5F_WPTR, 10) == 2);
    CHECK(!(agz_cp_allow(&(struct agz_cp){g.enabled, g.next, g.refused, g.retries, 0, g.ring, g.pwrup, g.list, 0, 0}, AG5F_WPTR, 10)));   // a repeat not dropped
    g.dropped = 1; CHECK(agz_cp_allow(&g, AG5F_WPTR, 10) == 1 && g.retries == 1);                                                    // a dropped repeat
    ring_put(16); CHECK(agz_cp_allow(&g, AG5F_WPTR, 16) == 2 && !g.dropped);
    CHECK(agz_cp_allow(&g, AG5F_APERTURE, AG5F_APERTURE_BR) == 2 && agz_cp_allow(&g, AG5G_GMEM_OFFSET, AG5G_GMEM_VALUE) == 2 && agz_cp_allow(&g, AG5F_APERTURE, 0) == 2);
    CHECK(g.next == AGZ_CP_STORES && !g.refused && AGZ_CP_STORES == 17u);
    CHECK(!agz_cp_allow(&g, AG5F_APERTURE, AG5F_APERTURE_BR)); // nothing after
    // refusals
    static const uint32_t prefix_bad[][2] = {{0x2058, 0x00100001}, {0x205c, 0}, {0x2000, 0x00200000}, {AG5F_WPTR, 0}, {0x2070, 0x1000}};
    for (unsigned i = 0; i < sizeof prefix_bad / sizeof *prefix_bad; ++i) {cp_init(&g); if (i == 0) {CHECK(!agz_cp_allow(&g, prefix_bad[i][0], prefix_bad[i][1]));} else CHECK(!agz_cp_allow(&g, prefix_bad[i][0], prefix_bad[i][1]));}
    cp_init(&g); g.enabled = 0; CHECK(!cp_store(&g, 0));
    cp_init(&g); CHECK(!agz_cp_allow(&g, 0x205c, 0) && !cp_store(&g, 0));   // once refused, nothing more
    cp_init(&g); for (unsigned i = 0; i < AGZ_CP_PREFIX; ++i) CHECK(cp_store(&g, i) == 2);
    {struct agz_cp h = g; ring_put(10); gRing[10] = 1; CHECK(!agz_cp_allow(&h, AG5F_WPTR, 10)); gRing[10] = 0;}            // a word past the pointer
    {struct agz_cp h = g; ring_put(10); gRing[3] ^= 1; CHECK(!agz_cp_allow(&h, AG5F_WPTR, 10)); gRing[3] ^= 1;}             // CP_ME_INIT altered
    {struct agz_cp h = g; ring_put(10); gRing[AG5F_RING_BYTES / 4 - 1] = 1; CHECK(!agz_cp_allow(&h, AG5F_WPTR, 10)); gRing[AG5F_RING_BYTES / 4 - 1] = 0;}
    {struct agz_cp h = g; ring_put(10); gPwrup[5] ^= 1; CHECK(!agz_cp_allow(&h, AG5F_WPTR, 10)); gPwrup[5] ^= 1;}           // the power-up list changed
    {struct agz_cp h = g; ring_put(10); h.list = 0; CHECK(!agz_cp_allow(&h, AG5F_WPTR, 10));}
    {struct agz_cp h = g; ring_put(16); CHECK(!agz_cp_allow(&h, AG5F_WPTR, 16));}                                            // skipping CP_ME_INIT's pointer
    {struct agz_cp h = g; ring_put(10); CHECK(!agz_cp_allow(&h, AG5F_WPTR, 11));}
    ring_put(10); CHECK(agz_cp_allow(&g, AG5F_WPTR, 10) == 2);
    {struct agz_cp h = g; ring_put(16); gRing[13] ^= 1; CHECK(!agz_cp_allow(&h, AG5F_WPTR, 16)); gRing[13] ^= 1;}           // the secure exit's words altered
    {struct agz_cp h = g; ring_put(17); gRing[16] = ag5g_ring_tail[6]; CHECK(!agz_cp_allow(&h, AG5F_WPTR, 16)); gRing[16] = 0;}   // the fence after it (17 words) not allowed
    ring_put(10);
    {struct agz_cp h = g; h.dropped = 1; h.retries = AG5F_MAX_RETRIES - 1u; CHECK(agz_cp_allow(&h, AG5F_WPTR, 10) == 1 && h.retries == AG5F_MAX_RETRIES);
     CHECK(!agz_cp_allow(&h, AG5F_WPTR, 10));}                                                                                // retries spent (the ring is whole)            // retries spent
    {struct agz_cp h = g; h.dropped = 1; gRing[2] ^= 1; CHECK(!agz_cp_allow(&h, AG5F_WPTR, 10)); gRing[2] ^= 1;}             // a retry over a changed ring
    {struct agz_cp h = g; h.dropped = 1; CHECK(!agz_cp_allow(&h, AG5F_WPTR, 9));}
    {struct agz_cp h = g; CHECK(!agz_cp_allow(&h, AG5G_GMEM_OFFSET, AG5G_GMEM_VALUE));}                                      // GMEM before the exit
    ring_put(16); CHECK(agz_cp_allow(&g, AG5F_WPTR, 16) == 2);
    {struct agz_cp h = g; CHECK(!agz_cp_allow(&h, AG5G_GMEM_OFFSET, AG5G_GMEM_VALUE));}                                      // GMEM without the aperture
    {struct agz_cp h = g; CHECK(!agz_cp_allow(&h, AG5F_APERTURE, 0x2000));}
    CHECK(agz_cp_allow(&g, AG5F_APERTURE, AG5F_APERTURE_BR) == 2);
    {struct agz_cp h = g; CHECK(!agz_cp_allow(&h, AG5G_GMEM_OFFSET, AG5G_GMEM_VALUE + 1u));}
}
static void check_smmu_and_verdicts(void) {
    const struct agz_smmu_view fresh = {0x00200c00u, 0x00200c00u, 0, 0, AG3_FAULT, 0, 0, AG5C_FAULT, 0};
    const struct agz_smmu_view kept = {0x00200c00u, 0x00200c00u, 0, AG3_SMR_VALUE, 1u, 1u, AG5C_SMR_VALUE, 0u, 1u};
    CHECK(agz_smmu_class(&fresh) == AGZ_SMMU_FRESH && agz_smmu_class(&kept) == AGZ_SMMU_RETAINED);
    struct agz_smmu_view v;
    v = fresh; v.gfsr = 2; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = fresh; v.scr0 |= 1u; v.boot_scr0 |= 1u; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);   // bypass, even if the boot had it
    v = fresh; v.scr0 = 0x00200c01u; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = kept; v.scr0 = 0u; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = kept; v.boot_scr0 = 0x00200c02u; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = fresh; v.gmu_smr = AG3_SMR_VALUE; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = fresh; v.gpu_smr = AG5C_SMR_VALUE; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = fresh; v.gmu_s2cr = 1; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = fresh; v.gpu_s2cr = 0; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = fresh; v.gmu_sctlr = 1; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = fresh; v.gpu_sctlr = 1; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = kept; v.gfsr = 1; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = kept; v.gmu_smr = 0x80000004u; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = kept; v.gmu_s2cr = 0; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = kept; v.gpu_s2cr = 1; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = kept; v.gpu_smr = 0x80000001u; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = kept; v.gmu_sctlr = 0; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    v = kept; v.gpu_sctlr = 0; CHECK(agz_smmu_class(&v) == AGZ_SMMU_MIXED);
    {struct ag3_guard g; memset(&g, 0, sizeof g); g.next = AG3_PREFIX; g.ttbr0 = 0x1234000u;
     CHECK(agz_g3c_again_ok(&g, 0x1234000u) && !agz_g3c_again_ok(&g, 0x1235000u));
     g.refused = 1; CHECK(!agz_g3c_again_ok(&g, 0x1234000u)); g.refused = 0; g.recovering = 1; CHECK(!agz_g3c_again_ok(&g, 0x1234000u)); g.recovering = 0;
     g.next = AG3_PREFIX - 1; CHECK(!agz_g3c_again_ok(&g, 0x1234000u));}
    {struct ag5c_guard g; memset(&g, 0, sizeof g); g.next = AG5C_PREFIX; g.ttbr0 = 0x2234000u;
     CHECK(agz_g5b_again_ok(&g, 0x2234000u) && !agz_g5b_again_ok(&g, 0x2235000u));
     g.refused = 1; CHECK(!agz_g5b_again_ok(&g, 0x2234000u)); g.refused = 0; g.recovering = 1; CHECK(!agz_g5b_again_ok(&g, 0x2234000u)); g.recovering = 0;
     g.next = AG5C_PREFIX - 1; CHECK(!agz_g5b_again_ok(&g, 0x2234000u));}
    // the verdicts
    const struct agz_judge pass = {0, 1500000u, 800000u, 3, 0};
    CHECK(agz_verdict_reset(&pass) == 0);
    struct agz_judge j;
    j = pass; j.reset_rc = -859; CHECK(agz_verdict_reset(&j) == -859);
    j = pass; j.frame_us = 0; CHECK(agz_verdict_reset(&j) == -861);
    j = pass; j.frame_us = AGZ_BUDGET_US; CHECK(agz_verdict_reset(&j) == -861);
    j = pass; j.frame_us = AGZ_BUDGET_US - 1u; j.total_us = 1000; CHECK(agz_verdict_reset(&j) == 0);
    j = pass; j.presenter_off = 1; CHECK(agz_verdict_reset(&j) == -861);
    j = pass; j.total_us = AGZ_BUDGET_US; CHECK(agz_verdict_reset(&j) == -862);
    j = pass; j.total_us = AGZ_BUDGET_US - 1u; CHECK(agz_verdict_reset(&j) == 0);
    const struct agz_after a0 = {0, 0, 0, 0, 0};
    CHECK(agz_verdict_after(&a0) == 1);
    struct agz_after a;
    a = a0; a.failures = 1; CHECK(agz_verdict_after(&a) == -863);
    a = a0; a.devlost = 1; CHECK(agz_verdict_after(&a) == -863);
    a = a0; a.exits = 1; CHECK(agz_verdict_after(&a) == -863);
    a = a0; a.closed = 1; CHECK(agz_verdict_after(&a) == -863);
    a = a0; a.presenter_off = 1; CHECK(agz_verdict_after(&a) == -863);
}
