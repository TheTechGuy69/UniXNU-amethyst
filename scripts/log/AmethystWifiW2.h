// SPDX-License-Identifier: BSD-2-Clause-Patent
// W2 (PLAN-wifi.md sections 32-33, amethyst-wifi=5): the WCN supplies and the WLFW QMI handshake up to FW_READY, after W1's 16 steps up
// to "wlfw". Plain C so check-wifi-w2.c drives the same engine, gates and QMI client the kernel runs (AmethystWifiW1.cpp supplies the
// transport and the hardware callbacks).
// Steps 0..15 are W1's (AmethystWifiW1.h; firmware now also reads every pinned bdwlan.b* and regdb.bin, W2-3). Then:
//   16 vrm          RPMh VRM votes through TCS 1, one request per rail (mode 7 HPM, mV, enable; response required, polled completion):
//                   smpb3 968 mV, smpb1 1856 mV, smpb2 1256 mV = live.dtb wcn6750 vdd-cx-mx / vdd-1.8-xo / vdd-1.3-rfa minimums
//                   (owner 2026-12-10: smpb1 1856 mV, not asteroids' 1872). Every command must complete (RPMh acknowledged) or stop.
//   17 s1j          PMR735B GPIO1 (ppid 0x588) on APID 56 owned by EE 0 with APID-map word 01058800 only, and only once all 3 rails are
//                   acknowledged; pre-state exactly 80 01 01 04 00 80, else no write. Writes 0x40=01 0x44=80 0x46=80 with read-back.
//   18 ind-register 19 host-cap 20 cap 21 device-info (bar logged, never mapped)
//   22 cpr          voltage_mv valid: applied only within 850..1050 mV (owner), else stop; smpb3 at max(cpr, 968) <= 1040 (live.dtb
//                   max); AOP wlan_pdc s3b.v at max(cpr, 950). Absent: logged, nothing voted.
//   23 regdb (type 4; a refusal is logged, as ath11k)   24 bdf (bdwlan.b<board id>, W2-4: unknown or 0xFF stops)
//   25 caldata (EEPROM type 3 when the firmware reports eeprom_read_timeout; ELF board data or no timeout: none)   26 fw-ready (<= 10 s;
//   FW_INIT_DONE 0x38 or FW_READY 0x21, W2c)
// Stop rule as W1: the first failure stops; nothing undone, retried or shut down; DSP STATE UNKNOWN from pas-init on.
// QMI layouts: Linux v7.0.14 (458c6079) drivers/net/wireless/ath/ath11k/qmi.c + qmi.h ei tables and drivers/soc/qcom/qmi_encdec.c
// (header 7 bytes; TLV = type u8, length u16 LE; optional TLVs only when valid, in table order; QMI_DATA_LEN of a u16 element = 2 bytes).
#ifndef AMETHYST_WIFI_W2_H
#define AMETHYST_WIFI_W2_H
#include <stdint.h>
#include <string.h>

#define AW2_STEPS 27u
#define AW2_FIRST_W2 16u
#define AW2_FIRST_PAS 9u
#define AW2_VERDICT(step) (-500 - (int)(step))
#define AW2_QMI_MS 10000u        // ATH11K_QMI_WLANFW_TIMEOUT_MS
#define AW2_FW_READY_MS 10000u
#define AW2_SEGMENT 6144u        // QMI_WLANFW_MAX_DATA_SIZE_V01
#define AW2_MAX_MSG 6400u
#define AW2_EEPROM_BYTES 64u     // ATH11K_QMI_MAX_BDF_FILE_NAME_SIZE
#define AW2_BAR_SIZE 0x200000u   // ATH11K_QMI_DEVICE_BAR_SIZE

// ---- QMI message ids and constants (ath11k qmi.h)
#define AW2_QMI_IND_REGISTER 0x0020u
#define AW2_QMI_FW_READY_IND 0x0021u
#define AW2_QMI_CAP 0x0024u
#define AW2_QMI_BDF_DOWNLOAD 0x0025u
#define AW2_QMI_HOST_CAP 0x0034u
#define AW2_QMI_REQUEST_MEM_IND 0x0035u
#define AW2_QMI_FW_INIT_DONE_IND 0x0038u
#define AW2_QMI_COLD_BOOT_CAL_DONE_IND 0x003Eu
#define AW2_QMI_DEVICE_INFO 0x004Cu
#define AW2_QMI_CLIENT_ID 0x4b4e454cu
#define AW2_NM_PME_D3COLD 0x10u  // PLATFORM_CAP_PCIE_PME_D3COLD; WCN6750: internal_sleep_clock false, global_reset false
#define AW2_BDF_BIN 0u
#define AW2_BDF_ELF 1u
#define AW2_FILE_EEPROM 3u
#define AW2_BDF_REGDB 4u

// ---- rails (cmd-db names; live.dtb wcn6750 configs in mV)
#define AW2_RAILS 3u
#define AW2_VRM_HPM 7u
#define AW2_CX_FLOOR 968u
#define AW2_CX_DT_MAX 1040u
#define AW2_CPR_MIN 850u
#define AW2_CPR_MAX 1050u
#define AW2_PDC_FLOOR 950u
static const char *const aw2_rail_name[AW2_RAILS] = {"smpb3", "smpb1", "smpb2"};
static const uint32_t aw2_rail_mv[AW2_RAILS] = {968u, 1856u, 1256u};
static const uint32_t aw2_rail_max[AW2_RAILS] = {1040u, 2040u, 1408u};
// the 3 commands of one rail's request, in order: mode (+8), voltage (+0), enable (+4)
static inline void aw2_rail_cmds(uint32_t base, uint32_t mv, uint32_t addr[3], uint32_t value[3]) {
    addr[0] = base + 8u; value[0] = AW2_VRM_HPM;
    addr[1] = base;      value[1] = mv;
    addr[2] = base + 4u; value[2] = 1u;
}

// ---- the RSC command gate: (address, value) pairs allowed in TCS 1's command slots. W1's ARC pairs plus the VRM pairs; the CPR smpb3
// voltage is added only after aw2_cpr accepted it. msgid must be write + response requested.
#define AW2_MSGID_WRITE_RESPONSE (8u | 1u << 8 | 1u << 16)
#define AW2_GATE_MAX 16u
typedef struct {uint32_t addr[AW2_GATE_MAX], value[AW2_GATE_MAX]; unsigned count; uint32_t slot_addr[4];} Aw2CmdGate;
static inline int aw2_gate_add(Aw2CmdGate *g, uint32_t addr, uint32_t value) {
    if (g->count >= AW2_GATE_MAX) return -1;
    g->addr[g->count] = addr; g->value[g->count] = value; ++g->count;
    return 0;
}
static inline int aw2_gate_has_addr(const Aw2CmdGate *g, uint32_t addr) {for (unsigned i = 0; i < g->count; ++i) if (g->addr[i] == addr) return 1; return 0;}
static inline int aw2_gate_has(const Aw2CmdGate *g, uint32_t addr, uint32_t value) {
    for (unsigned i = 0; i < g->count; ++i) if (g->addr[i] == addr && g->value[i] == value) return 1;
    return 0;
}
// A store at rel (offset inside TCS 1's register block). Returns -1 when rel is not a command register (the caller applies W1's TCS rule),
// 1 allowed, 0 refused. An address store records the slot's address; a data store must pair with it.
static inline int aw2_cmd_store_ok(Aw2CmdGate *g, uint32_t rel, uint32_t value, uint32_t msgid_off, uint32_t addr_off, uint32_t data_off,
                                   uint32_t stride) {
    if (rel < msgid_off || !stride) return -1;
    const uint32_t slot = (rel - msgid_off) / stride, field = rel - msgid_off - slot * stride;
    if (field != 0 && field != addr_off - msgid_off && field != data_off - msgid_off) return -1;
    if (slot >= 4) return 0;
    if (field == 0) return value == AW2_MSGID_WRITE_RESPONSE;
    if (field == addr_off - msgid_off) {
        if (!aw2_gate_has_addr(g, value)) return 0;
        g->slot_addr[slot] = value;
        return 1;
    }
    return aw2_gate_has(g, g->slot_addr[slot], value);
}

// ---- S1J: PMR735B GPIO1 on its RW channel page (spmi-pmic-arb v7 as AmethystSpmiWrite.h)
#define AW2_S1J_PPID 0x588u
#define AW2_S1J_APID 56u
#define AW2_S1J_MAP 0x01058800u
#define AW2_S1J_CHANNEL_PA (0x0c500000ull + 0x1000ull * AW2_S1J_APID)   // 0xc538000: the only page written
#define AW2_S1J_WRITES 3u
#define AW2_S1J_POLLS 1000u
static const uint8_t aw2_s1j_regs[6] = {0x08, 0x40, 0x41, 0x42, 0x44, 0x46};
static const uint8_t aw2_s1j_pre[6] = {0x80, 0x01, 0x01, 0x04, 0x00, 0x80};
static const uint8_t aw2_s1j_set[6] = {0x80, 0x01, 0x01, 0x04, 0x80, 0x80};
static const uint8_t aw2_s1j_reg[AW2_S1J_WRITES] = {0x40, 0x44, 0x46}, aw2_s1j_val[AW2_S1J_WRITES] = {0x01, 0x80, 0x80};
static inline int aw2_s1j_gate(int apid, int owner, uint32_t map_word) {
    return apid == (int)AW2_S1J_APID && owner == 0 && map_word == AW2_S1J_MAP && ((map_word >> 8) & 0xfffu) == AW2_S1J_PPID;
}
static inline int aw2_s1j_allowed(unsigned apid, uint8_t reg, uint8_t value) {
    if (apid != AW2_S1J_APID) return 0;
    for (unsigned i = 0; i < AW2_S1J_WRITES; ++i) if (aw2_s1j_reg[i] == reg && aw2_s1j_val[i] == value) return 1;
    return 0;
}
typedef struct {
    void *obs; uint32_t (*obs_read)(void *, unsigned); void (*obs_write)(void *, unsigned, uint32_t);
    void *chn; uint32_t (*chn_read)(void *, unsigned); void (*chn_write)(void *, unsigned, uint32_t);
    void (*delay_us)(void *);
    void (*log)(void *, const char *fmt, ...);
    void *ctx;
    unsigned writes, refused, reads;
    int (*read8)(void *io, uint8_t reg, uint8_t *v);   // observer read of apid 56 (the kernel and the test: amethyst_spmi_read8)
} Aw2S1jIo;
static inline int aw2_s1j_write8(Aw2S1jIo *io, unsigned apid, uint8_t reg, uint8_t value, uint32_t *status) {
    *status = 0;
    if (!aw2_s1j_allowed(apid, reg, value) || io->writes >= AW2_S1J_WRITES) {++io->refused; return -16;}
    ++io->writes;
    io->chn_write(io->chn, 0x10, value);
    io->chn_write(io->chn, 0x00, ((uint32_t)reg << 4));
    for (unsigned i = 0; i < AW2_S1J_POLLS; ++i) {
        *status = io->chn_read(io->chn, 0x08);
        if (*status & 1u) return (*status & 0xeu) ? -5 : 0;
        io->delay_us(io->ctx);
    }
    return -110;
}
static inline int aw2_eq6(const uint8_t a[6], const uint8_t b[6]) {for (unsigned i = 0; i < 6; ++i) if (a[i] != b[i]) return 0; return 1;}
static inline int aw2_s1j_read6(Aw2S1jIo *io, uint8_t v[6]) {
    for (unsigned i = 0; i < 6; ++i) {++io->reads; if (io->read8(io, aw2_s1j_regs[i], &v[i])) return -1;}
    return 0;
}
// The S1J step. acked = the number of rails RPMh acknowledged (must be 3). 0 set and kept; negative: stopped (nothing undone).
static inline int aw2_s1j_run(Aw2S1jIo *io, unsigned acked, int apid, int owner, uint32_t map_word) {
    uint8_t v[6] = {0};
    if (acked != AW2_RAILS) {
        io->log(io->ctx, "AMETHYST WIFI: w2 s1j not touched: %u of %u rails acknowledged\n", acked, AW2_RAILS);
        return -11;
    }
    if (!aw2_s1j_gate(apid, owner, map_word)) {
        io->log(io->ctx, "AMETHYST WIFI: w2 s1j pre apid=%d owner=%d map=%08x: not apid 56 / owner 0 / 01058800, no write\n", apid, owner, map_word);
        return -1;
    }
    const int rc = aw2_s1j_read6(io, v);
    const int pre = !rc && aw2_eq6(v, aw2_s1j_pre);
    io->log(io->ctx, "AMETHYST WIFI: w2 s1j pre apid=56 owner=0 map=01058800 %02x %02x %02x %02x %02x %02x %s\n", v[0], v[1], v[2], v[3], v[4], v[5],
            rc ? "READ-FAILED, no write" : pre ? "= expected, writing" : "NOT 80 01 01 04 00 80, no write");
    if (!pre) return -2;
    for (unsigned k = 0; k < AW2_S1J_WRITES; ++k) {
        uint32_t cmd = 0; uint8_t back = 0, st = 0;
        int w = aw2_s1j_write8(io, AW2_S1J_APID, aw2_s1j_reg[k], aw2_s1j_val[k], &cmd);
        const int rb = w ? -1 : (++io->reads, io->read8(io, aw2_s1j_reg[k], &back));
        const int rs = w ? -1 : (++io->reads, io->read8(io, 0x08, &st));
        const int bad = w ? w : (rb || rs) ? -3 : (back != aw2_s1j_val[k] || st != 0x80) ? -4 : 0;
        io->log(io->ctx, "AMETHYST WIFI: w2 s1j write %u reg=%02x value=%02x cmd_status=%08x readback=%02x sts=%02x %s\n", k + 1, aw2_s1j_reg[k],
                aw2_s1j_val[k], cmd, back, st, !bad ? "ok" : bad == -16 ? "REFUSED" : bad == -5 ? "STATUS-ERROR" : bad == -110 ? "TIMEOUT" :
                bad == -3 ? "READ-FAILED" : "MISMATCH");
        if (bad) return bad;
    }
    const int r2 = aw2_s1j_read6(io, v);
    const int set = !r2 && aw2_eq6(v, aw2_s1j_set);
    io->log(io->ctx, "AMETHYST WIFI: w2 s1j set %02x %02x %02x %02x %02x %02x %s (kept for the boot)\n", v[0], v[1], v[2], v[3], v[4], v[5],
            r2 ? "READ-FAILED" : set ? "= expected" : "MISMATCH");
    return set ? 0 : -4;
}

// ---- CPR (owner: applied only within 850..1050 mV, else stop). 1 = not reported (nothing voted), 0 = apply *vote / *pdc, negative = stop.
static inline int aw2_cpr(int valid, uint32_t mv, uint32_t *vote, uint32_t *pdc) {
    *vote = 0; *pdc = 0;
    if (!valid) return 1;
    if (mv < AW2_CPR_MIN || mv > AW2_CPR_MAX) return -34;
    const uint32_t v = mv > AW2_CX_FLOOR ? mv : AW2_CX_FLOOR;
    if (v > AW2_CX_DT_MAX) return -35;   // above live.dtb's vdd-cx-mx maximum
    *vote = v;
    *pdc = mv > AW2_PDC_FLOOR ? mv : AW2_PDC_FLOOR;
    return 0;
}

// ---- board file by board id (asteroids prepare-ath11k.sh core.c patch: id < 0x100 "bdwlan.b%02x", else "bdwlan.b%03x"). W2b (owner
// 2026-12-10, PLAN-wifi 35): 0xFF = not reported (ath11k and icnss2 both turn a missing board_info into 0xFF) loads "bdwlan.elf", as icnss2
// does with its default ELF type (wlan-platform icnss2/qmi.c icnss_get_bdf_file_name, main.c ICNSS_BDF_TYPE_DEFAULT). Returns 0 and the
// name for a reported id, 1 and "bdwlan.elf" for 0xFF, -1 for an id out of range (stops).
#define AW2_DEFAULT_BOARD "bdwlan.elf"
static inline int aw2_board_name(uint32_t id, char out[16]) {
    static const char hex[] = "0123456789abcdef";
    if (id == 0xffu) {memcpy(out, AW2_DEFAULT_BOARD, sizeof AW2_DEFAULT_BOARD); return 1;}
    if (id > 0xfffu) return -1;
    memcpy(out, "bdwlan.b", 8);
    unsigned n = 8;
    if (id >= 0x100u) out[n++] = hex[(id >> 8) & 15];
    out[n++] = hex[(id >> 4) & 15]; out[n++] = hex[id & 15]; out[n] = 0;
    return 0;
}

// ---- QMI encoding
typedef struct {uint8_t *p; uint32_t cap, len; int over;} Aw2Buf;
static inline void aw2_put(Aw2Buf *b, const void *d, uint32_t n) {
    if (b->over || n > b->cap - b->len) {b->over = 1; return;}
    if (n) memcpy(b->p + b->len, d, n);
    b->len += n;
}
static inline void aw2_put8(Aw2Buf *b, uint32_t v) {uint8_t x = (uint8_t)v; aw2_put(b, &x, 1);}
static inline void aw2_put16(Aw2Buf *b, uint32_t v) {uint8_t x[2] = {(uint8_t)v, (uint8_t)(v >> 8)}; aw2_put(b, x, 2);}
static inline void aw2_put32(Aw2Buf *b, uint32_t v) {uint8_t x[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)}; aw2_put(b, x, 4);}
static inline void aw2_tlv8(Aw2Buf *b, uint8_t t, uint32_t v) {aw2_put8(b, t); aw2_put16(b, 1); aw2_put8(b, v);}
static inline void aw2_tlv32(Aw2Buf *b, uint8_t t, uint32_t v) {aw2_put8(b, t); aw2_put16(b, 4); aw2_put32(b, v);}
static inline void aw2_begin(Aw2Buf *b, uint16_t txn, uint16_t msg) {b->len = 0; b->over = 0; aw2_put8(b, 0); aw2_put16(b, txn); aw2_put16(b, msg); aw2_put16(b, 0);}
// Fills the payload length; returns the message length, 0 on overflow.
static inline uint32_t aw2_end(Aw2Buf *b) {
    if (b->over || b->len < 7) return 0;
    b->p[5] = (uint8_t)(b->len - 7); b->p[6] = (uint8_t)((b->len - 7) >> 8);
    return b->len;
}
// ind_register: fw_ready_enable (0x10), client_id (0x15), fw_init_done_enable (0x18), cal_done_enable (0x1B); request_mem not asked
// (fixed_fw_mem), pin_connect_result not asked.
static inline uint32_t aw2_msg_ind_register(Aw2Buf *b, uint16_t txn) {
    aw2_begin(b, txn, AW2_QMI_IND_REGISTER);
    aw2_tlv8(b, 0x10, 1); aw2_tlv32(b, 0x15, AW2_QMI_CLIENT_ID); aw2_tlv8(b, 0x18, 1); aw2_tlv8(b, 0x1B, 1);
    return aw2_end(b);
}
// host_cap: num_clients 1 (0x10), nm_modem PME_D3COLD (0x13), bdf_support 1 (0x14), cal_done 0 (0x1A), mem_cfg_mode 0 (0x1C); no M3.
static inline uint32_t aw2_msg_host_cap(Aw2Buf *b, uint16_t txn) {
    aw2_begin(b, txn, AW2_QMI_HOST_CAP);
    aw2_tlv32(b, 0x10, 1); aw2_tlv8(b, 0x13, AW2_NM_PME_D3COLD); aw2_tlv8(b, 0x14, 1); aw2_tlv8(b, 0x1A, 0); aw2_tlv8(b, 0x1C, 0);
    return aw2_end(b);
}
static inline uint32_t aw2_msg_empty(Aw2Buf *b, uint16_t txn, uint16_t msg) {aw2_begin(b, txn, msg); return aw2_end(b);}
// One bdf_download segment: valid (0x01), file_id = board id (0x10), total_size = bytes remaining (0x11), seg_id (0x12), data (0x13, when
// data is given), end (0x14), bdf_type (0x15).
static inline uint32_t aw2_msg_bdf(Aw2Buf *b, uint16_t txn, uint32_t board, uint32_t remaining, uint32_t seg, const uint8_t *data, uint32_t len,
                                   uint32_t end, uint32_t type) {
    if (data && len > AW2_SEGMENT) return 0;
    aw2_begin(b, txn, AW2_QMI_BDF_DOWNLOAD);
    aw2_tlv8(b, 0x01, 1); aw2_tlv32(b, 0x10, board); aw2_tlv32(b, 0x11, remaining); aw2_tlv32(b, 0x12, seg);
    if (data) {aw2_put8(b, 0x13); aw2_put16(b, 2 + len); aw2_put16(b, len); aw2_put(b, data, len);}
    aw2_tlv8(b, 0x14, end); aw2_tlv8(b, 0x15, type);
    return aw2_end(b);
}

// ---- QMI decoding (header + TLV walk; the same rules as QcomQrtr.c's qcom_qmi_parse / qcom_qmi_tlv, kept here for the test's mutants)
typedef struct {uint8_t type; uint16_t txn, msg; const uint8_t *tlv; uint32_t len;} Aw2Msg;
static inline uint32_t aw2_le16(const uint8_t *p) {return (uint32_t)p[0] | (uint32_t)p[1] << 8;}
static inline uint32_t aw2_le32(const uint8_t *p) {return aw2_le16(p) | aw2_le16(p + 2) << 16;}
static inline int aw2_parse(const uint8_t *d, uint32_t n, Aw2Msg *m) {
    if (n < 7) return -1;
    m->type = d[0]; m->txn = (uint16_t)aw2_le16(d + 1); m->msg = (uint16_t)aw2_le16(d + 3); m->len = aw2_le16(d + 5);
    if (m->len > n - 7) return -1;
    m->tlv = d + 7;
    return 0;
}
static inline const uint8_t *aw2_tlv(const Aw2Msg *m, uint8_t type, uint32_t *size) {
    for (uint32_t at = 0; at + 3 <= m->len;) {
        const uint32_t n = aw2_le16(m->tlv + at + 1);
        if (n > m->len - at - 3) return 0;
        if (m->tlv[at] == type) {*size = n; return m->tlv + at + 3;}
        at += 3 + n;
    }
    return 0;
}
// The mandatory response TLV (0x02: result u16, error u16). 0 success, 1 failure (result/error set), -1 absent/short.
static inline int aw2_result(const Aw2Msg *m, uint32_t *result, uint32_t *error) {
    uint32_t n = 0;
    const uint8_t *r = aw2_tlv(m, 0x02, &n);
    *result = *error = 0xffff;
    if (!r || n < 4) return -1;
    *result = aw2_le16(r); *error = aw2_le16(r + 2);
    return *result == 0 ? 0 : 1;
}

typedef struct {
    // cap
    int chip_valid, board_valid, soc_valid, fw_valid, build_valid, voltage_valid, eeprom_valid;
    uint32_t chip_id, chip_family, board_id, soc_id, fw_version, voltage_mv, eeprom_timeout;
    char timestamp[33], build_id[129];
    // device info
    int bar_valid;
    uint64_t bar_addr; uint32_t bar_size;
    // run
    uint16_t txn;
    uint32_t cpr_vote, cpr_pdc, bdf_type, bdf_segments, regdb_segments, regdb_rc;
    int cpr_state;   // 1 absent, 0 applied, negative stopped
    char board[16];
    uint16_t ready_ind;   // W2c: 0x38 or 0x21, the indication the fw-ready step passed on
} Aw2State;

static inline void aw2_copy_string(char *to, uint32_t cap, const uint8_t *from, uint32_t n) {
    uint32_t i = 0;
    for (; i + 1 < cap && i < n && from[i]; ++i) to[i] = (char)(from[i] >= 32 && from[i] < 127 ? from[i] : '.');
    to[i] = 0;
}
// The capability response (0x24): 0x10 chip_info (8), 0x11 board_info (4), 0x12 soc_info (4), 0x13 fw_version_info (4 + 1-byte length +
// timestamp), 0x14 fw_build_id (string = the TLV), 0x16 voltage_mv (4), 0x19 eeprom_read_timeout (4). A short TLV counts as absent.
static inline void aw2_parse_cap(const Aw2Msg *m, Aw2State *s) {
    uint32_t n = 0; const uint8_t *v;
    if ((v = aw2_tlv(m, 0x10, &n)) && n >= 8) {s->chip_valid = 1; s->chip_id = aw2_le32(v); s->chip_family = aw2_le32(v + 4);}
    if ((v = aw2_tlv(m, 0x11, &n)) && n >= 4) {s->board_valid = 1; s->board_id = aw2_le32(v);}
    if ((v = aw2_tlv(m, 0x12, &n)) && n >= 4) {s->soc_valid = 1; s->soc_id = aw2_le32(v);}
    if ((v = aw2_tlv(m, 0x13, &n)) && n >= 5 && v[4] <= n - 5) {s->fw_valid = 1; s->fw_version = aw2_le32(v); aw2_copy_string(s->timestamp, sizeof s->timestamp, v + 5, v[4]);}
    if ((v = aw2_tlv(m, 0x14, &n))) {s->build_valid = 1; aw2_copy_string(s->build_id, sizeof s->build_id, v, n);}
    if ((v = aw2_tlv(m, 0x16, &n)) && n >= 4) {s->voltage_valid = 1; s->voltage_mv = aw2_le32(v);}
    if ((v = aw2_tlv(m, 0x19, &n)) && n >= 4) {s->eeprom_valid = 1; s->eeprom_timeout = aw2_le32(v);}
    if (!s->board_valid) s->board_id = 0xffu;
}
// device_info response (0x4C): 0x10 bar_addr (8), 0x11 bar_size (4).
static inline void aw2_parse_device_info(const Aw2Msg *m, Aw2State *s) {
    uint32_t n = 0, k = 0; const uint8_t *a = aw2_tlv(m, 0x10, &n), *z = aw2_tlv(m, 0x11, &k);
    s->bar_valid = a && n >= 8 && z && k >= 4;
    if (s->bar_valid) {s->bar_addr = (uint64_t)aw2_le32(a) | (uint64_t)aw2_le32(a + 4) << 32; s->bar_size = aw2_le32(z);}
}

// ---- QRTR (version 1) packets of the client port: a data packet to WLFW, the resume a confirm_rx asks for (Linux net/qrtr/af_qrtr.c
// qrtr_send_resume_tx: header from our node:port to the sender's node:port, payload {cmd 7, our node, our port}), and the test that a
// received packet is a data packet for our port. Header words: version +0, type +4, src node +8, src port +12, confirm_rx +16, size +20,
// dst node +24, dst port +28.
#define AW2_CLIENT_PORT 0x4001u
#define AW2_QRTR_HEADER 32u
#define AW2_QRTR_DATA 1u
#define AW2_QRTR_RESUME_TX 7u
static inline void aw2_w32(uint8_t *p, uint32_t v) {p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);}
static inline void aw2_qrtr_header(uint8_t *p, uint32_t type, uint32_t src_node, uint32_t src_port, uint32_t size, uint32_t dst_node, uint32_t dst_port) {
    aw2_w32(p, 1); aw2_w32(p + 4, type); aw2_w32(p + 8, src_node); aw2_w32(p + 12, src_port); aw2_w32(p + 16, 0); aw2_w32(p + 20, size);
    aw2_w32(p + 24, dst_node); aw2_w32(p + 28, dst_port);
}
// Returns the packet length (header + payload padded to 4), 0 when it does not fit.
static inline uint32_t aw2_qrtr_data(uint8_t *p, uint32_t cap, uint32_t local_node, uint32_t node, uint32_t port, const uint8_t *msg, uint32_t len) {
    const uint32_t padded = (len + 3u) & ~3u;
    if (!len || len > AW2_MAX_MSG || cap < AW2_QRTR_HEADER || padded > cap - AW2_QRTR_HEADER) return 0;
    aw2_qrtr_header(p, AW2_QRTR_DATA, local_node, AW2_CLIENT_PORT, len, node, port);
    memcpy(p + AW2_QRTR_HEADER, msg, len);
    for (uint32_t i = len; i < padded; ++i) p[AW2_QRTR_HEADER + i] = 0;
    return AW2_QRTR_HEADER + padded;
}
static inline uint32_t aw2_qrtr_resume(uint8_t p[AW2_QRTR_HEADER + 20], uint32_t local_node, uint32_t to_node, uint32_t to_port) {
    aw2_qrtr_header(p, AW2_QRTR_RESUME_TX, local_node, AW2_CLIENT_PORT, 20, to_node, to_port);
    aw2_w32(p + 32, AW2_QRTR_RESUME_TX); aw2_w32(p + 36, local_node); aw2_w32(p + 40, AW2_CLIENT_PORT); aw2_w32(p + 44, 0); aw2_w32(p + 48, 0);
    return AW2_QRTR_HEADER + 20;
}
typedef struct {uint32_t from_node, from_port, confirm, size; const uint8_t *data;} Aw2Rx;
// 0: not a data packet for our port (the router library takes it); 1: ours, rx filled; -1: ours but its size is wrong (dropped).
static inline int aw2_qrtr_for_port(const uint8_t *d, uint32_t n, Aw2Rx *rx) {
    if (n < AW2_QRTR_HEADER || aw2_le32(d) != 1 || aw2_le32(d + 4) != AW2_QRTR_DATA || aw2_le32(d + 28) != AW2_CLIENT_PORT) return 0;
    rx->from_node = aw2_le32(d + 8); rx->from_port = aw2_le32(d + 12); rx->confirm = aw2_le32(d + 16); rx->size = aw2_le32(d + 20);
    rx->data = d + AW2_QRTR_HEADER;
    return rx->size <= n - AW2_QRTR_HEADER ? 1 : -1;
}

// ---- the QMI transport and the hardware the W2 QMI steps use
typedef struct {
    void *ctx;
    int (*send)(void *ctx, const uint8_t *msg, uint32_t len);   // one QMI message to WLFW; 0 queued
    // the response to (msg, txn), copied into buf: its length (> 0), or -60 timeout, -5 WPSS fatal, -71 link broken/WLFW gone
    int (*wait)(void *ctx, uint16_t msg, uint16_t txn, uint32_t ms, uint8_t *buf, uint32_t cap);
    // W2c: waits for FW_INIT_DONE (0x38) or FW_READY (0x21), whichever comes first (now or before): 0 and which + the ms between the end of
    // the board data and its arrival (negative = it came before the board data ended), else -60, -5, -71
    int (*wait_ind)(void *ctx, uint32_t ms, uint16_t *which, int32_t *after_ms);
    int (*cx_vote)(void *ctx, uint32_t mv);                     // smpb3 at mv through TCS 1 (acknowledged): 0 or negative
    int (*pdc)(void *ctx, uint32_t mv);                         // AOP wlan_pdc s3b.v upval mv over QMP: 0 or negative
    // the pre-read, pinned board file by name: 0 and data/size, or -1 not loaded
    int (*file)(void *ctx, const char *name, const uint8_t **data, uint32_t *size);
    void (*log)(void *ctx, const char *fmt, ...);
    uint8_t *tx, *rx;   // AW2_MAX_MSG each
} Aw2Qmi;

// One request and its response. Returns 0 (result success), -22 result failure, -74 no/short result TLV, or the transport's code.
static inline int aw2_call(Aw2Qmi *q, Aw2State *s, uint32_t len, uint16_t msg, Aw2Msg *resp, const char *what) {
    if (!len) return -90;
    const uint16_t txn = s->txn;
    s->txn = (uint16_t)(s->txn + 1u);
    if (!s->txn) s->txn = 1;
    int rc = q->send(q->ctx, q->tx, len);
    if (rc) {q->log(q->ctx, "AMETHYST WIFI: w2 %s send rc=%d\n", what, rc); return -105;}
    rc = q->wait(q->ctx, msg, txn, AW2_QMI_MS, q->rx, AW2_MAX_MSG);
    if (rc < 0) {q->log(q->ctx, "AMETHYST WIFI: w2 %s %s (rc=%d)\n", what, rc == -60 ? "no response in 10 s" : rc == -5 ? "WPSS FATAL" : "link down", rc); return rc;}
    if (aw2_parse(q->rx, (uint32_t)rc, resp) || resp->msg != msg || resp->txn != txn) return -74;
    uint32_t result = 0, error = 0;
    const int r = aw2_result(resp, &result, &error);
    if (r) {q->log(q->ctx, "AMETHYST WIFI: w2 %s result=%u error=%u%s\n", what, result, error, r < 0 ? " (no result TLV)" : ""); return r < 0 ? -74 : -22;}
    return 0;
}
static inline int aw2_step_ind_register(Aw2Qmi *q, Aw2State *s) {
    Aw2Buf b = {q->tx, AW2_MAX_MSG, 0, 0}; Aw2Msg m;
    const int rc = aw2_call(q, s, aw2_msg_ind_register(&b, s->txn), AW2_QMI_IND_REGISTER, &m, "ind-register");
    q->log(q->ctx, "AMETHYST WIFI: w2 ind-register rc=%d (fw_ready, cal_done, fw_init_done; client %08x)\n", rc, AW2_QMI_CLIENT_ID);
    return rc;
}
static inline int aw2_step_host_cap(Aw2Qmi *q, Aw2State *s) {
    Aw2Buf b = {q->tx, AW2_MAX_MSG, 0, 0}; Aw2Msg m;
    const int rc = aw2_call(q, s, aw2_msg_host_cap(&b, s->txn), AW2_QMI_HOST_CAP, &m, "host-cap");
    q->log(q->ctx, "AMETHYST WIFI: w2 host-cap rc=%d (clients 1, nm_modem %02x, bdf 1, cal_done 0, mem_cfg 0, no M3)\n", rc, AW2_NM_PME_D3COLD);
    return rc;
}
static inline int aw2_step_cap(Aw2Qmi *q, Aw2State *s) {
    Aw2Buf b = {q->tx, AW2_MAX_MSG, 0, 0}; Aw2Msg m;
    const int rc = aw2_call(q, s, aw2_msg_empty(&b, s->txn, AW2_QMI_CAP), AW2_QMI_CAP, &m, "cap");
    if (rc) return rc;
    aw2_parse_cap(&m, s);
    q->log(q->ctx, "AMETHYST WIFI: w2 cap chip=%x family=%x board=%x%s soc=%x fw=%x ts=%s\n", s->chip_id, s->chip_family, s->board_id,
           s->board_valid ? "" : "(absent)", s->soc_id, s->fw_version, s->timestamp[0] ? s->timestamp : "-");
    q->log(q->ctx, "AMETHYST WIFI: w2 cap build=%.90s\n", s->build_id[0] ? s->build_id : "-");
    q->log(q->ctx, "AMETHYST WIFI: w2 cap voltage_mv=%u%s eeprom_read_timeout=%u%s\n", s->voltage_mv, s->voltage_valid ? "" : "(absent)",
           s->eeprom_timeout, s->eeprom_valid ? "" : "(absent)");
    // W2b: a missing board_info is board id 0xFF (ath11k, icnss2); the board file step loads bdwlan.elf for it
    return 0;
}
static inline int aw2_step_device_info(Aw2Qmi *q, Aw2State *s) {
    Aw2Buf b = {q->tx, AW2_MAX_MSG, 0, 0}; Aw2Msg m;
    int rc = aw2_call(q, s, aw2_msg_empty(&b, s->txn, AW2_QMI_DEVICE_INFO), AW2_QMI_DEVICE_INFO, &m, "device-info");
    if (!rc) {aw2_parse_device_info(&m, s); if (!s->bar_valid || !s->bar_addr || s->bar_size != AW2_BAR_SIZE) rc = -34;}
    q->log(q->ctx, "AMETHYST WIFI: w2 device-info rc=%d bar=%llx+%x%s (not mapped)\n", rc, (unsigned long long)s->bar_addr, s->bar_size,
           s->bar_valid ? "" : " absent");
    return rc;
}
static inline int aw2_step_cpr(Aw2Qmi *q, Aw2State *s) {
    s->cpr_state = aw2_cpr(s->voltage_valid, s->voltage_mv, &s->cpr_vote, &s->cpr_pdc);
    if (s->cpr_state == 1) {q->log(q->ctx, "AMETHYST WIFI: w2 cpr not reported: smpb3 stays %u mV, no wlan_pdc message\n", AW2_CX_FLOOR); return 0;}
    if (s->cpr_state < 0) {
        q->log(q->ctx, "AMETHYST WIFI: w2 cpr %u mV OUTSIDE %u..%u mV (or vote above %u): stop, nothing voted\n", s->voltage_mv, AW2_CPR_MIN, AW2_CPR_MAX,
               AW2_CX_DT_MAX);
        return s->cpr_state;
    }
    int rc = q->cx_vote(q->ctx, s->cpr_vote);
    const int rp = rc ? -1 : q->pdc(q->ctx, s->cpr_pdc);
    q->log(q->ctx, "AMETHYST WIFI: w2 cpr %u mV: smpb3 %u mV rc=%d, wlan_pdc s3b.v %u rc=%d\n", s->voltage_mv, s->cpr_vote, rc, s->cpr_pdc, rp);
    return rc ? rc : rp;
}
// One file in AW2_SEGMENT pieces (ath11k_qmi_load_file_target_mem). EEPROM: one request, no data, total 64, end 1. Returns 0 or the first
// failure; *segments = requests answered with success.
static inline int aw2_send_file(Aw2Qmi *q, Aw2State *s, const uint8_t *data, uint32_t len, uint32_t type, uint32_t *segments, const char *what) {
    uint32_t remaining = type == AW2_FILE_EEPROM ? AW2_EEPROM_BYTES : len, seg = 0;
    const uint8_t *at = data;
    *segments = 0;
    if (!remaining) return -61;
    while (remaining) {
        Aw2Buf b = {q->tx, AW2_MAX_MSG, 0, 0}; Aw2Msg m;
        const int eeprom = type == AW2_FILE_EEPROM;
        const uint32_t n = eeprom ? remaining : remaining > AW2_SEGMENT ? AW2_SEGMENT : remaining;
        const uint32_t end = eeprom || n == remaining;
        const int rc = aw2_call(q, s, aw2_msg_bdf(&b, s->txn, s->board_id, remaining, seg, eeprom ? 0 : at, n, end, type),
                                AW2_QMI_BDF_DOWNLOAD, &m, what);
        if (rc) {q->log(q->ctx, "AMETHYST WIFI: w2 %s segment %u rc=%d\n", what, seg, rc); return rc;}
        ++*segments;
        if (eeprom) break;
        remaining -= n; at += n; ++seg;
    }
    return 0;
}
static inline int aw2_step_regdb(Aw2Qmi *q, Aw2State *s) {
    const uint8_t *d = 0; uint32_t n = 0;
    int rc = q->file(q->ctx, "regdb.bin", &d, &n) ? -2 : aw2_send_file(q, s, d, n, AW2_BDF_REGDB, &s->regdb_segments, "regdb");
    s->regdb_rc = (uint32_t)rc;
    q->log(q->ctx, "AMETHYST WIFI: w2 regdb rc=%d bytes=%u segments=%u%s\n", rc, n, s->regdb_segments, rc ? " (logged; the run continues, as ath11k)" : "");
    // as ath11k, a refusal (result failure) does not stop; a transport failure (no response, WPSS fatal, link down) does
    return rc == -22 || rc == -74 ? 0 : rc;
}
static inline int aw2_step_bdf(Aw2Qmi *q, Aw2State *s) {
    const uint8_t *d = 0; uint32_t n = 0;
    const int named = aw2_board_name(s->board_id, s->board);
    if (named < 0) {
        q->log(q->ctx, "AMETHYST WIFI: w2 bdf board id %x: out of range: stop (no fallback)\n", s->board_id);
        return -2;
    }
    if (q->file(q->ctx, s->board, &d, &n) || !n) {q->log(q->ctx, "AMETHYST WIFI: w2 bdf %s: not in the pinned set: stop (no fallback)\n", s->board); return -2;}
    s->bdf_type = n >= 4 && d[0] == 0x7f && d[1] == 'E' && d[2] == 'L' && d[3] == 'F' ? AW2_BDF_ELF : AW2_BDF_BIN;
    if (named == 1) {
        if (s->bdf_type != AW2_BDF_ELF) {q->log(q->ctx, "AMETHYST WIFI: w2 bdf %s is not an ELF file: stop\n", s->board); return -2;}
        q->log(q->ctx, "AMETHYST WIFI: w2 bdf board id ff (not reported): %s, as icnss2's default ELF type\n", s->board);
    }
    const int rc = aw2_send_file(q, s, d, n, s->bdf_type, &s->bdf_segments, "bdf");
    q->log(q->ctx, "AMETHYST WIFI: w2 bdf %s type=%s bytes=%u segments=%u rc=%d\n", s->board, s->bdf_type == AW2_BDF_ELF ? "elf" : "bin", n,
           s->bdf_segments, rc);
    return rc;
}
static inline int aw2_step_caldata(Aw2Qmi *q, Aw2State *s) {
    if (s->bdf_type == AW2_BDF_ELF) {q->log(q->ctx, "AMETHYST WIFI: w2 caldata none (ELF board data, as ath11k)\n"); return 0;}
    if (!s->eeprom_valid || !s->eeprom_timeout) {   // W2b: icnss2 sends no caldata; the FW_READY wait decides
        q->log(q->ctx, "AMETHYST WIFI: w2 caldata none (no eeprom_read_timeout; icnss2 sends none)\n");
        return 0;
    }
    uint32_t segs = 0;
    const int rc = aw2_send_file(q, s, 0, 0, AW2_FILE_EEPROM, &segs, "caldata");
    q->log(q->ctx, "AMETHYST WIFI: w2 caldata eeprom (type 3, no data, firmware reads its OTP) rc=%d\n", rc);
    return rc;
}
// W2c (owner 2026-12-10, PLAN-wifi 37): WCN6750's firmware sends FW_INIT_DONE (0x38), the event ath11k's firmware_ready runs on
// (qmi.c ATH11K_QMI_EVENT_FW_INIT_DONE); older targets send FW_READY (0x21). Either passes; anything else is not a ready signal.
static inline int aw2_step_fw_ready(Aw2Qmi *q, Aw2State *s) {
    uint16_t which = 0; int32_t after = 0;
    int rc = q->wait_ind(q->ctx, AW2_FW_READY_MS, &which, &after);
    if (!rc && which != AW2_QMI_FW_INIT_DONE_IND && which != AW2_QMI_FW_READY_IND) rc = -74;
    s->ready_ind = rc ? 0 : which;
    if (!rc)
        q->log(q->ctx, "AMETHYST WIFI: w2 fw-ready rc=0 (%s 0x%02x, %d ms after the board data)\n",
               which == AW2_QMI_FW_INIT_DONE_IND ? "FW_INIT_DONE" : "FW_READY", which, (int)after);
    else
        q->log(q->ctx, "AMETHYST WIFI: w2 fw-ready rc=%d%s\n", rc, rc == -60 ? " (neither FW_INIT_DONE 0x38 nor FW_READY 0x21 in 10 s)" : "");
    return rc;
}

// ---- servicing after the done line: 0 healthy, else the reason
static inline int aw2_service_fault(uint32_t slave, int wlfw_present, int broken) {
    if (slave & 1u) return -5;           // fatal
    if (!(slave & 2u)) return -6;        // ready bit gone
    if (broken) return -71;
    if (!wlfw_present) return -7;        // WLFW deleted / BYE
    return 0;
}

// ---- the engine: W1's 16 steps, then W2's 11
static const char *const aw2_names[AW2_STEPS] = {"firmware", "gates", "sleepclk", "wlen", "smem", "smp2p", "ipcc", "qmp", "arc", "pas-init",
                                                 "pas-setup", "pas-load", "pas-auth", "ready", "glink", "wlfw", "vrm", "s1j", "ind-register",
                                                 "host-cap", "cap", "device-info", "cpr", "regdb", "bdf", "caldata", "fw-ready"};
typedef struct {
    void *ctx;
    int (*step[AW2_STEPS])(void *ctx);   // 0 done or negative; step 15 returns the WLFW instance (>= 0) or negative
    void (*crash)(void *ctx);
    void (*log)(void *ctx, const char *fmt, ...);
} Aw2Io;
typedef struct {int verdict, step_reached, last_rc, wlfw_instance, unknown;} Aw2Result;
static inline int aw2_run(Aw2Io *io, Aw2Result *r) {
    r->verdict = 1; r->step_reached = -1; r->last_rc = 0; r->wlfw_instance = -1; r->unknown = 0;
    for (unsigned s = 0; s < AW2_STEPS; ++s) {
        r->step_reached = (int)s;
        const int rc = io->step[s](io->ctx);
        if (s == 15 && rc >= 0) {r->wlfw_instance = rc; continue;}
        if (rc == 0) continue;
        r->last_rc = rc;
        r->verdict = AW2_VERDICT(s);
        io->log(io->ctx, "AMETHYST WIFI: w2 stop step=%u (%s) rc=%d: nothing undone, nothing retried, nothing shut down\n", s, aw2_names[s], rc);
        if (s >= AW2_FIRST_PAS) {
            if (s >= 12 && io->crash) io->crash(io->ctx);
            r->unknown = 1;
            io->log(io->ctx, "AMETHYST WIFI: w2 DSP STATE UNKNOWN (stopped at %s): left as it is; a reboot clears it\n", aw2_names[s]);
        }
        return r->verdict;
    }
    return r->verdict;
}
#endif
