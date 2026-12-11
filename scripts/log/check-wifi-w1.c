// SPDX-License-Identifier: BSD-2-Clause-Patent
// W1 host test (PLAN-wifi.md 29.5): the step engine with a fault at every step (later steps never run, no undo exists, DSP STATE UNKNOWN
// exactly from the first PAS call, the crash reason read from auth on), every pure gate, the SCM table against the encoders (no PAS
// shutdown), SMEM allocation on a synthetic partition, SMP2P out entries + the slave-kernel bits, QMP against a model AOP, GLINK IPCRTR +
// QRTR against a second instance of the same library as the WPSS (hello, NEW_SERVER 69), and the firmware layout of a synthetic ELF whose
// program headers carry the pinned wpss.bNN sizes (split read, pieces vs pins, metadata, placement in the carveout).
// Built with -fsanitize=address,undefined by build-gpu-w1.py, which also runs the mutants.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "QcomGlink.h"
#include "QcomMdt.h"
#include "QcomQmp.h"
#include "QcomQrtr.h"
#include "QcomScm.h"
#include "QcomSmem.h"
#include "QcomSmp2p.h"
#include "AmethystWifiFat.h"
#include "AmethystWifiFwPins.h"
#include "AmethystWifiW1.h"

static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)

// ---------------------------------------------------------------- engine
static int called[AW1_STEPS], fail_at = -1, fail_rc = -7, wlfw_ret = 0x101, crash_calls;
static char lastlog[16384];
static void logx(void *c, const char *fmt, ...) {
    (void)c; va_list ap; va_start(ap, fmt);
    size_t n = strlen(lastlog);
    if (n < sizeof lastlog - 1) vsnprintf(lastlog + n, sizeof lastlog - n, fmt, ap);
    va_end(ap);
}
static void crash(void *c) {(void)c; ++crash_calls;}
#define STEP(n) static int s##n(void *c) {(void)c; ++called[n]; if (fail_at == n) return fail_rc; return n == 15 ? wlfw_ret : 0;}
STEP(0) STEP(1) STEP(2) STEP(3) STEP(4) STEP(5) STEP(6) STEP(7) STEP(8) STEP(9) STEP(10) STEP(11) STEP(12) STEP(13) STEP(14) STEP(15) STEP(16)
static Aw1Io engine(void) {
    Aw1Io io = {0, {s0, s1, s2, s3, s4, s5, s6, s7, s8, s9, s10, s11, s12, s13, s14, s15, s16}, crash, logx};
    memset(called, 0, sizeof called); crash_calls = 0; lastlog[0] = 0;
    return io;
}
static void test_engine(void) {
    Aw1Result r;
    fail_at = -1; Aw1Io io = engine();
    CHECK(aw1_run(&io, &r) == 1); CHECK(r.verdict == 1); CHECK(r.wlfw_instance == 0x101); CHECK(r.step_reached == 16); CHECK(!r.unknown);
    for (unsigned s = 0; s < AW1_STEPS; ++s) CHECK(called[s] == 1);
    CHECK(crash_calls == 0); CHECK(strstr(lastlog, "UNKNOWN") == NULL); CHECK(strstr(lastlog, "stop") == NULL);
    // a fault at every step, with three kinds of code
    const int codes[3] = {-1, -60, -5};
    for (unsigned s = 0; s < AW1_STEPS; ++s)
        for (unsigned k = 0; k < 3; ++k) {
            fail_at = (int)s; fail_rc = codes[k]; io = engine();
            const int v = aw1_run(&io, &r);
            CHECK(v == -400 - (int)s); CHECK(r.verdict == v); CHECK(r.step_reached == (int)s); CHECK(r.last_rc == codes[k]);
            for (unsigned t = 0; t <= s; ++t) CHECK(called[t] == 1);
            for (unsigned t = s + 1; t < AW1_STEPS; ++t) CHECK(called[t] == 0);   // later steps never run
            CHECK(r.unknown == (s >= 9));
            CHECK((strstr(lastlog, "DSP STATE UNKNOWN") != NULL) == (s >= 9));
            CHECK(crash_calls == (s >= 12 ? 1 : 0));
            CHECK(strstr(lastlog, "nothing undone, nothing retried, nothing shut down") != NULL);
            char want[64]; snprintf(want, sizeof want, "w1 stop step=%u (%s) rc=%d", s, aw1_names[s], codes[k]);
            CHECK(strstr(lastlog, want) != NULL);
        }
    // wlfw: instance 0 counts as found; a negative code stops
    fail_at = -1; wlfw_ret = 0; io = engine(); CHECK(aw1_run(&io, &r) == 1); CHECK(r.wlfw_instance == 0); CHECK(called[16] == 1);
    wlfw_ret = -60; io = engine(); CHECK(aw1_run(&io, &r) == AW1_VERDICT(15)); CHECK(called[16] == 0); CHECK(r.unknown);
    wlfw_ret = 0x101;
    CHECK(AW1_FIRST_PAS == 9); CHECK(!strcmp(aw1_names[9], "pas-init")); CHECK(!strcmp(aw1_names[12], "pas-auth"));
    CHECK(!strcmp(aw1_names[0], "firmware")); CHECK(!strcmp(aw1_names[2], "sleepclk"));   // firmware and read-only gates before any write
}

// ---------------------------------------------------------------- gates + SCM
static void test_gates(void) {
    // carveout vs XNU's range (D1a: XNU above 4 GiB)
    CHECK(aw1_carveout_ok(AW1_CARVEOUT, AW1_CARVEOUT_BYTES, 0x8bf87c000ull, 0x200000000ull));
    CHECK(aw1_carveout_ok(AW1_CARVEOUT, AW1_CARVEOUT_BYTES, AW1_CARVEOUT + AW1_CARVEOUT_BYTES, 0x1000));   // touching above: ok
    CHECK(aw1_carveout_ok(AW1_CARVEOUT, AW1_CARVEOUT_BYTES, 0x80000000ull, AW1_CARVEOUT - 0x80000000ull)); // touching below: ok
    CHECK(!aw1_carveout_ok(AW1_CARVEOUT, AW1_CARVEOUT_BYTES, 0x80000000ull, 0x40000000ull));               // inside
    CHECK(!aw1_carveout_ok(AW1_CARVEOUT, AW1_CARVEOUT_BYTES, AW1_CARVEOUT + 0x1000, 0x1000));              // a page inside
    CHECK(!aw1_carveout_ok(AW1_CARVEOUT, AW1_CARVEOUT_BYTES, AW1_CARVEOUT - 0x1000, 0x2000));              // overlaps the start
    CHECK(!aw1_carveout_ok(AW1_CARVEOUT, AW1_CARVEOUT_BYTES, AW1_CARVEOUT + AW1_CARVEOUT_BYTES - 1, 0x10)); // overlaps the end
    CHECK(!aw1_carveout_ok(AW1_CARVEOUT, AW1_CARVEOUT_BYTES, 0, 0));                                       // no range known
    CHECK(!aw1_carveout_ok(AW1_CARVEOUT, 0, 0x8bf87c000ull, 0x1000));
    CHECK(!aw1_carveout_ok(~0ull - 0x10, 0x100, 0x1000, 0x1000));
    // TLMM 44
    CHECK(aw1_tlmm_pre_ok(0x001, 0x0)); CHECK(aw1_tlmm_pre_ok(0x001, 0x1));   // in/out bit 0 = the input level
    CHECK(!aw1_tlmm_pre_ok(0x001, 0x2)); CHECK(!aw1_tlmm_pre_ok(0x200, 0x0)); CHECK(!aw1_tlmm_pre_ok(0x003, 0x0)); CHECK(!aw1_tlmm_pre_ok(0x005, 0));
    CHECK(aw1_tlmm_post_ok(0x200, 0x2)); CHECK(aw1_tlmm_post_ok(0x200, 0x3));
    CHECK(!aw1_tlmm_post_ok(0x200, 0x0)); CHECK(!aw1_tlmm_post_ok(0x201, 0x2)); CHECK(!aw1_tlmm_post_ok(0x001, 0x2));
    CHECK(aw1_tlmm_store_ok(0)); CHECK(aw1_tlmm_store_ok(4)); CHECK(!aw1_tlmm_store_ok(8)); CHECK(!aw1_tlmm_store_ok(0x1000));
    // RSC: TCS 1 (stride 672 = 0x2a0: 0xfa0..0x123f) and TCS 1's own IRQ_CLEAR bit
    const uint32_t stride = 672, irq_clear = 0x08;
    CHECK(aw1_rsc_store_ok(0xd00 + 672, 0, stride, irq_clear)); CHECK(aw1_rsc_store_ok(0xd00 + 2 * 672 - 4, 0, stride, irq_clear));
    CHECK(!aw1_rsc_store_ok(0xd00 + 2 * 672, 0, stride, irq_clear));   // TCS 2 (touch's)
    CHECK(!aw1_rsc_store_ok(0xd00 + 672 - 4, 0, stride, irq_clear));   // TCS 0
    CHECK(!aw1_rsc_store_ok(0xd00 + 672 + 2, 0, stride, irq_clear));   // unaligned
    CHECK(!aw1_rsc_store_ok(0xd00, 2, stride, irq_clear));             // IRQ_ENABLE: never
    CHECK(aw1_rsc_store_ok(0xd00 + irq_clear, 2, stride, irq_clear));  // clear TCS 1's bit
    CHECK(!aw1_rsc_store_ok(0xd00 + irq_clear, 4, stride, irq_clear)); // not TCS 2's
    CHECK(!aw1_rsc_store_ok(0xd00 + irq_clear, 3, stride, irq_clear));
    CHECK(!aw1_rsc_store_ok(0xd00 + 672, 0, 0, irq_clear));
    // IPCC
    CHECK(aw1_ipcc_store_ok(0x0c)); CHECK(aw1_ipcc_store_ok(0x14)); CHECK(aw1_ipcc_store_ok(0x1c));
    CHECK(!aw1_ipcc_store_ok(0x18)); CHECK(!aw1_ipcc_store_ok(0x10)); CHECK(!aw1_ipcc_store_ok(0));
    CHECK(aw1_ring_ok(24, 0)); CHECK(aw1_ring_ok(24, 2)); CHECK(aw1_ring_ok(0, 0));
    CHECK(!aw1_ring_ok(24, 1)); CHECK(!aw1_ring_ok(3, 2)); CHECK(!aw1_ring_ok(3, 0)); CHECK(!aw1_ring_ok(0, 2)); CHECK(!aw1_ring_ok(25, 0));
    // a running WPSS is left alone
    CHECK(aw1_not_running(0, 0)); CHECK(aw1_not_running(0, 7)); CHECK(aw1_not_running(1, 0));
    CHECK(!aw1_not_running(1, 2)); CHECK(!aw1_not_running(1, 1)); CHECK(!aw1_not_running(1, 0x80000000u));
    // SHA compare
    uint8_t a[32], b[32]; memset(a, 0x5a, 32); memcpy(b, a, 32); CHECK(aw1_sha_eq(a, b));
    for (unsigned i = 0; i < 32; ++i) {b[i] ^= 1; CHECK(!aw1_sha_eq(a, b)); b[i] ^= 1;}
    // SCM: the table equals the encoders for init/setup/auth, holds no shutdown, PAS 6 only
    CHECK(aw1_scm_fn[AW1_SCM_INIT] == qcom_scm_fn(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_INIT_IMAGE));
    CHECK(aw1_scm_fn[AW1_SCM_SETUP] == qcom_scm_fn(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_MEM_SETUP));
    CHECK(aw1_scm_fn[AW1_SCM_AUTH] == qcom_scm_fn(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_AUTH_AND_RESET));
    CHECK(aw1_scm_arginfo[AW1_SCM_INIT] == qcom_scm_args(2, QCOM_SCM_VAL, QCOM_SCM_RW, 0));
    CHECK(aw1_scm_arginfo[AW1_SCM_SETUP] == qcom_scm_args(3, 0, 0, 0));
    CHECK(aw1_scm_arginfo[AW1_SCM_AUTH] == qcom_scm_args(1, 0, 0, 0));
    for (unsigned i = 0; i < AW1_SCM_COUNT; ++i) {
        CHECK(aw1_scm_fn[i] != qcom_scm_fn(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_SHUTDOWN));
        CHECK(aw1_scm_fn[i] != 0x42000206u);
    }
    CHECK(qcom_scm_fn(QCOM_SCM_SVC_PIL, QCOM_SCM_PAS_SHUTDOWN) == 0x42000206u);
    CHECK(aw1_scm_allowed(0, 6)); CHECK(aw1_scm_allowed(1, 6)); CHECK(aw1_scm_allowed(2, 6));
    CHECK(!aw1_scm_allowed(3, 6)); CHECK(!aw1_scm_allowed(6, 6)); CHECK(!aw1_scm_allowed(0, 13)); CHECK(!aw1_scm_allowed(2, 1)); CHECK(!aw1_scm_allowed(1, 0));
    CHECK(AW1_SCM_COUNT == 3);
    // addresses (PLAN-wifi.md 29.1)
    CHECK(AW1_TLMM_PIN44 == 0xf100000ull + 44 * 0x1000ull); CHECK(AW1_MUTEX == 0x1f40000ull + 3 * 0x1000ull); CHECK(AW1_TCS == 1);
    CHECK(AW1_PAS == 6); CHECK(AW1_LEVEL == 384); CHECK(AW1_READY_MS == 5000); CHECK(AW1_WATCH_S == 60);
}

// ---------------------------------------------------------------- firmware layout
static int64_t pin_size_of(const char *name) {for (unsigned i = 0; i < AWF_PIN_COUNT; ++i) if (!strcmp(awf_pins[i].name, name)) return awf_pins[i].size; return -1;}
static uint8_t *piece[16]; static uint32_t psize[16];
static int piece_read(void *c, unsigned p, uint64_t off, void *to, size_t len) {
    (void)c;
    if (p >= 16 || !piece[p] || off > psize[p] || len > psize[p] - off) return -1;
    memcpy(to, piece[p] + off, len); return 0;
}
static QcomMdtSplit split;
static int image_read(void *c, uint64_t off, void *to, size_t len) {return qcom_mdt_split_read(&split, piece_read, c, off, to, len);}
static void put32(uint8_t *p, uint32_t v) {p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);}
static void put16(uint8_t *p, uint16_t v) {p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);}
static void test_firmware(void) {
    // ELF32 + 13 program headers = 52 + 13 * 32 = 468 bytes = the pinned wpss.b00
    const unsigned n = 13;
    int64_t pins[16];
    char name[16];
    for (unsigned i = 0; i < n; ++i) {snprintf(name, sizeof name, "wpss.b%02u", i); pins[i] = pin_size_of(name);}
    CHECK(pins[0] == 468); CHECK(pins[11] == -1); CHECK(pins[1] > 0 && pins[12] > 0);
    CHECK(pin_size_of("wpss.mdt") > 468);
    uint64_t off = 0, paddr = 0x0;
    uint8_t *h = calloc(1, 468);
    memcpy(h, "\x7f" "ELF\x01\x01\x01", 7);
    put16(h + 16, 2); put16(h + 18, 164); put32(h + 28, 52); put16(h + 40, 52); put16(h + 42, 32); put16(h + 44, (uint16_t)n);
    for (unsigned i = 0; i < n; ++i) {
        uint8_t *p = h + 52 + 32 * i;
        const uint32_t fsz = i == 0 ? 468 : pins[i] < 0 ? 0 : (uint32_t)pins[i];
        const uint32_t type = i == 0 ? 0 : 1;   // PT_NULL for the headers, PT_LOAD otherwise
        uint32_t flags = i == 0 ? 7u << 24 : i == 1 ? QCOM_MDT_TYPE_HASH : (i == 2 ? QCOM_MDT_RELOCATABLE : 0) | 5u;
        if (i == 0) flags = 0x07000000u;
        put32(p, type); put32(p + 4, (uint32_t)off); put32(p + 8, (uint32_t)paddr); put32(p + 12, (uint32_t)paddr); put32(p + 16, fsz);
        put32(p + 20, i >= 2 ? fsz + 0x100 : fsz); put32(p + 24, flags); put32(p + 28, 0x1000);
        off += (fsz + 0xfffu) & ~0xfffu; if (!fsz) off += 0x1000;
        if (i >= 2) paddr += ((fsz + 0x100 + 0xfffu) & ~0xfffu);
        psize[i] = fsz; piece[i] = fsz ? malloc(fsz) : NULL;
        for (uint32_t k = 0; k < fsz; ++k) piece[i][k] = (uint8_t)(i * 31 + k);
    }
    memcpy(piece[0], h, 468);
    CHECK(qcom_mdt_split(&split, piece[0], 468) == QcomMdtOk); CHECK(split.count == n);
    uint64_t ps[16]; int64_t fs[16];
    for (unsigned i = 0; i < n; ++i) {ps[i] = split.piece[i].size; fs[i] = piece[i] ? (int64_t)psize[i] : -1;}
    CHECK(aw1_pieces_ok(ps, fs, pins, n) == 0);
    int64_t bad[16]; memcpy(bad, fs, sizeof bad); bad[6] -= 1; CHECK(aw1_pieces_ok(ps, bad, pins, n) == -7);     // a size mismatch
    uint64_t ps2[16]; memcpy(ps2, ps, sizeof ps2); ps2[6] += 1; CHECK(aw1_pieces_ok(ps2, fs, pins, n) == -7);       // header != file (= pin)
    memcpy(bad, fs, sizeof bad); bad[11] = 0; CHECK(aw1_pieces_ok(ps, bad, pins, n) == -12);                        // a file for an empty header
    memcpy(bad, fs, sizeof bad); bad[4] = -1; CHECK(aw1_pieces_ok(ps, bad, pins, n) == -5);                         // a missing file
    int64_t badpin[16]; memcpy(badpin, pins, sizeof badpin); badpin[9] = -1; CHECK(aw1_pieces_ok(ps, fs, badpin, n) == -10);  // unpinned
    CHECK(aw1_pieces_ok(ps, fs, pins, 0) == -1000);
    QcomMdtImage img;
    CHECK(qcom_mdt_parse(&img, split.size, image_read, NULL) == QcomMdtOk);
    CHECK(img.hash == 1); CHECK(img.relocatable == 1);
    const uint64_t meta = qcom_mdt_metadata_size(&img);
    CHECK(meta == 468 + (uint64_t)pins[1]);
    uint8_t *m = malloc(meta);
    CHECK(qcom_mdt_metadata(&img, image_read, NULL, m, meta) == QcomMdtOk);
    CHECK(!memcmp(m, piece[0], 468)); CHECK(!memcmp(m + 468, piece[1], psize[1]));
    const uint64_t span = qcom_mdt_span(&img);
    CHECK(span > 0 && span <= AW1_CARVEOUT_BYTES);
    // the load into a model carveout: every loadable segment at its place, its bytes, its zero tail
    uint8_t *carve = calloc(1, span + 0x1000);
    memset(carve, 0xee, span + 0x1000);
    uint64_t loaded = 0;
    for (unsigned i = 0; i < img.count; ++i) {
        const QcomMdtSegment *s = &img.segment[i];
        uint64_t at = 0;
        if (!s->load) continue;
        CHECK(qcom_mdt_place(&img, i, AW1_CARVEOUT, AW1_CARVEOUT_BYTES, &at) == QcomMdtOk);
        CHECK(at + s->memory_size <= span);
        if (s->file_size) CHECK(image_read(NULL, s->file_offset, carve + at, (size_t)s->file_size) == QcomMdtOk);
        memset(carve + at + s->file_size, 0, (size_t)(s->memory_size - s->file_size));
        if (s->file_size) CHECK(!memcmp(carve + at, piece[i], (size_t)s->file_size));
        loaded += s->memory_size;
    }
    CHECK(loaded > 6000000);
    free(carve); free(m); free(h);
    for (unsigned i = 0; i < n; ++i) free(piece[i]);
}

// ---------------------------------------------------------------- SMEM + SMP2P
static uint8_t smem_buf[0x8000] __attribute__((aligned(8)));
static void w32(uint32_t at, uint32_t v) {memcpy(smem_buf + at, &v, 4);}
static void test_smem_smp2p(void) {
    memset(smem_buf, 0, sizeof smem_buf);
    const uint32_t toc = sizeof smem_buf - 0x1000, part = 0x1000, psz = 0x4000;
    w32(toc, 0x434f5424u); w32(toc + 4, 1); w32(toc + 8, 1);
    w32(toc + 32, part); w32(toc + 36, psz); w32(toc + 44, 0u | (uint32_t)AW1_REMOTE_PID << 16); w32(toc + 48, 0);
    w32(part, 0x54525024u); w32(part + 4, 0u | (uint32_t)AW1_REMOTE_PID << 16); w32(part + 8, psz); w32(part + 12, 32); w32(part + 16, psz);
    QcomSmem s = {smem_buf, sizeof smem_buf};
    QcomSmemPartition p;
    CHECK(qcom_smem_partition(&s, QCOM_SMEM_HOST_APPS, AW1_REMOTE_PID, &p) == QcomSmemOk);
    QcomSmemPartition q;
    CHECK(qcom_smem_partition(&s, QCOM_SMEM_HOST_APPS, 2, &q) == QcomSmemNoPartition);
    uint32_t at = 0, size = 0;
    CHECK(qcom_smem_find(&s, &p, AW1_ITEM_OUT, &at, &size) == QcomSmemMissing);
    CHECK(qcom_smem_alloc(&s, &p, AW1_ITEM_OUT, QCOM_SMP2P_ITEM_BYTES) == QcomSmemOk);
    CHECK(qcom_smem_find(&s, &p, AW1_ITEM_OUT, &at, &size) == QcomSmemOk); CHECK(size == QCOM_SMP2P_ITEM_BYTES);
    CHECK(qcom_smem_alloc(&s, &p, AW1_ITEM_OUT, QCOM_SMP2P_ITEM_BYTES) == QcomSmemExists);   // reused, not doubled
    CHECK(qcom_smem_alloc(&s, &p, AW1_ITEM_GLINK_DESC, 32) == QcomSmemOk);
    CHECK(qcom_smem_alloc(&s, &p, AW1_ITEM_GLINK_TX, AW1_GLINK_FIFO) == QcomSmemNoSpace);    // full (the model partition is small)
    // the WPSS's inbound item, made by a second SMP2P instance (pid 13 -> 0)
    CHECK(qcom_smem_alloc(&s, &p, AW1_ITEM_IN, QCOM_SMP2P_ITEM_BYTES) == QcomSmemOk);
    uint32_t in_at = 0, in_size = 0; CHECK(qcom_smem_find(&s, &p, AW1_ITEM_IN, &in_at, &in_size) == QcomSmemOk);
    QcomSmp2p ours = {0}, wpss = {0};
    qcom_smp2p_init_out(&ours, (volatile uint32_t *)(smem_buf + at), 0, AW1_REMOTE_PID);
    CHECK(qcom_smp2p_add_entry(&ours, "master-kernel") == 0); CHECK(qcom_smp2p_add_entry(&ours, "wlan") == 1);
    CHECK(qcom_smp2p_add_entry(&ours, "wlan_soc_wake") == 2); CHECK(qcom_smp2p_add_entry(&ours, "wlan_ep_power_save") == 3);
    qcom_smp2p_init_out(&wpss, (volatile uint32_t *)(smem_buf + in_at), AW1_REMOTE_PID, 0);
    const int sk = qcom_smp2p_add_entry(&wpss, "slave-kernel");
    CHECK(sk == 0);
    ours.in = (volatile uint32_t *)(smem_buf + in_at); wpss.in = (volatile uint32_t *)(smem_buf + at);
    uint32_t value = 9, changed = 9;
    qcom_smp2p_service(&ours, "slave-kernel", &value, &changed); CHECK(value == 0);
    CHECK(qcom_smp2p_find_in(&wpss, "wlan_ep_power_save") == 3);
    qcom_smp2p_update(&wpss, sk, AW1_READY, AW1_READY);
    qcom_smp2p_service(&ours, "slave-kernel", &value, &changed); CHECK(value == AW1_READY); CHECK(changed & AW1_READY);
    qcom_smp2p_update(&wpss, sk, AW1_FATAL, AW1_FATAL);
    qcom_smp2p_service(&ours, "slave-kernel", &value, &changed); CHECK(value & AW1_FATAL); CHECK(changed == AW1_FATAL);
    // a corrupt list stops the walk (no write)
    w32(part + 32, 0x1234);
    CHECK(qcom_smem_alloc(&s, &p, 999, 8) == QcomSmemCorrupt);
}

// ---------------------------------------------------------------- QMP model AOP
static uint32_t aop[0x100];
static int aop_take, aop_ack, kicks;
static void aop_kick(void *c) {
    (void)c; ++kicks;
    if (!aop_ack) return;
    if (aop[9] == 0xffff) aop[10] = 0xffff;          // our link: acked
    if (aop[10] == 0xffff) aop[5] = 0xffff;           // its channel up
    if (aop[11] == 0xffff) aop[12] = 0xffff;          // our channel: acked
    if (aop_take && aop[0x40] != 0) aop[0x40] = 0;    // the message taken
}
static void test_qmp(void) {
    QcomQmp q;
    memset(aop, 0, sizeof aop); aop[0] = 0x4d41494cu; aop[1] = 1; aop[13] = 0x100; aop[14] = 0x100; aop_ack = 1; aop_take = 1; kicks = 0;
    qcom_qmp_init(&q, aop, sizeof aop, aop_kick, NULL);
    for (int i = 0; i < 8 && qcom_qmp_step(&q) != QcomQmpOpen; ++i) {}
    CHECK(q.state == QcomQmpOpen); CHECK(kicks >= 3);
    CHECK(qcom_qmp_send(&q, "{class: image, res: load_state, name: wpss, val: on}") == QcomQmpSending);
    CHECK(qcom_qmp_step(&q) == QcomQmpOpen);
    // the AOP does not take it: stays sending, the owner abandons (the mailbox is cleared)
    aop_take = 0;
    CHECK(qcom_qmp_send(&q, "{class: image, res: load_state, name: wpss, val: on}") == QcomQmpSending);
    for (int i = 0; i < 100; ++i) CHECK(qcom_qmp_step(&q) == QcomQmpSending);
    qcom_qmp_abandon(&q); CHECK(q.state == QcomQmpOpen); CHECK(aop[0x40] == 0);
    // no ack: the handshake never opens (the kernel then stops the step with -19)
    memset(aop, 0, sizeof aop); aop[0] = 0x4d41494cu; aop[1] = 1; aop[13] = 0x100; aop[14] = 0x100; aop_ack = 0;
    qcom_qmp_init(&q, aop, sizeof aop, aop_kick, NULL);
    for (int i = 0; i < 100; ++i) qcom_qmp_step(&q);
    CHECK(q.state == QcomQmpLinkWait);
    // a bad descriptor
    aop[0] = 0; qcom_qmp_init(&q, aop, sizeof aop, aop_kick, NULL); CHECK(qcom_qmp_step(&q) == QcomQmpBadDescriptor);
    // too long a message is refused
    memset(aop, 0, sizeof aop); aop[0] = 0x4d41494cu; aop[1] = 1; aop[13] = 0x100; aop[14] = 0x100; aop_ack = 1; aop_take = 1;
    qcom_qmp_init(&q, aop, sizeof aop, aop_kick, NULL);
    for (int i = 0; i < 8 && qcom_qmp_step(&q) != QcomQmpOpen; ++i) {}
    char lng[200]; memset(lng, 'x', sizeof lng - 1); lng[sizeof lng - 1] = 0; CHECK(qcom_qmp_send(&q, lng) == QcomQmpTooLong);
}

// ---------------------------------------------------------------- GLINK + QRTR loopback (the WPSS = a second instance)
static uint32_t desc[4];
static uint8_t fifo_a[0x4000], fifo_b[0x4000];
static QcomGlink ours_g, wpss_g;
static QcomGlinkChannel *ours_c, *wpss_c;
static QcomQrtr ours_q, wpss_q;
static uint8_t ours_store[0x4400 * 6], wpss_store[0x4400 * 6];
typedef struct {uint32_t len; uint8_t d[256];} Pkt;
static Pkt qa[16], qb[16]; static unsigned na, nb;
static int send_ours(void *c, const uint8_t *p, uint32_t l) {(void)c; if (na >= 16 || l > 256) return -1; qa[na].len = l; memcpy(qa[na].d, p, l); ++na; return 0;}
static int send_wpss(void *c, const uint8_t *p, uint32_t l) {(void)c; if (nb >= 16 || l > 256) return -1; qb[nb].len = l; memcpy(qb[nb].d, p, l); ++nb; return 0;}
static void st_ours(void *c, QcomGlinkChannel *ch, int up) {(void)c; (void)ch; if (up) qcom_qrtr_start(&ours_q);}
static void st_wpss(void *c, QcomGlinkChannel *ch, int up) {(void)c; (void)ch; if (up) qcom_qrtr_start(&wpss_q);}
static void rx_ours(void *c, QcomGlinkChannel *ch, const uint8_t *d, uint32_t l) {(void)c; (void)ch; qcom_qrtr_receive(&ours_q, d, l);}
static void rx_wpss(void *c, QcomGlinkChannel *ch, const uint8_t *d, uint32_t l) {(void)c; (void)ch; qcom_qrtr_receive(&wpss_q, d, l);}
static void nokick(void *c) {(void)c;}
static void pump(QcomGlink *g, QcomGlinkChannel *c, Pkt *q, unsigned *n) {
    unsigned k = 0;
    while (k < *n && c && c->up && qcom_glink_send(g, c, q[k].d, q[k].len) == QcomGlinkOk) ++k;
    memmove(q, q + k, (*n - k) * sizeof *q); *n -= k;
}
static void test_glink(void) {
    memset(desc, 0, sizeof desc);
    const QcomGlinkFifo tx = {&desc[1], &desc[0], fifo_a, sizeof fifo_a};
    const QcomGlinkFifo wtx = {&desc[3], &desc[2], fifo_b, sizeof fifo_b}, wrx = {&desc[1], &desc[0], fifo_a, sizeof fifo_a};
    qcom_glink_init(&ours_g, tx, (QcomGlinkFifo){&desc[3], &desc[2], NULL, 0}, nokick, NULL);
    qcom_glink_init(&wpss_g, wtx, wrx, nokick, NULL);
    static const QcomGlinkClient oc = {st_ours, rx_ours}, wc = {st_wpss, rx_wpss};
    qcom_qrtr_init(&ours_q, 1, send_ours, NULL);
    qcom_qrtr_init(&wpss_q, 7, send_wpss, NULL);
    CHECK(qcom_qrtr_add_service(&wpss_q, AW1_WLFW, 0x101, 1, NULL, NULL) == 0);
    CHECK(qcom_qrtr_add_service(&wpss_q, 0x42, 0x1, 2, NULL, NULL) == 0);
    ours_c = qcom_glink_channel(&ours_g, "IPCRTR", 0x4400, 6, ours_store, &oc, NULL, 0);
    wpss_c = qcom_glink_channel(&wpss_g, "IPCRTR", 0x4400, 6, wpss_store, &wc, NULL, 1);
    CHECK(ours_c && wpss_c);
    int rounds = 0;
    for (; rounds < 200 && qcom_qrtr_find_remote(&ours_q, AW1_WLFW) < 0; ++rounds) {
        if (rounds == 3) qcom_glink_set_rx(&ours_g, fifo_b, sizeof fifo_b);   // item 480 appears later (the kernel polls for it)
        qcom_glink_poll(&ours_g); pump(&ours_g, ours_c, qa, &na);
        qcom_glink_poll(&wpss_g); pump(&wpss_g, wpss_c, qb, &nb);
    }
    CHECK(ours_c->up); CHECK(ours_q.hello_received); CHECK(ours_q.remote_node == 7); CHECK(!ours_g.broken);
    const int at = qcom_qrtr_find_remote(&ours_q, AW1_WLFW);
    CHECK(at >= 0); if (at >= 0) CHECK(ours_q.remote[at].instance == 0x101);
    CHECK(ours_q.remote_count == 2); CHECK(rounds < 200);
    // a corrupt receive FIFO stops the link (the kernel reports broken and stops at the glink step)
    desc[3] = desc[2] + 8; memset(fifo_b + (desc[2] % sizeof fifo_b), 0xff, 8);
    qcom_glink_poll(&ours_g);
    CHECK(ours_g.broken);
}

int main(void) {
    test_engine();
    test_gates();
    test_firmware();
    test_smem_smp2p();
    test_qmp();
    test_glink();
    if (fails) {printf("check-wifi-w1: %d failures\n", fails); return 1;}
    printf("PASS check-wifi-w1: engine (17 steps x 3 fault codes: later steps never run, DSP STATE UNKNOWN from pas-init, crash read from pas-auth), "
           "gates (carveout, TLMM 44, RSC TCS 1, IPCC, running WPSS, SHA), SCM table (3 ids, no 0x42000206, PAS 6 only), firmware layout "
           "(13 pinned pieces, split, metadata, placement), SMEM/SMP2P, QMP model AOP, GLINK/QRTR loopback (WLFW 69)\n");
    return 0;
}
