// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G4d (AmethystGpuG4d.h). The REAL ShengGmu.c (gen8 branches, SHENG_GMU_HOST_TEST) and the real AdrenoHfi/AdrenoFirmware run against
// simulated GMU / RSCC / GPU / CX_MISC windows through the guard, exactly as the probe wires them (every store asks ag4d_allow first). Proves:
//   1 the complete store sequence of a successful load equals an independently written list (literal offsets and values below, the TCM words taken from the
//     pinned firmware's own block table): 163 stores, none refused, all in the GMU window except the six GBIF stores; the guard's own plan agrees;
//   2 the only reads are the GMU window and RSCC SEQ_BUSY_DRV0; CX_MISC / PDC are never touched; no doorbell, no RSCC/GPU store other than the six GBIF ones;
//   3 the release (SYSRESET = 0) happens exactly once, after every TCM word was read back;
//   4 injected failures (store I/O error at EVERY store index, TCM read-back mismatch, FW_INIT never ready, HFI never ready, fault bit, stale state, wrong
//     firmware hash) end with no store outside the plan except SYSRESET = 1, never release before the read-back passed, and the right verdict;
//   5 the post-PASS reassert (the stage's own last store) and the verdict function; 6 the guard refuses every out-of-plan store.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SHENG_GMU_HOST_TEST 1
#include "ShengGmu.h"
#include "ShengGmuSource.h"
#include "ShengGmuFirmware.h"
#include "AdrenoFirmware.h"
#include "AmethystGpuG4d.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
extern void check_g4d_sha256(const uint8_t *bytes, size_t length, uint8_t digest[32]);

#define OFF_RESET ag4d_core_offset(REG_GMU_CM3_SYSRESET)
#define OFF_HFI_STATUS ag4d_core_offset(REG_GMU_HFI_CTRL_STATUS)
#define OFF_HFI_INIT ag4d_core_offset(REG_GMU_HFI_CTRL_INIT)
#define OFF_AO ag4d_core_offset(REG_GMU_AO_HOST_INTERRUPT_STATUS)
#define OFF_INFO ag4d_core_offset(REG_GMU_GMU2HOST_INTR_INFO)
#define OFF_INIT ag4d_core_offset(REG_GMU_CM3_FW_INIT_RESULT)
#define OFF_DTCM_VER (ag4d_core_offset(REG_GMU_CM3_DTCM_START + 0xff8))

struct logent {unsigned w; uint32_t off, value;};
struct sim {
    uint32_t *win[5]; size_t words[5];
    struct ag4d_guard g; int guarded;
    struct logent log[256]; unsigned nlog;
    unsigned attempts, doorbells;
    int fail_attempt;        // the attempt (write call) with this index fails with an I/O error before reaching the guard, -1 none
    int corrupt_read_off;    // flip a bit on every read of this GMU offset (0 none)
    int never_fw_ready, never_hfi_ready, fault_ao, released;
    uint64_t clock;
    unsigned bad_reads;      // reads outside the allowed set
};
static uint32_t *W(struct sim *s, unsigned w, uint32_t off) {CHECK(w < 5 && off / 4 < s->words[w]); return &s->win[w][off / 4];}
static int s_read(void *c, unsigned w, size_t off, uint32_t *v) {
    struct sim *s = c;
    if (!(w == 0 || (w == 1 && off == 0x404))) ++s->bad_reads;      // proof 2: nothing else is ever read
    if (s->guarded && !ag4d_read_allowed(&s->g, w, off)) return 1;
    *v = *W(s, w, off);
    if (w == 0 && s->corrupt_read_off && off == (size_t)s->corrupt_read_off) *v ^= 1;
    if (w == 0 && off == OFF_INIT && s->released && !s->never_fw_ready) {   // the rule of ShengGmu.c: version word <= 0x20010004 -> 0xbabeface, else 0x100
        const uint32_t ver = *W(s, 0, OFF_DTCM_VER);
        *v = ver <= UINT32_C(0x20010004) ? UINT32_C(0xbabeface) : UINT32_C(0x100);
    }
    if (w == 0 && off == OFF_AO && s->fault_ao && s->released) *v = 1;
    return 0;
}
static int s_write(void *c, unsigned w, size_t off, uint32_t v) {
    struct sim *s = c;
    const unsigned attempt = s->attempts++;
    if (s->fail_attempt >= 0 && (int)attempt == s->fail_attempt) return 1;   // the access fails before it is accepted
    if (s->guarded && !ag4d_allow(&s->g, w, off, v)) return 1;               // never reaches the bus
    CHECK(s->nlog < 256);
    s->log[s->nlog++] = (struct logent){w, (uint32_t)off, v};
    if (w == 0 && off == 0x47650) ++s->doorbells;
    *W(s, w, off) = v;
    if (w == 0 && off == OFF_RESET) s->released = (v == 0);
    if (w == 0 && off == OFF_HFI_INIT && v == 1 && !s->never_hfi_ready) *W(s, 0, OFF_HFI_STATUS) = 1;
    return 0;
}
static int s_barrier(void *c) {(void)c; return 0;}
static int sv_sha(void *c, const void *b, size_t n, uint8_t d[32]) {(void)c; check_g4d_sha256(b, n, d); return 0;}
static int sv_now(void *c, uint64_t *t) {struct sim *s = c; s->clock += 1; *t = s->clock; return 0;}
static int sv_wait(void *c, unsigned us) {struct sim *s = c; s->clock += us; return 0;}

static uint32_t mem_icache[0xffc000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_dummy[0x4000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_debug[0x7000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_log[0x4000 / 4] __attribute__((aligned(4096)));
static uint32_t mem_hfi[0x4000 / 4] __attribute__((aligned(4096)));
static uint8_t fw_copy[sizeof sheng_gmu_firmware];

static void sim_reset(struct sim *s, int guarded) {
    for (unsigned w = 0; w < 5; ++w) free(s->win[w]);
    memset(s, 0, sizeof *s);
    for (unsigned w = 0; w < 5; ++w) {s->words[w] = sheng_gmu_window_bytes[w] / 4; s->win[w] = calloc(s->words[w] ? s->words[w] : 1, 4);}
    s->guarded = guarded; s->fail_attempt = -1;
    *W(s, 0, OFF_RESET) = 1;                       // held in reset (G4c2's state)
    *W(s, 0, ag4d_core_offset(REG_GMU_CM3_CFG)) = 0x4052;
}
struct run_out {ShengGmuStatus status; ShengGmuResult r; AdrenoFirmwareBlock blocks[32]; size_t count; int init_ok;};
static void run(struct sim *s, const uint8_t *fw, struct run_out *o) {
    memset(mem_icache, 0xa5, sizeof mem_icache); memset(mem_dummy, 0xa5, sizeof mem_dummy); memset(mem_debug, 0xa5, sizeof mem_debug);
    memset(mem_log, 0xa5, sizeof mem_log); memset(mem_hfi, 0xa5, sizeof mem_hfi);
    static ShengGmuDevice d;
    memset(&d, 0, sizeof d);
    d.io.cookie = s; d.io.read32 = s_read; d.io.write32 = s_write; d.io.barrier = s_barrier;
    for (unsigned w = 0; w < ShengGmuWindows; ++w) d.io.bytes[w] = sheng_gmu_window_bytes[w];
    d.services = (ShengGmuServices){s, sv_sha, sv_now, sv_wait};
    ShengGmuConfig c; memset(&c, 0, sizeof c);
    c.chip_id = SHENG_GMU_CHIP_ID; c.firmware = fw; c.firmware_bytes = sizeof sheng_gmu_firmware; c.poll_budget = 100;
    c.icache = (ShengGmuMemory){mem_icache, sizeof mem_icache, 0x4000};
    c.dummy = (ShengGmuMemory){mem_dummy, sizeof mem_dummy, 0x60000000};
    c.debug = (ShengGmuMemory){mem_debug, sizeof mem_debug, 0x60400000};
    c.log = (ShengGmuMemory){mem_log, sizeof mem_log, 0x60004000};
    c.hfi = (ShengGmuMemory){mem_hfi, sizeof mem_hfi, 0x60008000};
    // the probe's order: plan the blocks (same regions as ShengGmu.c), build the guard, then run
    const AdrenoFirmwareRegion regions[] = {{0, 0x4000, 1}, {0x4000, 0xffc000, 2}, {0x10004000, 0x4000, 3}};
    o->count = 0;
    CHECK(AdrenoFirmwarePlanGmu(fw, sizeof sheng_gmu_firmware, regions, 3, o->blocks, 32, &o->count) == AdrenoFirmwareSuccess);
    o->init_ok = ag4d_init(&s->g, fw, sizeof sheng_gmu_firmware, o->blocks, o->count, (uint32_t)c.hfi.iova, (uint32_t)c.log.iova);
    o->status = ShengGmuLoadAndStartHfi(&d, &c, &o->r);
}
static struct ag4d_result_view view(const struct run_out *o) {
    return (struct ag4d_result_view){o->status, o->r.phase, o->r.complete_hash_verified, o->r.reset_verified, o->r.firmware_ready_observed,
                                     o->r.hfi_ready_observed, o->r.firmware_init_result, o->r.hfi_status};
}
// The independent expectation: literal offsets and values; TCM words from the firmware's own blocks (ITCM base 0x36000, DTCM base 0x3a000:
// itcm 123 words at 0x36000, dtcm 10 words at 0x3df98 and 6 words at 0x3dfdc).
static unsigned expect_list(const uint8_t *fw, const AdrenoFirmwareBlock *b, size_t count, struct logent *out) {
    unsigned n = 0;
    out[n++] = (struct logent){0, 0x46fb4, 1}; out[n++] = (struct logent){0, 0x46fb0, 1};
    for (size_t i = 0; i < count; ++i) {
        if (!b[i].bytes || b[i].region_identifier == 2) continue;
        for (uint32_t at = 0; at < b[i].bytes; at += 4) {
            const uint8_t *p = fw + b[i].payload_offset + at;
            const uint32_t word = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
            const uint32_t off = b[i].region_identifier == 1 ? 0x36000u + b[i].address + at : 0x3a000u + (b[i].address - 0x10004000u) + at;
            out[n++] = (struct logent){0, off, word};
        }
    }
    static const struct logent tail[22] = {{0,0x47070,0},{0,0x47004,2},{0,0x47614,0x60008000u},{0,0x47610,1},{0,0x57c44,0x80c808c0u},{0,0x470b4,0x4052},
        {0,0x47728,0x8030000u},{0,0x47720,0x60004003u},{3,0xf00c,0x71e20},{3,0xf010,0x71e20},{3,0xf014,0x71e20},{3,0xf018,0x71e20},{3,0xf000,0x20023000u},
        {3,0xf000,0x20023000u},{0,0x4642c,0x33},{0,0x4603c,1},{0,0x46000,1},{0,0x46004,1},{0,0x47000,1},{0,0x47724,0},{0,0x47000,0},{0,0x47618,1}};
    for (unsigned i = 0; i < 22; ++i) out[n++] = tail[i];
    return n;
}
// after any failed run: every store that reached the bus is a plan store (a prefix of the expected list) or a SYSRESET = 1; the release only if allowed
static void check_prefix(const struct sim *s, const struct logent *ex, unsigned nex, unsigned release_ok) {
    unsigned plan = 0;
    for (unsigned i = 0; i < s->nlog; ++i) {
        if (plan < nex && !memcmp(&s->log[i], &ex[plan], sizeof(struct logent))) {++plan; continue;}
        CHECK(s->log[i].w == 0 && s->log[i].off == 0x47000 && s->log[i].value == 1);   // otherwise only the recovery assert
    }
    unsigned rel = 0;
    for (unsigned i = 0; i < s->nlog; ++i) if (s->log[i].w == 0 && s->log[i].off == 0x47000 && s->log[i].value == 0) ++rel;
    CHECK(rel == (release_ok ? 1u : 0u) || (release_ok && rel <= 1));
    CHECK(!(rel && !release_ok));
}
int main(void) {
    memcpy(fw_copy, sheng_gmu_firmware, sizeof fw_copy);
    struct sim s; memset(&s, 0, sizeof s);
    struct run_out o; struct logent ex[256]; struct ag4d_result_view v;
    uint8_t dig[32]; check_g4d_sha256(sheng_gmu_firmware, sizeof sheng_gmu_firmware, dig); CHECK(!memcmp(dig, sheng_gmu_firmware_sha256, 32));
    CHECK(AG4D_PLAN_TOTAL == 163u && AG4D_MAX_STORES == 166u && AG4D_TAIL == 22u);
    // ---- 1/2/3: the successful run, guarded and unguarded ----
    sim_reset(&s, 1); run(&s, sheng_gmu_firmware, &o);
    CHECK(o.init_ok && s.g.tcm_count == 139 && o.status == ShengGmuSuccess && o.r.phase == 7 && o.r.complete_hash_verified && o.r.firmware_ready_observed && o.r.hfi_ready_observed);
    CHECK(o.r.reset_verified == 0 && (o.r.firmware_init_result == 0xbabefaceu || o.r.firmware_init_result == 0x100u) && (o.r.hfi_status & 1));
    printf("firmware version word %08x -> ready value %08x\n", *W(&s, 0, OFF_DTCM_VER), o.r.firmware_init_result);   // ShengGmu clears reset_verified at the release
    CHECK(s.g.next == AG4D_PLAN_TOTAL && s.g.stores == 163 && s.g.refused == 0 && s.g.extra_reset == 0 && s.g.released == 1 && s.g.reads_refused == 0 && s.bad_reads == 0);
    const unsigned nex = expect_list(sheng_gmu_firmware, o.blocks, o.count, ex);
    CHECK(nex == 163 && s.nlog == 163);
    for (unsigned i = 0; i < nex; ++i) CHECK(s.log[i].w == ex[i].w && s.log[i].off == ex[i].off && s.log[i].value == ex[i].value);
    unsigned itcm = 0, dtcm = 0, gpu = 0, gmu = 0, rel0 = 0;
    for (unsigned i = 0; i < s.nlog; ++i) {
        if (s.log[i].w == 3) ++gpu; else {CHECK(s.log[i].w == 0); ++gmu;}
        if (s.log[i].w == 0 && s.log[i].off >= 0x36000 && s.log[i].off < 0x3a000) ++itcm;
        if (s.log[i].w == 0 && s.log[i].off >= 0x3a000 && s.log[i].off < 0x3e000) ++dtcm;
        if (s.log[i].w == 0 && s.log[i].off == 0x47000 && s.log[i].value == 0) ++rel0;
    }
    CHECK(itcm == 123 && dtcm == 16 && gpu == 6 && gmu == 157 && rel0 == 1 && s.doorbells == 0);
    CHECK(ex[2].off == 0x36000 && ex[2 + 123].off == 0x3df98 && ex[2 + 133].off == 0x3dfdc && ex[2 + 139 - 1].off == 0x3dff0);
    CHECK(s.log[2 + 139 + 20].off == 0x47000 && s.log[2 + 139 + 20].value == 0 && s.log[2 + 139 + 19].off == 0x47724);   // the one release, after every TCM store and the config stores
    struct sim u; memset(&u, 0, sizeof u); sim_reset(&u, 0); run(&u, sheng_gmu_firmware, &o);   // unguarded: the same sequence
    CHECK(u.nlog == s.nlog && o.status == ShengGmuSuccess); for (unsigned i = 0; i < u.nlog; ++i) CHECK(!memcmp(&u.log[i], &s.log[i], sizeof(struct logent)));
    // ---- 5: post-PASS reassert and the verdict ----
    sim_reset(&s, 1); run(&s, sheng_gmu_firmware, &o); v = view(&o);
    CHECK(ag4d_verdict(&s.g, &v, 0) == -43);                 // reassert not verified
    CHECK(ag4d_verdict(&s.g, &v, 1) == -44);                 // the reassert store has not been made: post_pass == 0
    CHECK(s_write(&s, 0, AG4D_SYSRESET, 1) == 0 && s.g.post_pass == 1 && s.g.stores == 164 && s.g.extra_reset == 0);
    CHECK(ag4d_verdict(&s.g, &v, 1) == 1);
    v.init_result = 0x100; CHECK(ag4d_verdict(&s.g, &v, 1) == 1);          // both ready values are accepted (owner decision)
    v.init_result = 0x101; CHECK(ag4d_verdict(&s.g, &v, 1) == -44);
    v.init_result = 0xbabefaceu; v.hfi_ready = 0; CHECK(ag4d_verdict(&s.g, &v, 1) == -44);
    v.hfi_ready = 1; v.phase = 6; CHECK(ag4d_verdict(&s.g, &v, 1) == -44);
    v.phase = 7;
    CHECK(s_write(&s, 0, AG4D_SYSRESET, 1) == 0 && s.g.extra_reset == 1 && ag4d_verdict(&s.g, &v, 1) == -44);   // a second assert is allowed but is not a clean PASS
    CHECK(s_write(&s, 0, AG4D_SYSRESET, 1) == 0 && s.g.extra_reset == 2);
    CHECK(s_write(&s, 0, AG4D_SYSRESET, 1) == 1 && s.g.refused == 1);                                         // the third is refused
    CHECK(s_write(&s, 0, AG4D_SYSRESET, 0) == 1 && s.g.refused == 2);                                         // never a second release
    // ---- 4a: an access failure at EVERY plan store ----
    const unsigned release_index = 2 + 139 + 20;
    for (unsigned k = 0; k < 163; ++k) {
        sim_reset(&s, 1); s.fail_attempt = (int)k; run(&s, sheng_gmu_firmware, &o);
        CHECK(o.status == ShengGmuIoError && s.g.refused == 0 && s.g.extra_reset <= 1 && s.bad_reads == 0);
        check_prefix(&s, ex, nex, k > release_index);
        CHECK(!(k <= release_index && s.released) && s.g.released == (k > release_index));
        CHECK(*W(&s, 0, OFF_RESET) == 1 && o.r.reset_verified == 1);                                      // the recovery assert held and read back 1
        v = view(&o); CHECK(ag4d_verdict(&s.g, &v, 0) == -37);
    }
    // ---- 4b: TCM read-back mismatch (ITCM first/last word, DTCM both blocks): no release, reset verified, -39 ----
    const uint32_t bad_off[4] = {0x36000, 0x36000 + 122 * 4, 0x3df98, 0x3dff0};
    for (unsigned b = 0; b < 4; ++b) {
        sim_reset(&s, 1); s.corrupt_read_off = (int)bad_off[b]; run(&s, sheng_gmu_firmware, &o);
        CHECK(o.status == ShengGmuStateMismatch && s.g.refused == 0 && s.g.released == 0 && !s.released && o.r.reset_verified == 1 && s.bad_reads == 0);
        check_prefix(&s, ex, nex, 0);
        CHECK(s.g.next == 2 + 139 || s.g.next == 2 + 139 + 0);      // every TCM word was written, none of the config stores
        v = view(&o); CHECK(ag4d_verdict(&s.g, &v, 0) == -39);
    }
    // ---- 4c: FW_INIT never ready / HFI never ready / fault bit after release: reset reasserted and verified ----
    sim_reset(&s, 1); s.never_fw_ready = 1; run(&s, sheng_gmu_firmware, &o);
    CHECK(o.status == ShengGmuTimeout && s.g.released == 1 && s.g.refused == 0 && o.r.reset_verified == 1 && *W(&s, 0, OFF_RESET) == 1); check_prefix(&s, ex, nex, 1);
    v = view(&o); CHECK(ag4d_verdict(&s.g, &v, 0) == -36);
    sim_reset(&s, 1); s.never_hfi_ready = 1; run(&s, sheng_gmu_firmware, &o);
    CHECK(o.status == ShengGmuTimeout && o.r.firmware_ready_observed && !o.r.hfi_ready_observed && o.r.reset_verified == 1 && *W(&s, 0, OFF_RESET) == 1); check_prefix(&s, ex, nex, 1);
    v = view(&o); CHECK(ag4d_verdict(&s.g, &v, 0) == -36);
    sim_reset(&s, 1); s.fault_ao = 1; run(&s, sheng_gmu_firmware, &o);
    CHECK(o.status == ShengGmuFault && o.r.reset_verified == 1); v = view(&o); CHECK(ag4d_verdict(&s.g, &v, 0) == -40);
    // the same failure where the reset readback is not 1: STOP verdict -42
    v = view(&o); v.reset_verified = 0; CHECK(ag4d_verdict(&s.g, &v, 0) == -42);
    // ---- 4d: preconditions: nothing may be stored ----
    sim_reset(&s, 1); *W(&s, 0, OFF_RESET) = 0; run(&s, sheng_gmu_firmware, &o);                           // CM3 not in reset
    CHECK(o.status == ShengGmuBusy && s.nlog == 0 && s.attempts == 0); v = view(&o); CHECK(ag4d_verdict(&s.g, &v, 0) == -33);
    sim_reset(&s, 1); *W(&s, 0, OFF_HFI_STATUS) = 1; run(&s, sheng_gmu_firmware, &o);                      // stale HFI ready
    CHECK(o.status == ShengGmuStateMismatch && s.nlog == 0 && s.attempts == 0); v = view(&o); CHECK(ag4d_verdict(&s.g, &v, 0) == -39);
    sim_reset(&s, 1); *W(&s, 1, 0x404) = 1; run(&s, sheng_gmu_firmware, &o);                               // RSCC busy
    CHECK(o.status == ShengGmuBusy && s.nlog == 0 && s.attempts == 0);
    sim_reset(&s, 1); fw_copy[1000] ^= 1; run(&s, fw_copy, &o); fw_copy[1000] ^= 1;                         // wrong firmware hash
    CHECK(o.status == ShengGmuFirmware && s.nlog == 0 && s.attempts == 0); v = view(&o); CHECK(ag4d_verdict(&s.g, &v, 0) == -33);
    // ---- 6: the guard refuses every out-of-plan store ----
    struct ag4d_guard g; sim_reset(&s, 1); run(&s, sheng_gmu_firmware, &o);   // only to get blocks and a firmware plan
    CHECK(ag4d_init(&g, sheng_gmu_firmware, sizeof sheng_gmu_firmware, o.blocks, o.count, 0x60008000u, 0x60004000u));
    static const struct {unsigned w; uint32_t off, value;} bad[] = {
        {0,0x46fb0,1}, {0,0x46fb4,2}, {0,0x46fb4,0}, {1,0x404,0}, {1,0,1}, {1,0x404,1}, {2,0,0}, {4,0,0}, {4,0x1000,1}, {3,0xf000,0x20023000u}, {3,0xf020,0}, {3,0,0},
        {0,0x47650,1}, {0,0x47650,0x40000000u}, {0,0x47650,0x80000000u}, {0,0x47000,0}, {0,0x47000,0x80000000u}, {0,0x47618,1}, {0,0x57c44,0x80c808c0u},
        {0,0x36000,0}, {0,0x0,0}, {0,0x68000,1}, {5,0,0}, {0,0x47004,2}};
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        const unsigned before = g.refused;
        if (bad[i].w == 0 && bad[i].off == 0x47000 && bad[i].value == 1) continue;
        CHECK(ag4d_allow(&g, bad[i].w, bad[i].off, bad[i].value) == 0 && g.refused == before + 1 && g.next == 0 && g.stores == 0);
    }
    CHECK(g.first_refused_window == 0 && g.first_refused_offset == 0x46fb0);
    CHECK(ag4d_allow(&g, 0, 0x46fb4, 1) && ag4d_allow(&g, 0, 0x46fb0, 1) && g.next == 2);
    // TCM: wrong value, wrong offset, skipping ahead, repeating
    const unsigned r0 = g.refused;
    CHECK(!ag4d_allow(&g, 0, g.tcm[0].offset, g.tcm[0].value ^ 1) && !ag4d_allow(&g, 0, g.tcm[0].offset + 4, g.tcm[0].value) &&
          !ag4d_allow(&g, 0, g.tcm[1].offset, g.tcm[1].value) && !ag4d_allow(&g, 0, 0x46fb0, 1) && g.refused == r0 + 4 && g.next == 2);
    for (unsigned i = 0; i < 139; ++i) CHECK(ag4d_allow(&g, 0, g.tcm[i].offset, g.tcm[i].value));
    CHECK(g.next == 141 && !g.released);
    CHECK(!ag4d_allow(&g, 0, 0x47000, 0) && !g.released);   // the release is not next
    for (unsigned i = 0; i < AG4D_TAIL; ++i) {
        unsigned w; uint32_t off, val; ag4d_entry(&g, g.next, &w, &off, &val);
        if (i == AG4D_T_RELEASE) {CHECK(!g.released);}
        CHECK(ag4d_allow(&g, w, off, val));
    }
    CHECK(g.next == AG4D_PLAN_TOTAL && g.released == 1);
    CHECK(!ag4d_allow(&g, 0, 0x47000, 0) && !ag4d_allow(&g, 0, 0x47618, 1) && !ag4d_allow(&g, 0, 0x47650, 1));   // after the plan: no second release, no repeat, no doorbell
    // reads
    struct ag4d_guard rg = g;
    CHECK(ag4d_read_allowed(&rg, 0, 0x47000) && ag4d_read_allowed(&rg, 1, 0x404) && !ag4d_read_allowed(&rg, 1, 0x400) && !ag4d_read_allowed(&rg, 3, 0xf000) &&
          !ag4d_read_allowed(&rg, 4, 0) && !ag4d_read_allowed(&rg, 2, 0) && rg.reads_refused == 4);
    // init refuses a wrong TCM plan; a guard that is not ready refuses everything and its verdict is -30
    struct ag4d_guard bad_g;
    CHECK(!ag4d_init(&bad_g, sheng_gmu_firmware, sizeof sheng_gmu_firmware, o.blocks, o.count - 1, 0x60008000u, 0x60004000u) || bad_g.tcm_count != 139);
    CHECK(!bad_g.ready && !ag4d_allow(&bad_g, 0, 0x46fb4, 1) && ag4d_verdict(&bad_g, &(struct ag4d_result_view){0, 7, 1, 1, 1, 1, 0xbabefaceu, 1}, 1) == -30);
    printf("PASS check-gpu-g4d: 163 stores = independent list (itcm 123, dtcm 16, gpu 6, release once), 163 injected access failures + TCM/FW/HFI/fault/precondition cases, %zu refused stores\n",
           sizeof bad / sizeof bad[0]);
    return 0;
}
