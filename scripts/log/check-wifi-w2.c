// SPDX-License-Identifier: BSD-2-Clause-Patent
// W2 host test (PLAN-wifi.md 32.5, 33): the 27-step engine with a fault at every step; the TCS 1 command gate (ARC + VRM pairs, the CPR
// pair only once accepted); the rails against live.dtb's wcn6750 configs; S1J against a model SPMI arbiter (only after 3 acknowledged
// rails, APID 56 / owner 0 / 01058800, exact pre-state, 3 allowed tuples, read-back, stop on any error); the CPR window; the board file
// names; the QMI encodings byte for byte against ath11k's ei tables; and the whole WLFW handshake (steps 18-26 through the engine) against
// a model WLFW server on a second GLINK/QRTR instance: requests decoded and checked TLV by TLV, files reassembled and compared, fixtures
// for board ids 0x01/0x101/0xFF/0x55/absent, eeprom valid or not, CPR absent/low/high, result failures, a dropped response, a fatal, an
// ELF board file, and remote intents too small for a 6 KiB segment. Built with -fsanitize=address,undefined by build-gpu-w2.py, which
// also runs the mutants.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "QcomGlink.h"
#include "QcomQrtr.h"
#include "AmethystSpmiRead.h"
#include "AmethystWifiFat.h"
#include "AmethystWifiFwPins.h"
#include "AmethystWifiW2.h"

static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)
static char lastlog[65536];
static void logx(void *c, const char *fmt, ...) {
    (void)c; va_list ap; va_start(ap, fmt);
    size_t n = strlen(lastlog);
    if (n < sizeof lastlog - 1) vsnprintf(lastlog + n, sizeof lastlog - n, fmt, ap);
    va_end(ap);
}

// ---------------------------------------------------------------- engine
static int called[AW2_STEPS], fail_at = -1, fail_rc = -7, wlfw_ret = 0x301, crash_calls;
static void crash(void *c) {(void)c; ++crash_calls;}
#define STEP(n) static int s##n(void *c) {(void)c; ++called[n]; if (fail_at == n) return fail_rc; return n == 15 ? wlfw_ret : 0;}
STEP(0) STEP(1) STEP(2) STEP(3) STEP(4) STEP(5) STEP(6) STEP(7) STEP(8) STEP(9) STEP(10) STEP(11) STEP(12) STEP(13) STEP(14) STEP(15) STEP(16)
STEP(17) STEP(18) STEP(19) STEP(20) STEP(21) STEP(22) STEP(23) STEP(24) STEP(25) STEP(26)
static Aw2Io engine(void) {
    Aw2Io io = {0, {s0, s1, s2, s3, s4, s5, s6, s7, s8, s9, s10, s11, s12, s13, s14, s15, s16, s17, s18, s19, s20, s21, s22, s23, s24, s25, s26},
                crash, logx};
    memset(called, 0, sizeof called); crash_calls = 0; lastlog[0] = 0;
    return io;
}
static void test_engine(void) {
    Aw2Result r;
    fail_at = -1; Aw2Io io = engine();
    CHECK(aw2_run(&io, &r) == 1); CHECK(r.wlfw_instance == 0x301); CHECK(r.step_reached == 26); CHECK(!r.unknown);
    for (unsigned s = 0; s < AW2_STEPS; ++s) CHECK(called[s] == 1);
    CHECK(crash_calls == 0); CHECK(!strstr(lastlog, "UNKNOWN")); CHECK(!strstr(lastlog, "stop"));
    const int codes[3] = {-1, -60, -5};
    for (unsigned s = 0; s < AW2_STEPS; ++s)
        for (unsigned k = 0; k < 3; ++k) {
            fail_at = (int)s; fail_rc = codes[k]; io = engine();
            const int v = aw2_run(&io, &r);
            CHECK(v == -500 - (int)s); CHECK(r.step_reached == (int)s); CHECK(r.last_rc == codes[k]);
            for (unsigned t = 0; t <= s; ++t) CHECK(called[t] == 1);
            for (unsigned t = s + 1; t < AW2_STEPS; ++t) CHECK(called[t] == 0);
            CHECK(r.unknown == (s >= 9)); CHECK((strstr(lastlog, "DSP STATE UNKNOWN") != NULL) == (s >= 9));
            CHECK(crash_calls == (s >= 12 ? 1 : 0));
            char want[80]; snprintf(want, sizeof want, "w2 stop step=%u (%s) rc=%d", s, aw2_names[s], codes[k]);
            CHECK(strstr(lastlog, want) != NULL);
        }
    fail_at = -1; wlfw_ret = 0; io = engine(); CHECK(aw2_run(&io, &r) == 1); CHECK(r.wlfw_instance == 0); CHECK(called[16] == 1);
    wlfw_ret = -60; io = engine(); CHECK(aw2_run(&io, &r) == AW2_VERDICT(15)); CHECK(called[16] == 0);
    wlfw_ret = 0x301;
    CHECK(!strcmp(aw2_names[16], "vrm")); CHECK(!strcmp(aw2_names[17], "s1j")); CHECK(!strcmp(aw2_names[26], "fw-ready"));
    CHECK(!strcmp(aw2_names[15], "wlfw")); CHECK(!strcmp(aw2_names[9], "pas-init")); CHECK(AW2_FIRST_W2 == 16);
}

// ---------------------------------------------------------------- rails + the TCS 1 command gate (RSC layout v3: msgid 0x34, addr 0x38, data 0x3c, stride 24)
static void test_gate(void) {
    // live.dtb wcn6750 (2026-12-10 cross-check): vdd-cx-mx 968000-1040000, vdd-1.8-xo 1856000-2040000, vdd-1.3-rfa 1256000-1408000
    const uint32_t dt_min[3] = {968, 1856, 1256}, dt_max[3] = {1040, 2040, 1408};
    for (unsigned i = 0; i < 3; ++i) {CHECK(aw2_rail_mv[i] == dt_min[i]); CHECK(aw2_rail_max[i] == dt_max[i]);}
    CHECK(!strcmp(aw2_rail_name[0], "smpb3")); CHECK(!strcmp(aw2_rail_name[1], "smpb1")); CHECK(!strcmp(aw2_rail_name[2], "smpb2"));
    uint32_t a[3], v[3];
    aw2_rail_cmds(0x40200, 968, a, v);
    CHECK(a[0] == 0x40208 && v[0] == 7); CHECK(a[1] == 0x40200 && v[1] == 968); CHECK(a[2] == 0x40204 && v[2] == 1);
    Aw2CmdGate g; memset(&g, 0, sizeof g);
    CHECK(!aw2_gate_add(&g, 0x30000, 9)); CHECK(!aw2_gate_add(&g, 0x30010, 11));
    const uint32_t base[3] = {0x40200, 0x40000, 0x40100};
    for (unsigned i = 0; i < 3; ++i) {aw2_rail_cmds(base[i], aw2_rail_mv[i], a, v); for (unsigned k = 0; k < 3; ++k) CHECK(!aw2_gate_add(&g, a[k], v[k]));}
    CHECK(g.count == 11);
    const uint32_t M = 0x34, A = 0x38, D = 0x3c, S = 24;
    #define ST(rel, val) aw2_cmd_store_ok(&g, (rel), (val), M, A, D, S)
    CHECK(ST(0x24, 0) == -1); CHECK(ST(0x2c, 7) == -1); CHECK(ST(0x20, 7) == -1);   // control, enable, wait_for_cmpl: W1's rule
    CHECK(ST(0x40, 0) == -1);                                                     // a command's status register: not a command field
    CHECK(ST(M, AW2_MSGID_WRITE_RESPONSE) == 1); CHECK(ST(M, 8u | 1u << 16) == 0); CHECK(ST(M, 0) == 0);
    CHECK(ST(A, 0x40208) == 1); CHECK(ST(D, 7) == 1); CHECK(ST(D, 6) == 0); CHECK(ST(D, 968) == 0);
    CHECK(ST(A, 0x40200) == 1); CHECK(ST(D, 968) == 1); CHECK(ST(D, 969) == 0); CHECK(ST(D, 1000) == 0);
    CHECK(ST(A, 0x40204) == 1); CHECK(ST(D, 1) == 1); CHECK(ST(D, 0) == 0);              // no rail disable
    CHECK(ST(A, 0x40000) == 1); CHECK(ST(D, 1856) == 1); CHECK(ST(D, 1872) == 0);      // smpb1: 1856 only (owner 2026-12-10)
    CHECK(ST(A, 0x40100) == 1); CHECK(ST(D, 1256) == 1); CHECK(ST(D, 1257) == 0);
    CHECK(ST(A, 0x30000) == 1); CHECK(ST(D, 9) == 1); CHECK(ST(D, 0) == 0);             // ARC cx: its level index only (no un-vote)
    CHECK(ST(A, 0x40300) == 0); CHECK(ST(A, 0x40208 + 0x100) == 0);                    // unknown address
    // slots keep their own address; slot 1 starts with none
    CHECK(ST(A + S, 0x40108) == 1); CHECK(ST(D + S, 7) == 1); CHECK(ST(D, 9) == 1);
    CHECK(ST(M + 3 * S, AW2_MSGID_WRITE_RESPONSE) == 1); CHECK(ST(M + 4 * S, AW2_MSGID_WRITE_RESPONSE) == 0);   // slots 0-3 only
    CHECK(ST(A + 4 * S, 0x40200) == 0);
    Aw2CmdGate h; memset(&h, 0, sizeof h);
    CHECK(aw2_cmd_store_ok(&h, D, 0, M, A, D, S) == 0);                              // data with no address: refused
    // the CPR vote only after it is added
    CHECK(ST(A, 0x40200) == 1); CHECK(ST(D, 1000) == 0); CHECK(!aw2_gate_add(&g, 0x40200, 1000)); CHECK(ST(D, 1000) == 1);
    for (unsigned i = g.count; i < AW2_GATE_MAX; ++i) CHECK(!aw2_gate_add(&g, 0x50000 + i, 1));
    CHECK(aw2_gate_add(&g, 0x60000, 1) == -1);
    // the non-v3 layout (msgid 0x30, addr 0x34, data 0x38, stride 20)
    CHECK(aw2_cmd_store_ok(&g, 0x34, 0x40100, 0x30, 0x34, 0x38, 20) == 1); CHECK(aw2_cmd_store_ok(&g, 0x38, 1256, 0x30, 0x34, 0x38, 20) == 1);
    CHECK(aw2_cmd_store_ok(&g, 0x38, 1257, 0x30, 0x34, 0x38, 20) == 0);
    #undef ST
}

// ---------------------------------------------------------------- S1J against a model arbiter (apid 56)
static uint8_t pm[256];
static unsigned obs_cmds, chn_stores, chn_cmds, status_fail_at, ignore_reg, obs_last, drift_at;
static uint32_t chn_wdata, chn_status, chn_cmd_log[8];
static uint32_t obs_rd(void *c, unsigned off) {
    (void)c;
    if (off == 56 * 0x20 + 8) return 1;
    if (off == 56 * 0x20 + 0x18) return pm[obs_last];
    return 0;
}
static void obs_wr(void *c, unsigned off, uint32_t v) {(void)c; CHECK(off == 56 * 0x20); CHECK((v >> 27) == 1); obs_last = (v >> 4) & 0xff; ++obs_cmds;}
static uint32_t chn_rd(void *c, unsigned off) {(void)c; return off == 8 ? chn_status : 0;}
static void chn_wr(void *c, unsigned off, uint32_t v) {
    (void)c; ++chn_stores;
    if (off == 0x10) {chn_wdata = v; return;}
    CHECK(off == 0);
    if (chn_cmds < 8) chn_cmd_log[chn_cmds] = v;
    ++chn_cmds;
    const uint8_t reg = (uint8_t)((v >> 4) & 0xff);
    CHECK((v >> 27) == 0);   // EXT_WRITEL
    chn_status = (status_fail_at && chn_cmds == status_fail_at) ? 0x3u : 0x1u;
    if (chn_status == 1 && reg != ignore_reg) pm[reg] = (uint8_t)chn_wdata;
    if (drift_at && chn_cmds == drift_at) pm[0x42] = 0x05;   // a register not written changes (the set read must see it)
}
static void nodelay(void *c) {(void)c;}
static int s1j_read8(void *io, uint8_t reg, uint8_t *v) {
    Aw2S1jIo *x = (Aw2S1jIo *)io; uint32_t sts = 0;
    return amethyst_spmi_read8(x->obs, x->obs_read, x->obs_write, nodelay, AW2_S1J_APID, reg, v, &sts);
}
static Aw2S1jIo s1j_io(void) {
    memset(pm, 0, sizeof pm);
    pm[0x08] = 0x80; pm[0x40] = 0x01; pm[0x41] = 0x01; pm[0x42] = 0x04; pm[0x44] = 0x00; pm[0x46] = 0x80;   // W1b: 80 01 01 04 00 80
    obs_cmds = chn_stores = chn_cmds = status_fail_at = drift_at = 0; ignore_reg = 0x100; lastlog[0] = 0;
    Aw2S1jIo io = {0, obs_rd, obs_wr, 0, chn_rd, chn_wr, nodelay, logx, 0, 0, 0, 0, s1j_read8};
    return io;
}
static void test_s1j(void) {
    CHECK(AW2_S1J_CHANNEL_PA == 0xc538000ull);
    Aw2S1jIo io = s1j_io();
    CHECK(aw2_s1j_run(&io, 2, 56, 0, 0x01058800) == -11); CHECK(obs_cmds == 0 && chn_stores == 0);   // not all rails acknowledged
    io = s1j_io(); CHECK(aw2_s1j_run(&io, 0, 56, 0, 0x01058800) == -11); CHECK(chn_stores == 0);
    io = s1j_io(); CHECK(aw2_s1j_run(&io, 3, 307, 4, 0x00058800) == -1); CHECK(obs_cmds == 0 && chn_stores == 0);  // the other entry
    io = s1j_io(); CHECK(aw2_s1j_run(&io, 3, 56, 4, 0x01058800) == -1); CHECK(chn_stores == 0);
    io = s1j_io(); CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x00058800) == -1); CHECK(chn_stores == 0);
    io = s1j_io(); CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058900) == -1); CHECK(chn_stores == 0);
    io = s1j_io(); CHECK(aw2_s1j_run(&io, 3, 22, 0, 0x01058800) == -1); CHECK(chn_stores == 0);
    io = s1j_io(); pm[0x44] = 0x80; CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058800) == -2); CHECK(chn_stores == 0);   // already high: no write
    io = s1j_io(); pm[0x40] = 0x00; CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058800) == -2); CHECK(chn_stores == 0);
    io = s1j_io(); pm[0x08] = 0x00; CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058800) == -2); CHECK(chn_stores == 0);
    io = s1j_io(); pm[0x41] = 0x00; CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058800) == -2); CHECK(chn_stores == 0);
    io = s1j_io(); pm[0x42] = 0x05; CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058800) == -2); CHECK(chn_stores == 0);
    io = s1j_io(); pm[0x46] = 0x00; CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058800) == -2); CHECK(chn_stores == 0);
    // success: 3 writes, each WDATA0 then CMD, read back; set state 80 01 01 04 80 80
    io = s1j_io();
    CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058800) == 0);
    CHECK(chn_cmds == 3 && chn_stores == 6 && io.writes == 3 && io.refused == 0);
    CHECK(chn_cmd_log[0] == 0x400 && chn_cmd_log[1] == 0x440 && chn_cmd_log[2] == 0x460);
    CHECK(pm[0x44] == 0x80 && pm[0x40] == 0x01 && pm[0x46] == 0x80 && pm[0x41] == 0x01 && pm[0x42] == 0x04);
    CHECK(strstr(lastlog, "w2 s1j set 80 01 01 04 80 80 = expected (kept for the boot)") != NULL);
    CHECK(!strstr(lastlog, "revert"));
    // a status error on write 2 stops: write 3 never made, nothing reverted
    io = s1j_io(); status_fail_at = 2;
    CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058800) == -5); CHECK(chn_cmds == 2); CHECK(strstr(lastlog, "STATUS-ERROR") != NULL);
    // a register that does not take the value: MISMATCH, stop
    io = s1j_io(); ignore_reg = 0x44;
    CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058800) == -4); CHECK(chn_cmds == 2); CHECK(strstr(lastlog, "MISMATCH") != NULL);
    // every write reads back, but another register moved: the set read is not 80 01 01 04 80 80
    io = s1j_io(); drift_at = 3;
    CHECK(aw2_s1j_run(&io, 3, 56, 0, 0x01058800) == -4); CHECK(chn_cmds == 3); CHECK(strstr(lastlog, "w2 s1j set 80 01 01 05 80 80 MISMATCH") != NULL);
    // the allow-list and the cap
    io = s1j_io(); uint32_t st = 0;
    CHECK(aw2_s1j_write8(&io, 56, 0x44, 0x00, &st) == -16); CHECK(aw2_s1j_write8(&io, 56, 0x41, 0x01, &st) == -16);
    CHECK(aw2_s1j_write8(&io, 56, 0x42, 0x04, &st) == -16); CHECK(aw2_s1j_write8(&io, 22, 0x44, 0x80, &st) == -16);
    CHECK(aw2_s1j_write8(&io, 307, 0x44, 0x80, &st) == -16); CHECK(chn_stores == 0); CHECK(io.refused == 5);
    CHECK(aw2_s1j_write8(&io, 56, 0x40, 0x01, &st) == 0); CHECK(aw2_s1j_write8(&io, 56, 0x44, 0x80, &st) == 0);
    CHECK(aw2_s1j_write8(&io, 56, 0x46, 0x80, &st) == 0); CHECK(aw2_s1j_write8(&io, 56, 0x46, 0x80, &st) == -16); CHECK(chn_cmds == 3);
    CHECK(aw2_s1j_gate(56, 0, 0x01058800)); CHECK(!aw2_s1j_gate(56, 1, 0x01058800)); CHECK(!aw2_s1j_gate(-1, 0, 0x01058800));
}

// ---------------------------------------------------------------- CPR, board names, servicing rule, QRTR client packets
static void test_cpr_names(void) {
    uint32_t v = 1, p = 1;
    CHECK(aw2_cpr(0, 1000, &v, &p) == 1 && v == 0 && p == 0);
    CHECK(aw2_cpr(1, 0, &v, &p) == -34); CHECK(aw2_cpr(1, 849, &v, &p) == -34 && v == 0);
    CHECK(aw2_cpr(1, 850, &v, &p) == 0 && v == 968 && p == 950);
    CHECK(aw2_cpr(1, 949, &v, &p) == 0 && v == 968 && p == 950);
    CHECK(aw2_cpr(1, 968, &v, &p) == 0 && v == 968 && p == 968);
    CHECK(aw2_cpr(1, 1000, &v, &p) == 0 && v == 1000 && p == 1000);
    CHECK(aw2_cpr(1, 1040, &v, &p) == 0 && v == 1040 && p == 1040);
    CHECK(aw2_cpr(1, 1041, &v, &p) == -35 && v == 0); CHECK(aw2_cpr(1, 1050, &v, &p) == -35);
    CHECK(aw2_cpr(1, 1051, &v, &p) == -34); CHECK(aw2_cpr(1, 2000, &v, &p) == -34);
    char n[16];
    CHECK(!aw2_board_name(0x01, n) && !strcmp(n, "bdwlan.b01")); CHECK(!aw2_board_name(0x0a, n) && !strcmp(n, "bdwlan.b0a"));
    CHECK(!aw2_board_name(0x20, n) && !strcmp(n, "bdwlan.b20")); CHECK(!aw2_board_name(0x101, n) && !strcmp(n, "bdwlan.b101"));
    CHECK(!aw2_board_name(0x100, n) && !strcmp(n, "bdwlan.b100")); CHECK(!aw2_board_name(0, n) && !strcmp(n, "bdwlan.b00"));
    CHECK(aw2_board_name(0xff, n) == 1 && !strcmp(n, "bdwlan.elf")); CHECK(aw2_board_name(0x1000, n) == -1); CHECK(aw2_board_name(0xfe, n) == 0 && !strcmp(n, "bdwlan.bfe"));
    CHECK(aw2_service_fault(6, 1, 0) == 0); CHECK(aw2_service_fault(7, 1, 0) == -5); CHECK(aw2_service_fault(4, 1, 0) == -6);
    CHECK(aw2_service_fault(6, 1, 1) == -71); CHECK(aw2_service_fault(6, 0, 0) == -7); CHECK(aw2_service_fault(2, 1, 0) == 0);
    uint8_t pk[64], msg[5] = {1, 2, 3, 4, 5};
    CHECK(aw2_qrtr_data(pk, sizeof pk, 1, 13, 7, msg, 5) == 40);
    CHECK(aw2_le32(pk) == 1 && aw2_le32(pk + 4) == 1 && aw2_le32(pk + 8) == 1 && aw2_le32(pk + 12) == AW2_CLIENT_PORT && aw2_le32(pk + 16) == 0);
    CHECK(aw2_le32(pk + 20) == 5 && aw2_le32(pk + 24) == 13 && aw2_le32(pk + 28) == 7 && pk[37] == 0 && pk[36] == 5);
    CHECK(aw2_qrtr_data(pk, 39, 1, 13, 7, msg, 5) == 0); CHECK(aw2_qrtr_data(pk, sizeof pk, 1, 13, 7, msg, 0) == 0);
    Aw2Rx rx;
    CHECK(aw2_qrtr_for_port(pk, 40, &rx) == 0);   // dst port 7: not ours
    aw2_w32(pk + 28, AW2_CLIENT_PORT); aw2_w32(pk + 16, 1);
    CHECK(aw2_qrtr_for_port(pk, 40, &rx) == 1 && rx.size == 5 && rx.confirm == 1 && rx.from_node == 1 && rx.data == pk + 32);
    CHECK(aw2_qrtr_for_port(pk, 36, &rx) == -1); aw2_w32(pk + 4, 4); CHECK(aw2_qrtr_for_port(pk, 40, &rx) == 0);
    aw2_w32(pk + 4, 1); aw2_w32(pk, 2); CHECK(aw2_qrtr_for_port(pk, 40, &rx) == 0);
    uint8_t rs[52];
    CHECK(aw2_qrtr_resume(rs, 1, 13, 7) == 52);
    CHECK(aw2_le32(rs + 4) == 7 && aw2_le32(rs + 8) == 1 && aw2_le32(rs + 12) == AW2_CLIENT_PORT && aw2_le32(rs + 20) == 20);
    CHECK(aw2_le32(rs + 24) == 13 && aw2_le32(rs + 28) == 7 && aw2_le32(rs + 32) == 7 && aw2_le32(rs + 36) == 1 && aw2_le32(rs + 40) == AW2_CLIENT_PORT);
}

// ---------------------------------------------------------------- QMI encodings, byte for byte (ath11k qmi.c ei tables, qmi_encdec.c)
static uint8_t eb[AW2_MAX_MSG];
static int same(const uint8_t *a, uint32_t n, const uint8_t *b, uint32_t m) {return n == m && !memcmp(a, b, n);}
static void test_qmi_bytes(void) {
    Aw2Buf b = {eb, sizeof eb, 0, 0};
    static const uint8_t ind[] = {0, 1, 0, 0x20, 0, 19, 0, 0x10, 1, 0, 1, 0x15, 4, 0, 0x4c, 0x45, 0x4e, 0x4b, 0x18, 1, 0, 1, 0x1b, 1, 0, 1};
    uint32_t n = aw2_msg_ind_register(&b, 1); CHECK(same(eb, n, ind, sizeof ind)); CHECK(n - 7 <= 54);   // MAX_LEN 54
    static const uint8_t hc[] = {0, 2, 0, 0x34, 0, 23, 0, 0x10, 4, 0, 1, 0, 0, 0, 0x13, 1, 0, 0x10, 0x14, 1, 0, 1, 0x1a, 1, 0, 0, 0x1c, 1, 0, 0};
    n = aw2_msg_host_cap(&b, 2); CHECK(same(eb, n, hc, sizeof hc)); CHECK(n - 7 <= 261);
    static const uint8_t cap[] = {0, 3, 0, 0x24, 0, 0, 0}, di[] = {0, 4, 0, 0x4c, 0, 0, 0};
    n = aw2_msg_empty(&b, 3, AW2_QMI_CAP); CHECK(same(eb, n, cap, sizeof cap));
    n = aw2_msg_empty(&b, 4, AW2_QMI_DEVICE_INFO); CHECK(same(eb, n, di, sizeof di));
    static const uint8_t d5[5] = {0xd0, 0xd1, 0xd2, 0xd3, 0xd4};
    static const uint8_t bdf[] = {0, 5, 0, 0x25, 0, 43, 0, 0x01, 1, 0, 1, 0x10, 4, 0, 1, 0, 0, 0, 0x11, 4, 0, 5, 0, 0, 0, 0x12, 4, 0, 0, 0, 0, 0,
                                  0x13, 7, 0, 5, 0, 0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0x14, 1, 0, 1, 0x15, 1, 0, 0};
    n = aw2_msg_bdf(&b, 5, 1, 5, 0, d5, 5, 1, AW2_BDF_BIN); CHECK(same(eb, n, bdf, sizeof bdf));
    static const uint8_t ee[] = {0, 6, 0, 0x25, 0, 33, 0, 0x01, 1, 0, 1, 0x10, 4, 0, 0x01, 0x01, 0, 0, 0x11, 4, 0, 64, 0, 0, 0, 0x12, 4, 0, 0, 0, 0, 0,
                                 0x14, 1, 0, 1, 0x15, 1, 0, 3};
    n = aw2_msg_bdf(&b, 6, 0x101, 64, 0, NULL, 64, 1, AW2_FILE_EEPROM); CHECK(same(eb, n, ee, sizeof ee));
    static uint8_t big[AW2_SEGMENT + 1];
    n = aw2_msg_bdf(&b, 7, 1, 58180, 3, big, AW2_SEGMENT, 0, AW2_BDF_BIN); CHECK(n == 7 + 6182);   // QMI_WLANFW_BDF_DOWNLOAD_REQ_MSG_V01_MAX_LEN
    CHECK(eb[7 + 4 + 7 + 7 + 7 + 1] == (uint8_t)(2 + AW2_SEGMENT) && eb[7 + 4 + 7 + 7 + 7 + 3] == (uint8_t)AW2_SEGMENT);
    CHECK(aw2_msg_bdf(&b, 7, 1, 58180, 3, big, AW2_SEGMENT + 1, 0, AW2_BDF_BIN) == 0);
    uint8_t small[20]; Aw2Buf s = {small, sizeof small, 0, 0};
    CHECK(aw2_msg_ind_register(&s, 1) == 0); CHECK(aw2_msg_host_cap(&s, 1) == 0);
    // decoding: result TLV, truncated TLVs
    static const uint8_t ok[] = {2, 9, 0, 0x34, 0, 7, 0, 2, 4, 0, 0, 0, 0, 0};
    static const uint8_t bad[] = {2, 9, 0, 0x34, 0, 7, 0, 2, 4, 0, 1, 0, 0x2a, 0};
    static const uint8_t trunc[] = {2, 9, 0, 0x34, 0, 7, 0, 2, 5, 0, 0, 0, 0, 0};
    Aw2Msg m; uint32_t r = 0, e = 0;
    CHECK(!aw2_parse(ok, sizeof ok, &m) && m.type == 2 && m.txn == 9 && m.msg == 0x34 && aw2_result(&m, &r, &e) == 0);
    CHECK(!aw2_parse(bad, sizeof bad, &m) && aw2_result(&m, &r, &e) == 1 && r == 1 && e == 0x2a);
    CHECK(!aw2_parse(trunc, sizeof trunc, &m) && aw2_result(&m, &r, &e) == -1);
    CHECK(aw2_parse(ok, 6, &m) == -1); CHECK(aw2_parse(ok, 13, &m) == -1);
}

// ---------------------------------------------------------------- the handshake against a model WLFW server (GLINK/QRTR loopback)
static uint32_t desc[4];
static uint8_t fifo_a[0x4000], fifo_b[0x4000];
static QcomGlink ours_g, wpss_g;
static QcomGlinkChannel *ours_c, *wpss_c;
static QcomQrtr ours_q, wpss_q;
static uint8_t ours_store[0x4400 * 6], wpss_store[0x2000 * 8];
typedef struct {uint32_t len; uint8_t d[512];} Pkt;
static Pkt qa[32], qb[32]; static unsigned na, nb;
static int send_ours(void *c, const uint8_t *p, uint32_t l) {(void)c; if (na >= 32 || l > 512) return -1; qa[na].len = l; memcpy(qa[na].d, p, l); ++na; return 0;}
static int send_wpss(void *c, const uint8_t *p, uint32_t l) {(void)c; if (nb >= 32 || l > 512) return -1; qb[nb].len = l; memcpy(qb[nb].d, p, l); ++nb; return 0;}
static void st_ours(void *c, QcomGlinkChannel *ch, int up) {(void)c; (void)ch; if (up) qcom_qrtr_start(&ours_q);}
static void st_wpss(void *c, QcomGlinkChannel *ch, int up) {(void)c; (void)ch; if (up) qcom_qrtr_start(&wpss_q);}
static void nokick(void *c) {(void)c;}

// our client (mirrors AmethystWifiW1.cpp's transport: one packet slot, our port taken before the router library)
static uint8_t cl_pkt[AW2_QRTR_HEADER + AW2_MAX_MSG]; static uint32_t cl_len, cl_dropped;
static uint32_t wl_node, wl_port, want_txn; static uint16_t want_msg;
static int waiting, ready, fw_ready_seen, stale_resp; static uint32_t resp_len; static uint8_t resp[AW2_MAX_MSG];
static void rx_ours(void *c, QcomGlinkChannel *ch, const uint8_t *d, uint32_t l) {
    (void)c; (void)ch;
    Aw2Rx rx;
    const int mine = aw2_qrtr_for_port(d, l, &rx);
    if (!mine) {qcom_qrtr_receive(&ours_q, d, l); return;}
    if (mine < 0) return;
    Aw2Msg m;
    if (rx.from_node != wl_node || rx.from_port != wl_port || aw2_parse(rx.data, rx.size, &m)) return;
    if (m.type == 2 && waiting && m.msg == want_msg && m.txn == want_txn) {memcpy(resp, rx.data, rx.size); resp_len = rx.size; ready = 1; waiting = 0;}
    else if (m.type == 2) ++stale_resp;
    else if (m.type == 4 && (m.msg == AW2_QMI_FW_READY_IND || m.msg == AW2_QMI_FW_INIT_DONE_IND || m.msg == AW2_QMI_COLD_BOOT_CAL_DONE_IND) && !fw_ready_seen)
        fw_ready_seen = m.msg;   // the first ready-like indication (the step must reject 0x3E)
}
static void pump(QcomGlink *g, QcomGlinkChannel *c, Pkt *q, unsigned *n) {
    unsigned k = 0;
    while (k < *n && c && c->up && qcom_glink_send(g, c, q[k].d, q[k].len) == QcomGlinkOk) ++k;
    memmove(q, q + k, (*n - k) * sizeof *q); *n -= k;
}
static int fatal_now;
static void round_trip(void) {
    qcom_glink_poll(&ours_g); pump(&ours_g, ours_c, qa, &na);
    if (!na && cl_len && ours_c->up && qcom_glink_send(&ours_g, ours_c, cl_pkt, cl_len) == QcomGlinkOk) cl_len = 0;
    qcom_glink_poll(&wpss_g); pump(&wpss_g, wpss_c, qb, &nb);
}
static int t_send(void *c, const uint8_t *msg, uint32_t len) {
    (void)c;
    if (cl_len) return -16;
    cl_len = aw2_qrtr_data(cl_pkt, sizeof cl_pkt, 1, wl_node, wl_port, msg, len);
    return cl_len ? 0 : -22;
}
static int t_wait(void *c, uint16_t msg, uint16_t txn, uint32_t ms, uint8_t *buf, uint32_t cap) {
    (void)c; (void)ms;
    want_msg = msg; want_txn = txn; ready = 0; waiting = 1;
    for (int i = 0; i < 400 && !ready && !fatal_now; ++i) round_trip();
    waiting = 0;
    if (!ready) {if (cl_len) {cl_len = 0; ++cl_dropped;} return fatal_now ? -5 : -60;}
    if (resp_len > cap) return -74;
    memcpy(buf, resp, resp_len);
    return (int)resp_len;
}
static int t_wait_ind(void *c, uint32_t ms, uint16_t *which, int32_t *after) {
    (void)c; (void)ms;
    for (int i = 0; i < 400 && !fw_ready_seen && !fatal_now; ++i) round_trip();
    if (!fw_ready_seen) return fatal_now ? -5 : -60;
    *which = (uint16_t)fw_ready_seen; *after = 7;
    return 0;
}
static unsigned cx_votes, pdcs; static uint32_t cx_mv, pdc_mv;
static int t_cx(void *c, uint32_t mv) {(void)c; ++cx_votes; cx_mv = mv; return 0;}
static int t_pdc(void *c, uint32_t mv) {(void)c; ++pdcs; pdc_mv = mv; return 0;}
// the board files: every pinned bdwlan.b* and regdb.bin, synthetic contents of the pinned sizes
typedef struct {char name[16]; uint8_t *data; uint32_t size;} File;
static File files[40]; static unsigned nfiles; static int elf_board; static uint32_t srv_bdf_size;   // the selected board file's size
static int t_file(void *c, const char *name, const uint8_t **data, uint32_t *size) {
    (void)c;
    for (unsigned i = 0; i < nfiles; ++i) if (!strcmp(files[i].name, name)) {*data = files[i].data; *size = files[i].size; return 0;}
    return -1;
}
static uint8_t q_tx[AW2_MAX_MSG], q_rx[AW2_MAX_MSG];

// the model WLFW server: fixtures, and what it saw
typedef struct {
    int board_valid; uint32_t board; int volt_valid; uint32_t volt; int eeprom_valid; uint32_t eeprom;
    uint16_t fail_msg; int fail_regdb; uint16_t drop_msg; uint16_t fatal_msg; uint32_t bar_size; int no_ready; uint16_t ready_id;
} Fixture;
static Fixture fx;
static unsigned seen_ind, seen_hc, seen_cap, seen_di, req_bad, order_bad, last_step;
static uint8_t got_regdb[65536], got_bdf[65536]; static uint32_t regdb_at, bdf_at, regdb_segs, bdf_segs, caldata_reqs, next_seg[5];
static uint32_t srv_txn_last;
static void srv_reply(uint32_t node, uint32_t port, const uint8_t *m, uint32_t n) {CHECK(qcom_qrtr_send_data(&wpss_q, 1, node, port, m, n) == 0);}
static uint32_t put_tlv(uint8_t *p, uint32_t at, uint8_t t, const void *v, uint32_t n) {
    p[at] = t; p[at + 1] = (uint8_t)n; p[at + 2] = (uint8_t)(n >> 8); memcpy(p + at + 3, v, n); return at + 3 + n;
}
static uint32_t le(uint8_t *p, uint32_t v) {p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); return 4;}
static uint32_t tlv_u32(const QcomQmiMessage *m, uint8_t t, int *have) {
    uint32_t n = 0; const uint8_t *v = qcom_qmi_tlv(m, t, &n);
    *have = v && n == 4;
    return *have ? (uint32_t)v[0] | (uint32_t)v[1] << 8 | (uint32_t)v[2] << 16 | (uint32_t)v[3] << 24 : 0;
}
static int tlv_u8(const QcomQmiMessage *m, uint8_t t) {uint32_t n = 0; const uint8_t *v = qcom_qmi_tlv(m, t, &n); return v && n == 1 ? v[0] : -1;}
static int tlv_absent(const QcomQmiMessage *m, uint8_t t) {uint32_t n = 0; return qcom_qmi_tlv(m, t, &n) == NULL;}
static void send_ind(uint32_t node, uint32_t port, uint16_t id) {uint8_t m[7] = {4, 0, 0, (uint8_t)id, (uint8_t)(id >> 8), 0, 0}; srv_reply(node, port, m, 7);}
static void srv_rx(void *c, QcomQrtr *q, uint32_t port, uint32_t node, uint32_t from_port, const uint8_t *d, uint32_t len) {
    (void)c; (void)q; (void)port;
    QcomQmiMessage m;
    if (qcom_qmi_parse(d, len, &m) || m.type != QCOM_QMI_REQUEST) {++req_bad; return;}
    CHECK(node == 1 && from_port == AW2_CLIENT_PORT);
    CHECK(m.transaction == (uint16_t)(srv_txn_last + 1)); srv_txn_last = m.transaction;   // transactions 1, 2, 3, ...
    if (fx.fatal_msg == m.message) {fatal_now = 1; return;}
    if (fx.drop_msg == m.message) return;
    uint8_t r[400]; uint32_t at = 7;
    uint8_t result[4] = {0, 0, 0, 0};
    const int fail = fx.fail_msg == m.message;
    int have = 0;
    switch (m.message) {
    case AW2_QMI_IND_REGISTER:
        ++seen_ind; if (last_step != 0) ++order_bad; last_step = 1;
        if (tlv_u8(&m, 0x10) != 1 || tlv_u32(&m, 0x15, &have) != AW2_QMI_CLIENT_ID || !have || tlv_u8(&m, 0x18) != 1 || tlv_u8(&m, 0x1b) != 1 ||
            !tlv_absent(&m, 0x16) || !tlv_absent(&m, 0x17) || !tlv_absent(&m, 0x14) || m.length != 19) ++req_bad;
        break;
    case AW2_QMI_HOST_CAP:
        ++seen_hc; if (last_step != 1) ++order_bad; last_step = 2;
        if (tlv_u32(&m, 0x10, &have) != 1 || !have || tlv_u8(&m, 0x13) != 0x10 || tlv_u8(&m, 0x14) != 1 || tlv_u8(&m, 0x1a) != 0 ||
            tlv_u8(&m, 0x1c) != 0 || !tlv_absent(&m, 0x16) || !tlv_absent(&m, 0x17) || !tlv_absent(&m, 0x11)) ++req_bad;
        break;
    case AW2_QMI_CAP:
        ++seen_cap; if (last_step != 2 || m.length) ++order_bad; last_step = 3;
        break;
    case AW2_QMI_DEVICE_INFO:
        ++seen_di; if (last_step != 3 || m.length) ++order_bad; last_step = 4;
        break;
    case AW2_QMI_BDF_DOWNLOAD: {
        uint32_t n = 0; const uint8_t *data = qcom_qmi_tlv(&m, 0x13, &n);
        const int type = tlv_u8(&m, 0x15), end = tlv_u8(&m, 0x14);
        const uint32_t file_id = tlv_u32(&m, 0x10, &have), total = tlv_u32(&m, 0x11, &have), seg = tlv_u32(&m, 0x12, &have);
        if (tlv_u8(&m, 0x01) != 1 || file_id != fx.board || type < 0 || type > 4 || end < 0) {++req_bad; break;}
        if (type == AW2_FILE_EEPROM) {
            ++caldata_reqs;
            if (data || total != 64 || seg != 0 || end != 1 || last_step != 5) ++req_bad;
            last_step = 6;
            break;
        }
        if (!data || n < 2) {++req_bad; break;}
        const uint32_t dl = (uint32_t)data[0] | (uint32_t)data[1] << 8;
        if (dl + 2 != n || dl > AW2_SEGMENT || seg != next_seg[type]) {++req_bad; break;}
        next_seg[type]++;
        if (type == AW2_BDF_REGDB) {
            if (regdb_at + dl > sizeof got_regdb || last_step != 4) {++req_bad; break;}
            if (total != 24278u - regdb_at) ++req_bad;
            memcpy(got_regdb + regdb_at, data + 2, dl); regdb_at += dl; ++regdb_segs;
            if (end != (regdb_at == 24278u)) ++req_bad;
            if (fx.fail_regdb) {result[0] = 1; result[2] = 0x2a;}
            if (end) last_step = 4;   // regdb then the board file
        } else {
            if (bdf_at + dl > sizeof got_bdf || (last_step != 4 && last_step != 5)) {++req_bad; break;}
            last_step = 5;
            memcpy(got_bdf + bdf_at, data + 2, dl); bdf_at += dl; ++bdf_segs;
            if (total + bdf_at - dl != srv_bdf_size) ++req_bad;
            if (end != (bdf_at == srv_bdf_size)) ++req_bad;
        }
        break;
    }
    default:
        ++req_bad;
        return;
    }
    if (fail) {result[0] = 1; result[2] = 0x1f;}
    r[0] = 2; r[1] = (uint8_t)m.transaction; r[2] = (uint8_t)(m.transaction >> 8); r[3] = (uint8_t)m.message; r[4] = (uint8_t)(m.message >> 8);
    at = put_tlv(r, 7, 0x02, result, 4);
    if (m.message == AW2_QMI_CAP && !fail) {
        uint8_t v[64]; uint32_t k;
        k = le(v, 0x6750); k += le(v + k, 0x4002); at = put_tlv(r, at, 0x10, v, k);
        if (fx.board_valid) {le(v, fx.board); at = put_tlv(r, at, 0x11, v, 4);}
        le(v, 0x40170200); at = put_tlv(r, at, 0x12, v, 4);
        k = le(v, 0x11223344); v[k++] = 10; memcpy(v + k, "2026-12-01", 10); k += 10; at = put_tlv(r, at, 0x13, v, k);
        at = put_tlv(r, at, 0x14, "WLAN.MSL.3.0.1-test", 19);
        if (fx.volt_valid) {le(v, fx.volt); at = put_tlv(r, at, 0x16, v, 4);}
        if (fx.eeprom_valid) {le(v, fx.eeprom); at = put_tlv(r, at, 0x19, v, 4);}
    }
    if (m.message == AW2_QMI_DEVICE_INFO && !fail) {
        uint8_t v[8]; le(v, 0x17a10000); le(v + 4, 0); at = put_tlv(r, at, 0x10, v, 8);
        le(v, fx.bar_size); at = put_tlv(r, at, 0x11, v, 4);
    }
    r[5] = (uint8_t)(at - 7); r[6] = (uint8_t)((at - 7) >> 8);
    srv_reply(node, from_port, r, at);
    // FW_READY after the board data (+ EEPROM caldata for a BIN board file)
    if (m.message == AW2_QMI_BDF_DOWNLOAD && !fail && !fx.no_ready && ((last_step == 6) || (last_step == 5 && bdf_at == srv_bdf_size && (elf_board || !fx.eeprom_valid || !fx.eeprom)))) send_ind(node, from_port, fx.ready_id);
}

static void wpss_rx_glink(void *c, QcomGlinkChannel *ch, const uint8_t *d, uint32_t l) {(void)c; (void)ch; qcom_qrtr_receive(&wpss_q, d, l);}
static void link_up(uint32_t server_intent, uint32_t server_count) {
    memset(desc, 0, sizeof desc); memset(fifo_a, 0, sizeof fifo_a); memset(fifo_b, 0, sizeof fifo_b);
    na = nb = 0; cl_len = 0; cl_dropped = 0; ready = waiting = fw_ready_seen = 0; stale_resp = 0; fatal_now = 0;
    const QcomGlinkFifo tx = {&desc[1], &desc[0], fifo_a, sizeof fifo_a};
    const QcomGlinkFifo wtx = {&desc[3], &desc[2], fifo_b, sizeof fifo_b}, wrx = {&desc[1], &desc[0], fifo_a, sizeof fifo_a};
    qcom_glink_init(&ours_g, tx, (QcomGlinkFifo){&desc[3], &desc[2], NULL, 0}, nokick, NULL);
    qcom_glink_init(&wpss_g, wtx, wrx, nokick, NULL);
    static const QcomGlinkClient oc = {st_ours, rx_ours}, wc = {st_wpss, wpss_rx_glink};
    qcom_qrtr_init(&ours_q, 1, send_ours, NULL);
    qcom_qrtr_init(&wpss_q, 13, send_wpss, NULL);
    CHECK(qcom_qrtr_add_service(&wpss_q, 66, 0x6f01, 9, NULL, NULL) == 0);
    CHECK(qcom_qrtr_add_service(&wpss_q, 69, 0x301, 1, srv_rx, NULL) == 0);
    ours_c = qcom_glink_channel(&ours_g, "IPCRTR", 0x4400, 6, ours_store, &oc, NULL, 0);
    wpss_c = qcom_glink_channel(&wpss_g, "IPCRTR", server_intent, server_count, wpss_store, &wc, NULL, 1);
    CHECK(ours_c && wpss_c);
    for (int rounds = 0; rounds < 200 && qcom_qrtr_find_remote(&ours_q, 69) < 0; ++rounds) {
        if (rounds == 3) qcom_glink_set_rx(&ours_g, fifo_b, sizeof fifo_b);
        round_trip();
    }
    const int at = qcom_qrtr_find_remote(&ours_q, 69);
    CHECK(at >= 0);
    if (at >= 0) {wl_node = ours_q.remote[at].node; wl_port = ours_q.remote[at].port;}
    CHECK(wl_node == 13 && wl_port == 1);
}
static Aw2State st;
static Aw2Qmi Q = {0, t_send, t_wait, t_wait_ind, t_cx, t_pdc, t_file, logx, q_tx, q_rx};
static int k_ind(void *c) {(void)c; return aw2_step_ind_register(&Q, &st);}
static int k_hc(void *c) {(void)c; return aw2_step_host_cap(&Q, &st);}
static int k_cap(void *c) {(void)c; return aw2_step_cap(&Q, &st);}
static int k_di(void *c) {(void)c; return aw2_step_device_info(&Q, &st);}
static int k_cpr(void *c) {(void)c; return aw2_step_cpr(&Q, &st);}
static int k_regdb(void *c) {(void)c; return aw2_step_regdb(&Q, &st);}
static int k_bdf(void *c) {(void)c; return aw2_step_bdf(&Q, &st);}
static int k_cal(void *c) {(void)c; return aw2_step_caldata(&Q, &st);}
static int k_ready(void *c) {(void)c; return aw2_step_fw_ready(&Q, &st);}
static int k_ok(void *c) {(void)c; return 0;}
static int k_wlfw(void *c) {(void)c; return 0x301;}
static Fixture base_fx(void) {Fixture f = {1, 0x01, 1, 1000, 1, 5000, 0, 0, 0, 0, AW2_BAR_SIZE, 0, AW2_QMI_FW_READY_IND}; return f;}
// Runs the engine with steps 0..17 passing and 18..26 the real QMI steps over the loopback; returns the verdict.
static int handshake(Fixture f, uint32_t server_intent, Aw2Result *r) {
    fx = f;
    seen_ind = seen_hc = seen_cap = seen_di = req_bad = order_bad = last_step = 0;
    regdb_at = bdf_at = regdb_segs = bdf_segs = caldata_reqs = 0; memset(next_seg, 0, sizeof next_seg); srv_txn_last = 0;
    cx_votes = pdcs = 0; cx_mv = pdc_mv = 0; lastlog[0] = 0;
    memset(&st, 0, sizeof st); st.txn = 1; st.board_id = 0xff;
    {char nm[16] = ""; srv_bdf_size = 0; if (aw2_board_name(f.board, nm) >= 0) for (unsigned i = 0; i < nfiles; ++i) if (!strcmp(files[i].name, nm)) srv_bdf_size = files[i].size;}
    elf_board = elf_board || f.board == 0xff;
    link_up(server_intent, server_intent == 0x2000 ? 8 : 6);
    Aw2Io io = {0, {k_ok, k_ok, k_ok, k_ok, k_ok, k_ok, k_ok, k_ok, k_ok, k_ok, k_ok, k_ok, k_ok, k_ok, k_ok, k_wlfw, k_ok, k_ok, k_ind, k_hc, k_cap, k_di,
                    k_cpr, k_regdb, k_bdf, k_cal, k_ready}, crash, logx};
    crash_calls = 0;
    return aw2_run(&io, r);
}
static const File *file_named(const char *n) {for (unsigned i = 0; i < nfiles; ++i) if (!strcmp(files[i].name, n)) return &files[i]; return NULL;}
static void test_handshake(void) {
    // files from the pins header (W2-3): every bdwlan.b* and regdb.bin
    nfiles = 0;
    for (unsigned i = 0; i < AWF_PIN_COUNT; ++i) {
        const char *n = awf_pins[i].name;
        if (strncmp(n, "bdwlan.b", 8) && strcmp(n, "regdb.bin") && strcmp(n, "bdwlan.elf")) continue;
        File *f = &files[nfiles++];
        snprintf(f->name, sizeof f->name, "%s", n); f->size = (uint32_t)awf_pins[i].size; f->data = malloc(f->size);
        for (uint32_t k = 0; k < f->size; ++k) f->data[k] = (uint8_t)(k * 7u + i * 13u + 1u);
        f->data[0] = 0x42;   // not "\x7fELF": a BIN board file, as the pinned .bNN set
        if (!strcmp(n, "bdwlan.elf")) memcpy(f->data, "\x7f" "ELF", 4);
    }
    CHECK(nfiles == 28 && file_named("bdwlan.elf") && file_named("bdwlan.elf")->size == 59932); CHECK(file_named("bdwlan.b01") && file_named("bdwlan.b101") && file_named("regdb.bin") && file_named("bdwlan.bin"));
    CHECK(file_named("regdb.bin")->size == 24278 && file_named("bdwlan.b01")->size == 58180);
    Aw2Result r;
    // A: board 0x01, eeprom valid, CPR 1000: the whole handshake
    Fixture f = base_fx();
    CHECK(handshake(f, 0x2000, &r) == 1);
    CHECK(seen_ind == 1 && seen_hc == 1 && seen_cap == 1 && seen_di == 1 && req_bad == 0 && order_bad == 0);
    CHECK(regdb_segs == 4 && regdb_at == 24278 && !memcmp(got_regdb, file_named("regdb.bin")->data, 24278));
    CHECK(bdf_segs == 10 && bdf_at == 58180 && !memcmp(got_bdf, file_named("bdwlan.b01")->data, 58180));
    CHECK(caldata_reqs == 1 && fw_ready_seen == AW2_QMI_FW_READY_IND); CHECK(cx_votes == 1 && cx_mv == 1000 && pdcs == 1 && pdc_mv == 1000);
    CHECK(st.board_id == 1 && !strcmp(st.board, "bdwlan.b01") && st.chip_id == 0x6750 && st.soc_id == 0x40170200 && st.fw_version == 0x11223344);
    CHECK(!strcmp(st.timestamp, "2026-12-01") && !strcmp(st.build_id, "WLAN.MSL.3.0.1-test") && st.bar_addr == 0x17a10000 && st.bar_size == AW2_BAR_SIZE);
    CHECK(st.eeprom_valid && st.eeprom_timeout == 5000 && st.bdf_type == AW2_BDF_BIN && st.bdf_segments == 10 && st.regdb_segments == 4);
    CHECK(strstr(lastlog, "w2 fw-ready rc=0 (FW_READY 0x21, 7 ms after the board data)") != NULL && st.ready_ind == 0x21); CHECK(cl_dropped == 0 && stale_resp == 0);
    // B: board 0x101 (three hex digits)
    f = base_fx(); f.board = 0x101;
    CHECK(handshake(f, 0x2000, &r) == 1); CHECK(!strcmp(st.board, "bdwlan.b101")); CHECK(!memcmp(got_bdf, file_named("bdwlan.b101")->data, 58180));
    // C: board 0xFF reported (W2b): bdwlan.elf, type ELF, 10 segments, no caldata (icnss2), FW_READY
    f = base_fx(); f.board = 0xff;
    CHECK(handshake(f, 0x2000, &r) == 1); CHECK(!strcmp(st.board, "bdwlan.elf") && st.bdf_type == AW2_BDF_ELF && bdf_segs == 10 && bdf_at == 59932);
    CHECK(!memcmp(got_bdf, file_named("bdwlan.elf")->data, 59932) && caldata_reqs == 0 && fw_ready_seen && req_bad == 0);
    CHECK(strstr(lastlog, "w2 bdf board id ff (not reported): bdwlan.elf") != NULL);
    elf_board = 0;
    // D: board info absent (this phone's firmware, W2 boot 1): the same as 0xFF, and no EEPROM timeout either
    f = base_fx(); f.board_valid = 0; f.board = 0xff; f.eeprom_valid = 0; f.volt = 961;
    CHECK(handshake(f, 0x2000, &r) == 1); CHECK(st.board_id == 0xff && !st.board_valid && !strcmp(st.board, "bdwlan.elf") && caldata_reqs == 0);
    CHECK(cx_votes == 1 && cx_mv == 968 && regdb_segs == 4 && seen_di == 1 && req_bad == 0 && order_bad == 0);
    elf_board = 0;
    // D1 (W2c): this phone's firmware (W2b boot): FW_INIT_DONE (0x38) and no FW_READY: passes on 0x38
    f = base_fx(); f.board_valid = 0; f.board = 0xff; f.eeprom_valid = 0; f.volt = 961; f.ready_id = AW2_QMI_FW_INIT_DONE_IND;
    CHECK(handshake(f, 0x2000, &r) == 1); CHECK(st.ready_ind == 0x38 && strstr(lastlog, "w2 fw-ready rc=0 (FW_INIT_DONE 0x38, 7 ms after the board data)") != NULL);
    elf_board = 0;
    // D1b: a cold-boot-cal-done (0x3E) alone is not a ready signal: stop at fw-ready (-74)
    f = base_fx(); f.ready_id = AW2_QMI_COLD_BOOT_CAL_DONE_IND;
    CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(26)); CHECK(r.last_rc == -74 && st.ready_ind == 0);
    // D2: 0xFF but the pinned bdwlan.elf is not an ELF file: stop at bdf, nothing sent
    {
        File *e = (File *)file_named("bdwlan.elf"); e->data[0] = 0x42;
        f = base_fx(); f.board = 0xff;
        CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(24)); CHECK(bdf_segs == 0 && strstr(lastlog, "bdwlan.elf is not an ELF file: stop") != NULL);
        e->data[0] = 0x7f; elf_board = 0;
    }
    // E: board 0x55, not pinned: stop at bdf
    f = base_fx(); f.board = 0x55;
    CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(24)); CHECK(bdf_segs == 0); CHECK(strstr(lastlog, "bdwlan.b55: not in the pinned set") != NULL);
    // F: no eeprom_read_timeout (W2b): no caldata, straight to the FW_READY wait; eeprom valid but 0: the same
    f = base_fx(); f.eeprom_valid = 0;
    CHECK(handshake(f, 0x2000, &r) == 1); CHECK(bdf_segs == 10 && caldata_reqs == 0 && fw_ready_seen);
    CHECK(strstr(lastlog, "w2 caldata none (no eeprom_read_timeout; icnss2 sends none)") != NULL);
    f = base_fx(); f.eeprom = 0;
    CHECK(handshake(f, 0x2000, &r) == 1); CHECK(caldata_reqs == 0);
    // F2: no eeprom timeout and FW_READY never comes: stop at fw-ready (-60), nothing else sent
    f = base_fx(); f.eeprom_valid = 0; f.no_ready = 1;
    CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(26)); CHECK(r.last_rc == -60 && caldata_reqs == 0);
    // G: CPR absent: the run passes, nothing voted, no wlan_pdc
    f = base_fx(); f.volt_valid = 0;
    CHECK(handshake(f, 0x2000, &r) == 1); CHECK(cx_votes == 0 && pdcs == 0 && st.cpr_state == 1);
    // H: CPR outside 850..1050 or above live.dtb's 1040 after the floor: stop at cpr, nothing voted; 850: floor 968 / pdc 950
    f = base_fx(); f.volt = 800;
    CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(22)); CHECK(cx_votes == 0 && pdcs == 0 && regdb_segs == 0);
    f = base_fx(); f.volt = 1045;
    CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(22)); CHECK(cx_votes == 0 && pdcs == 0);
    f = base_fx(); f.volt = 1100;
    CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(22)); CHECK(cx_votes == 0);
    f = base_fx(); f.volt = 850;
    CHECK(handshake(f, 0x2000, &r) == 1); CHECK(cx_votes == 1 && cx_mv == 968 && pdcs == 1 && pdc_mv == 950);
    // I: a result failure at each request stops there (-22); at regdb it is logged and the run continues (ath11k)
    const uint16_t msgs[4] = {AW2_QMI_IND_REGISTER, AW2_QMI_HOST_CAP, AW2_QMI_CAP, AW2_QMI_DEVICE_INFO};
    for (unsigned i = 0; i < 4; ++i) {
        f = base_fx(); f.fail_msg = msgs[i];
        CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(18 + i)); CHECK(r.last_rc == -22);
    }
    f = base_fx(); f.fail_regdb = 1;
    CHECK(handshake(f, 0x2000, &r) == 1); CHECK(strstr(lastlog, "w2 regdb rc=-22") != NULL); CHECK(bdf_segs == 10);
    // J: no response (device-info): -60, the request is never sent later
    f = base_fx(); f.drop_msg = AW2_QMI_DEVICE_INFO;
    CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(21)); CHECK(r.last_rc == -60); CHECK(cx_votes == 0);
    // K: the WPSS dies at host-cap: -5, crash reason read, DSP STATE UNKNOWN
    f = base_fx(); f.fatal_msg = AW2_QMI_HOST_CAP;
    CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(19)); CHECK(r.last_rc == -5 && crash_calls == 1 && r.unknown);
    // L: bar size wrong: stop at device-info
    f = base_fx(); f.bar_size = 0x100000;
    CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(21)); CHECK(r.last_rc == -34);
    // M: an ELF board file: type 1, no caldata (ath11k), FW_READY after the board data
    f = base_fx(); f.eeprom_valid = 0;
    File *b1 = (File *)file_named("bdwlan.b01"); const uint8_t save[4] = {b1->data[0], b1->data[1], b1->data[2], b1->data[3]};
    memcpy(b1->data, "\x7f" "ELF", 4); elf_board = 1;
    CHECK(handshake(f, 0x2000, &r) == 1); CHECK(st.bdf_type == AW2_BDF_ELF && caldata_reqs == 0 && fw_ready_seen);
    memcpy(b1->data, save, 4); elf_board = 0;
    // O: every request answered but FW_READY never comes: stop at fw-ready with -60
    f = base_fx(); f.no_ready = 1;
    CHECK(handshake(f, 0x2000, &r) == AW2_VERDICT(26)); CHECK(r.last_rc == -60 && caldata_reqs == 1 && r.unknown && crash_calls == 1);
    // N: the remote's intents are too small for a 6 KiB segment (0x800, all advertised: the intent request is refused): regdb times out,
    // which stops (a transport failure is not a refusal), and the stuck request is dropped, never sent later
    f = base_fx();
    CHECK(handshake(f, 0x800, &r) == AW2_VERDICT(23)); CHECK(r.last_rc == -60 && regdb_segs == 0 && cl_dropped == 1 && cl_len == 0);
    for (unsigned i = 0; i < nfiles; ++i) free(files[i].data);
}

int main(void) {
    test_engine();
    test_gate();
    test_s1j();
    test_cpr_names();
    test_qmi_bytes();
    test_handshake();
    if (fails) {printf("check-wifi-w2: %d failures\n", fails); return 1;}
    printf("PASS check-wifi-w2: engine (27 steps x 3 fault codes), TCS 1 command gate (ARC + VRM pairs, CPR only once accepted, 4 slots), "
           "rails = live.dtb minimums (smpb3 968, smpb1 1856, smpb2 1256), S1J model arbiter (3 rails acked, apid 56/owner 0/01058800, exact "
           "pre-state, 3 tuples, cap 3, stop on error), CPR 850..1050 (+ floor 968, max 1040), board names, QMI bytes = ath11k layouts, "
           "handshake vs model WLFW (board 01/101/ff/55/absent, eeprom, CPR, result failures, dropped response, fatal, ELF, small intents)\n");
    return 0;
}
