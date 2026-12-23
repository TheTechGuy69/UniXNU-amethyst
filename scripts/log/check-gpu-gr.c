// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for GR-1a (AmethystGpuGR.h), on check-gpu-g5.c's simulated GMU with the real ShengGmuColdStart, AdrenoHfi, ag4f_run and ag5_slumber.
// The boot runs as on the phone (cold start, ag4f_run; the live hold is ag4f_run's held callback), and inside the hold the planned reset:
//   1 down: the OOB release and G5's 12 slumber stores through agz_down only (in Linux's order, the moved slumber packet found where it ends);
//   2 the GPUCC guard: the collapse and the power-up request, each once, in order; the collapse resets the simulated GMU (RETAIN_FF off);
//   3 the replay: a fresh cold start and agz_gx_on store EXACTLY the boot's stores up to the hold (172), and leave GX kept;
//   4 a GMU that kept its HFI ready bit over the collapse is refused by the cold start (the stale-ready rule), GX that does not come on:
//     agz_gx_on's clean stop (request withdrawn, CM3 in reset);
//   5 refusals of the down guard, the GPUCC guard and the CP replay guard; the SMMU classes; the verdicts.
// GR-1a2 (owner 2026-12-23): the collapse resets only the CX flops (the GMU's CX registers below 0x50000 and the GPU window); the always-on
// registers (0x57xxx) and the RSCC keep their state, so the RSC G5's slumber put to sleep stays asleep (SEQ_BUSY_DRV0 nonzero) until it is
// woken (a6xx_rpmh_start): without the wake the cold start is Busy (GR-1a's -855). The GPUCC status lags the request (gdsc.c:176-187).
// New: CX held on by another voter (-852), CX back on by itself (-864), registers kept over a status that reads off (-865, nothing of the
// GMU stored), the RSC not waking (-866); and a failure at each step 1-15: the after-stop plan (sink, freeze, own close reason, the code).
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
enum crash {C_NONE, C_RETAIN, C_GXOFF, C_SLUMBER_NOREPLY, C_GXLATE, C_HELD, C_BACK, C_KEPT, C_RSC_STUCK, C_NO_WAKE};
static struct sim {
    uint32_t *win[5]; size_t words[5];
    struct ag4d_guard load; struct ag4e_guard g; struct ag4f_guard f;
    struct agz_down down; unsigned down_route;
    struct agz_rsc rsc; unsigned rsc_route, rsc_asleep, down_all;
    unsigned cx_req, cx_pwr, cx_flips; uint64_t cx_change_at, cx_off_since; uint32_t cx_target;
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
    if (s.cx_off || s.down_all) return 1;
    if (!(s.rsc_route ? agz_regs_read_allowed(w, (uint32_t)off) : s.down_route ? agz_down_read_allowed(&s.down, w, (uint32_t)off) : ag5_read_allowed(&g5, w, (uint32_t)off))) return 1;
    CHECK(w == 0 || (w == 1 && (off == 0x404 || off == 0x10)) || w == 3);
    if (w == 3 && off != AG5_GBIF_HALT_ACK && (*W(0, AG4F_PWR_CLK_STATUS) & 3)) ++s.bad_gpu_reads;
    *v = *W(w, (uint32_t)off);
    if (w == 0 && off == OFF(REG_GMU_CM3_FW_INIT_RESULT) && s.released) *v = 0x100;
    ag4f_note_read(&s.f, w, (uint32_t)off, *v);
    return 0;
}
static int s_write(void *c, unsigned w, size_t off, uint32_t v) {
    (void)c;
    if (s.cx_off || s.down_all) return 1;
    if (!(s.rsc_route ? agz_rsc_allow(&s.rsc, w, (uint32_t)off, v) : s.down_route ? agz_down_allow(&s.down, w, (uint32_t)off, v) : ag5_allow(&g5, w, (uint32_t)off, v))) return 1;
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
    if (w == 0 && off == AG5_RSCC_CONTROL_REQ && v == 1) {*W(1, AG5_RSC_STATUS0) = AG5_RSC_SLEEP_BIT; *W(0, AG4F_PWR_CLK_STATUS) = 3; s.rsc_asleep = 1; *W(1, AGZ_RSC_BUSY) = 1;}
    if (w == 0 && off == AG5_RSCC_CONTROL_REQ && v == 2 && s.crash != C_RSC_STUCK) {   // a6xx_rpmh_start: the RSC wakes, its sequencer idles
        s.rsc_asleep = 0; *W(0, AGZ_RSC_ACK) = 2; *W(1, AGZ_RSC_BUSY) = 0; *W(1, AG5_RSC_STATUS0) = 0;
    }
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

// the simulated GPUCC. A collapse request takes the domain down 3 us later (C_HELD: never; C_BACK: up again 100 us after), and only then
// are the CX flops reset (C_KEPT: never, while the status reads off; C_RETAIN: the HFI ready bit survives). The power-up comes 5 us after
// its request. The status is untrusted for 1 us after a request: a read then shows off whatever the domain does.
static uint32_t gCx = 0x00228800u;
static unsigned gCcStores;
static void power_on_values(void) {   // the whole GPU subsystem from reset (the boot)
    for (unsigned w = 0; w < 5; ++w) memset(s.win[w], 0, s.words[w] * 4);
    *W(0, OFF(REG_GMU_CM3_SYSRESET)) = 1;
    *W(0, OFF(REG_GMU_CM3_CFG)) = 0x4052;
    *W(0, AG4F_PWR_CLK_STATUS) = 3;
}
static void cx_flops_reset(void) {   // CX only: the GMU's CX registers and the GPU's; AO (0x57xxx) and the RSCC keep theirs
    const uint32_t ready = *W(0, OFF(REG_GMU_HFI_CTRL_STATUS));
    for (uint32_t off = 0; off < 0x50000u && off / 4 < s.words[0]; off += 4) *W(0, off) = 0;
    memset(s.win[3], 0, s.words[3] * 4);
    *W(0, OFF(REG_GMU_CM3_SYSRESET)) = 1;
    *W(0, OFF(REG_GMU_CM3_CFG)) = 0x4052;
    *W(0, AG4F_PWR_CLK_STATUS) = 3;
    if (s.crash == C_RETAIN) *W(0, OFF(REG_GMU_HFI_CTRL_STATUS)) = ready;
    s.released = 0;
}
static void cx_advance(void) {
    if (s.cx_req && s.cx_pwr && s.crash != C_HELD && s.clock >= s.cx_change_at && !(s.crash == C_BACK && s.cx_flips)) {
        s.cx_pwr = 0; ++s.cx_flips; s.cx_off_since = s.clock;
        if (s.crash != C_KEPT) cx_flops_reset();
    }
    if (s.cx_req && !s.cx_pwr && s.crash == C_BACK && s.clock >= s.cx_off_since + 100u) s.cx_pwr = 1;
    if (!s.cx_req && !s.cx_pwr && s.clock >= s.cx_change_at) s.cx_pwr = 1;
}
static int cc_write(uint32_t off, uint32_t v) {
    if (!agz_cc_allowed(&gCcStores, off, v)) return 1;
    gCx = v;
    if (v == AGZ_CX_COLLAPSE) {s.cx_off = 1; s.cx_req = 1; s.cx_change_at = s.clock + 3u;}
    else {s.cx_off = 0; s.cx_req = 0; s.cx_change_at = s.clock + 5u; if (s.cx_pwr) s.cx_change_at = s.clock;}
    s.cx_target = s.clock + 1u;   // the status lags by 1 us
    return 0;
}
static uint32_t gCxSeen = AGZ_PWR_ON;
static int cc_read32(void *c, unsigned w, uint32_t off, uint32_t *v) {
    (void)c; CHECK(w == AGR_WIN_GPUCC && off == AGC_CX_HWCTRL);
    cx_advance();
    if (s.clock < s.cx_target) {*v = 2u; return 0;}   // inside the untrusted window it may read off (GR-1a's first read)
    gCxSeen = s.cx_pwr ? AGZ_PWR_ON | 2u : 2u;
    *v = gCxSeen; return 0;
}
static int cc_write32(void *c, unsigned w, uint32_t off, uint32_t v) {(void)c; CHECK(w == AGR_WIN_GPUCC); return cc_write(off, v);}

static AdrenoHfiStartupConfig gConfig;
static ShengGmuDevice d;
static ShengGmuConfig gC;
static AdrenoFirmwareBlock gBlocks[32];
static size_t gCount;
static const struct ag4f_io kIo = {0, io_read, io_write, s_barrier, io_delay, io_now, 0};
static const struct ag4f_io kCc = {0, cc_read32, cc_write32, s_barrier, io_delay, io_now, 0};
static void sim_reset(enum crash crash) {
    for (unsigned w = 0; w < 5; ++w) free(s.win[w]);
    memset(&s, 0, sizeof s);
    for (unsigned w = 0; w < 5; ++w) {s.words[w] = sheng_gmu_window_bytes[w] / 4; s.win[w] = calloc(s.words[w] ? s.words[w] : 1, 4);}
    s.crash = crash;
    power_on_values();
    gCx = 0x00228800u; gCcStores = 0; s.cx_pwr = 1; gCxSeen = AGZ_PWR_ON | 2u;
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
struct gr_out {unsigned boot_stores, down_stores, slumber_ok, cold, kept, cx_off_reached, cx_stores, regs_stores; int cx_rc, regs_rc, rsc_rc; struct agz_cx_trace tr; struct agz_regs k; ShengGmuStatus st; struct ag5_result y; struct ag4f_result x; struct ag4f_guard f_boot, f_end; unsigned end_stores; uint32_t gx_end, reset_end;};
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
    // 2 CX: settle, poll, held off 500 us, on (GR-1a2)
    const unsigned before_cx = s.nlog;
    s.cx_off = 0;
    gO.cx_rc = agz_cx_cycle(&kCc, AGR_WIN_GPUCC, AGC_CX_GDSCR, AGC_CX_HWCTRL, &gO.tr);
    gO.cx_stores = s.nlog - before_cx;
    gO.cx_off_reached = gO.tr.off_at_us != 0;
    if (gO.cx_rc) {gO.end_stores = s.nlog; return AG4F_FAULT;}
    // the test registers, then the RSC wake, through their own guards only
    s.rsc_route = 1; s.rsc = (struct agz_rsc){0, 0};
    gO.regs_rc = agz_regs_check(&kIo, &gO.k);
    gO.regs_stores = s.nlog - before_cx;
    if (gO.regs_rc) {s.rsc_route = 0; gO.end_stores = s.nlog; return AG4F_FAULT;}
    if (s.crash != C_NO_WAKE) gO.rsc_rc = agz_rsc_wake(&kIo, &gO.k);
    s.rsc_route = 0;
    if (gO.rsc_rc) {gO.end_stores = s.nlog; return AG4F_FAULT;}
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
    CHECK(gO.end_stores == 187u + 172u);
    CHECK(s.log[185].w == 0 && s.log[185].off == AGZ_RSC_REQ && s.log[185].value == 2u && s.log[186].w == 0 && s.log[186].off == AGZ_RSC_REQ && s.log[186].value == 0u);
    for (unsigned i = 0; i < 172; ++i) CHECK(s.log[187 + i].w == s.log[i].w && s.log[187 + i].off == s.log[i].off && s.log[187 + i].value == s.log[i].value);
    // the CX cycle: the status before, the trace, held off >= 500 us, the test registers cleared, the RSC woken
    CHECK(!gO.cx_rc && (gO.tr.before & AGZ_PWR_ON) && gO.tr.polls_off >= 2u && gO.tr.off_us >= AGZ_CX_MIN_OFF_US && (gO.tr.after_on & AGZ_PWR_ON));
    CHECK(gO.tr.n >= 3u && (gO.tr.e[0].v & AGZ_PWR_ON) && gO.tr.e[0].t_us == 0 && (gO.tr.e[1].v & AGZ_PWR_ON));   // the first poll after the settle: still on
    {unsigned saw_off = 0; for (unsigned i = 0; i < gO.tr.n; ++i) saw_off |= !(gO.tr.e[i].v & AGZ_PWR_ON); CHECK(saw_off);}
    CHECK(!gO.regs_rc && gO.k.qtbl == 0 && gO.k.gen8 == 0 && gO.k.sysreset == 1u && gO.k.seq_busy == 1u && !gO.k.read_failed);   // the RSC still asleep
    CHECK(!gO.rsc_rc && gO.k.ack == 2u && gO.k.seq_busy_after == 0 && s.rsc.next == 2u && !s.rsc.refused && !s.rsc_asleep);
    CHECK(*W(0, AGZ_TEST_QTBL) != 0 && *W(0, AGZ_TEST_GEN8) != 0);   // the replay stored them again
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
    CHECK(gO.slumber_ok && !gO.cold && gO.st == ShengGmuStateMismatch && gO.end_stores == 187u);
    // ---- GR-1a2: GR-1a's failure reproduced: no RSC wake, the kit's phase 1 finds SEQ_BUSY_DRV0 set: Busy, nothing of the load stored ----
    boot(C_NO_WAKE);
    CHECK(gO.slumber_ok && !gO.cx_rc && !gO.regs_rc && !gO.cold && gO.st == ShengGmuBusy && gO.end_stores == 185u && s.rsc_asleep);
    // CX held on by another voter: -852 after the 5 ms poll, the power-up request back, nothing of the GMU touched
    boot(C_HELD);
    CHECK(gO.cx_rc == -852 && gO.tr.polls_off == AGZ_OFF_TRIES && gO.cx_stores == 0 && gO.end_stores == 185u && gCx == AGZ_CX_ON && gCcStores == 2u && !gO.cold);
    // CX off, then on again by itself while the collapse is still requested: -864
    boot(C_BACK);
    CHECK(gO.cx_rc == AGZ_CODE_CX_BACK && gO.tr.back_at_us > gO.tr.off_at_us && gO.tr.back_at_us - gO.tr.off_at_us < AGZ_CX_MIN_OFF_US && gCx == AGZ_CX_ON && gO.end_stores == 185u && !gO.cold);
    // the status reads off but the flops kept their values (registers kept): -865 before any GMU store, the RSC not woken
    boot(C_KEPT);
    CHECK(!gO.cx_rc && gO.regs_rc == AGZ_CODE_KEPT && gO.k.qtbl == 0x60008000u && gO.regs_stores == 0 && gO.end_stores == 185u && s.rsc.next == 0 && !gO.cold);
    // the RSC does not wake: -866 after 10 ms, the cold start never runs
    boot(C_RSC_STUCK);
    CHECK(!gO.cx_rc && !gO.regs_rc && gO.rsc_rc == AGZ_CODE_RSC && gO.k.ack_polls == AGZ_RSC_TRIES && gO.end_stores == 186u && !gO.cold);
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
    // ---- GR-1a2: a failure at each step 1-15 (and the three new codes): the after-stop plan ----
    {
        int codes[AGZ_STEPS + 3]; unsigned n = 0;
        for (unsigned st = 1; st < AGZ_STEPS; ++st) codes[n++] = agz_step_code[st];
        codes[n++] = AGZ_CODE_CX_BACK; codes[n++] = AGZ_CODE_KEPT; codes[n++] = AGZ_CODE_RSC;
        CHECK(n == 18u && AGZ_STEPS == 16u);
        for (unsigned i = 0; i < n; ++i) {
            const struct agz_stop_plan p = agz_after_stop(codes[i], AGZ_AT_S);
            CHECK(p.code == codes[i] && p.sink && p.freeze && p.closed_reset && p.show && p.restart_at == AGZ_AT_S + AGZ_RESTART_S);
            CHECK(agz_judge_code(codes[i], 0, 0) == codes[i] && agz_judge_code(codes[i], 1000, -804) == codes[i]);   // the real code, never -804
        }
        const struct agz_stop_plan none = agz_after_stop(0, AGZ_AT_S);
        CHECK(!none.code && !none.sink && !none.freeze && !none.closed_reset && !none.show && !none.restart_at);
        CHECK(agz_judge_code(0, 1, 0) == -809 && agz_judge_code(0, 1, -805) == -809 && agz_judge_code(0, 0, -805) == -805 && agz_judge_code(0, 0, 0) == 0);
        CHECK(AGZ_RESTART_S == 60u && AGZ_CX_MIN_OFF_US == 500u && AGZ_CX_SETTLE_US == 1u && AGZ_RSC_TRIES * AGZ_RSC_POLL_US == 10000u);
        // after each simulated failure every GMU, GPU and RSCC access stays refused (the probe's gGrDown), nothing more is stored
        static const enum crash fails[] = {C_SLUMBER_NOREPLY, C_HELD, C_BACK, C_KEPT, C_RSC_STUCK, C_NO_WAKE, C_RETAIN, C_GXOFF, C_GXLATE};
        for (unsigned i = 0; i < sizeof fails / sizeof *fails; ++i) {
            boot(fails[i]);
            s.down_all = 1;
            const unsigned before = s.nlog; uint32_t v = 0;
            CHECK(s_read(0, 0, OFF(REG_GMU_CM3_SYSRESET), &v) == 1 && s_read(0, 3, 0, &v) == 1 && s_read(0, 1, AGZ_RSC_BUSY, &v) == 1);
            CHECK(s_write(0, 0, AG4E_DOORBELL, 1u) == 1 && s_write(0, 3, AG5_GBIF_HALT, 1u) == 1 && s_write(0, 0, AGZ_RSC_REQ, 2u) == 1 && s.nlog == before);
        }
    }
    // the new guards' refusals
    {struct agz_rsc g = {0, 0};
     CHECK(!agz_rsc_allow(&g, 0, AGZ_RSC_REQ, 0u) && g.refused == 1); ++refusals;           // 0 before 2
     g = (struct agz_rsc){0, 0}; CHECK(!agz_rsc_allow(&g, 0, AGZ_RSC_REQ, 1u)); ++refusals;  // the sleep request
     g = (struct agz_rsc){0, 0}; CHECK(!agz_rsc_allow(&g, 1, AGZ_RSC_REQ, 2u)); ++refusals;
     g = (struct agz_rsc){0, 0}; CHECK(!agz_rsc_allow(&g, 0, AGZ_RSC_ACK, 2u)); ++refusals;
     g = (struct agz_rsc){0, 0}; CHECK(agz_rsc_allow(&g, 0, AGZ_RSC_REQ, 2u) && !agz_rsc_allow(&g, 0, AGZ_RSC_REQ, 2u)); ++refusals;   // twice
     g = (struct agz_rsc){0, 0}; CHECK(agz_rsc_allow(&g, 0, AGZ_RSC_REQ, 2u) && agz_rsc_allow(&g, 0, AGZ_RSC_REQ, 0u) && !agz_rsc_allow(&g, 0, AGZ_RSC_REQ, 0u)); ++refusals;
     g = (struct agz_rsc){0, 0}; CHECK(!agz_rsc_allow(&g, 0, AGZ_RSC_REQ, 0u) && !agz_rsc_allow(&g, 0, AGZ_RSC_REQ, 2u)); ++refusals;  // once refused, nothing
     CHECK(agz_regs_read_allowed(0, AGZ_TEST_QTBL) && agz_regs_read_allowed(0, AGZ_TEST_GEN8) && agz_regs_read_allowed(0, AG4D_SYSRESET) && agz_regs_read_allowed(0, AGZ_RSC_ACK) && agz_regs_read_allowed(1, AGZ_RSC_BUSY));
     CHECK(!agz_regs_read_allowed(0, AGZ_RSC_BUSY) && !agz_regs_read_allowed(1, AGZ_TEST_QTBL) && !agz_regs_read_allowed(0, AGZ_RSC_REQ) && !agz_regs_read_allowed(3, 0) && !agz_regs_read_allowed(1, AG5_RSC_STATUS0)); refusals += 5;}
    // BE6: A9 (784375) votes raise and climb; either GR bit alone, or both (3929527), votes neither
    CHECK(!agz_be6_skip(0u) && !agz_be6_skip(784375u) && agz_be6_skip(3929527u) && agz_be6_skip(784375u | AGZ_BIT_RECOVERY) && agz_be6_skip(784375u | AGZ_BIT_PLANNED));
    printf("PASS check-gpu-gr: planned reset = the release + G5's 12 slumber stores, CX collapse/power-up, the replay's 172 stores identical to the boot's, GX kept; "
           "stale ready and GX-off refused; GR-1a2: CX settle/trace/500 us, registers kept -865, RSC wake (no wake = Busy), -852/-864/-866, "
           "steps 1-15 stop plan, BE6 no raise/climb; %u refusals\n", refusals);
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
