// SPDX-License-Identifier: BSD-2-Clause-Patent
// Wi-Fi W0a constants and pure decoders (PLAN-wifi.md section 21), shared by AmethystWifiW0.cpp and the host test check-wifi-w0.c.
// Addresses: PLAN-wifi.md section 14.1 (XM volcano DT, UEFI map, asteroids 699a7b7), the same windows touch/GPU stages already map.
#ifndef AMETHYST_WIFI_W0_H
#define AMETHYST_WIFI_W0_H
#include <stddef.h>
#include <stdint.h>
#if defined(KERNEL)
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif

#define AW0_DELAY_MS 60000u
#define AW0_SMEM_BASE 0x81d00000ull
#define AW0_SMEM_BYTES 0x200000u
#define AW0_HOST_APPS 0u
#define AW0_HOST_WPSS 13u
#define AW0_HOST_GLOBAL 0xfffeu
#define AW0_TOC_MAGIC 0x434f5424u    /* "$TOC" */
#define AW0_PART_MAGIC 0x54525024u   /* "$PRT" */
#define AW0_SMP2P_MAGIC 0x504d5324u  /* "$SMP" */
#define AW0_CMD_DB_BASE 0x81c60000ull
#define AW0_CMD_DB_BYTES 0x20000u
#define AW0_AOSS_BASE 0x0c300000ull
#define AW0_SMMU_BASE 0x15000000ull
#define AW0_SMMU_BYTES 0xd0000u
#define AW0_TLMM_BASE 0x0f100000ull
#define AW0_SPMI_CORE 0x0c400000ull
#define AW0_SPMI_OBSERVER 0x0c440000ull
#define AW0_SPMI_CNFG 0x0c42d000ull      /* ownership table: cnfg + 4*apid, bits 2:0 = the EE allowed to write */
// W0b firmware: Android mounts /dev/block/sde6 (LUN 4, GPT entry 6) vfat at /vendor/firmware_mnt (owner's listing, PLAN-wifi.md 23)
#define AW0_FW_LUN 4u
#define AW0_FW_GPT_INDEX 5u
#define AW0_FW_DIR "image/qca6750"
#define AW0_FW_BOUNCE (128u * 1024u)
#define AW0_FW_MAX_CMDS 20000u            /* UFS read commands for the whole firmware part */
#define AW0_FW_MAX_NS (90ull * 1000000000ull)

// cmd-db names (8 characters or fewer): the WPSS proxy ARCs (cx/mx, TURBO), xo, the controls asteroids used, and the icnss2 SMPS rails.
static const char *const aw0_rails[] = {"cx.lvl", "mx.lvl", "xo.lvl", "lcx.lvl", "lmx.lvl", "smpb1", "smpb2", "smpb3", "smpj1"};
#define AW0_RAIL_COUNT (sizeof aw0_rails / sizeof aw0_rails[0])

// The two N3b pins: PMIC5 GPIO peripherals by ppid = SID << 8 | peripheral.
typedef struct {const char *name; unsigned ppid;} AW0Pin;
static const AW0Pin aw0_pins[] = {{"sleepclk(pmk8550-gpio5)", 0x0bc}, {"s1j-en(pmr735b-gpio1)", 0x588}};
#define AW0_PIN_COUNT (sizeof aw0_pins / sizeof aw0_pins[0])
static const unsigned aw0_pin_regs[6] = {0x08, 0x40, 0x41, 0x42, 0x44, 0x46};

// SMEM read halves of asteroids 699a7b7 package/QcomSmem.c (qcom_smem_partition, walk_uncached, qcom_smem_find), over a 32-bit read
// callback so the same code runs on the read-only device window and on the host test's synthetic table. No allocation, no write.
typedef uint32_t (*aw0_rd_fn)(void *ctx, uint32_t offset);
typedef struct {uint32_t offset, size, cacheline;} AW0Part;
static inline int aw0_fits(uint64_t at, uint64_t len, uint64_t size) {return at <= size && len <= size - at;}
// 0 ok, -1 no table, -2 no such partition, -3 bad partition
static inline int aw0_smem_partition(void *c, aw0_rd_fn rd, uint32_t size, uint16_t host, uint16_t remote, AW0Part *out, uint32_t *toc_count) {
    if (size < 0x2000 || (size & 0xfff)) return -1;
    const uint32_t toc = size - 0x1000;
    if (rd(c, toc) != AW0_TOC_MAGIC || rd(c, toc + 4) != 1) return -1;
    const uint32_t count = rd(c, toc + 8);
    if (toc_count) *toc_count = count;
    if (count > (0x1000 - 32) / 48) return -1;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t e = toc + 32 + i * 48, offset = rd(c, e), psize = rd(c, e + 4), hosts = rd(c, e + 12), cl = rd(c, e + 16);
        const uint16_t h0 = (uint16_t)hosts, h1 = (uint16_t)(hosts >> 16);
        if (!offset || !psize || !((h0 == host && h1 == remote) || (h0 == remote && h1 == host))) continue;
        if (!aw0_fits(offset, psize, toc) || psize < 64 || (offset & 7) || (cl & (cl - 1))) return -3;
        if (rd(c, offset) != AW0_PART_MAGIC || rd(c, offset + 4) != hosts || rd(c, offset + 8) != psize) return -3;
        const uint32_t fu = rd(c, offset + 12), fc = rd(c, offset + 16);
        if (fu < 32 || fu > fc || fc > psize) return -3;
        out->offset = offset; out->size = psize; out->cacheline = cl ? cl : 8u;
        return 0;
    }
    return -2;
}
// 0 found (*off from the SMEM base, *bytes), -7 missing, -4 corrupt
static inline int aw0_smem_find(void *c, aw0_rd_fn rd, const AW0Part *p, uint16_t item, uint32_t *off, uint32_t *bytes_out) {
    const uint32_t end = rd(c, p->offset + 12);
    uint32_t at = 32;
    while (at < end) {
        if (!aw0_fits(at, 16, end)) return -4;
        const uint32_t w0 = rd(c, p->offset + at), bytes = rd(c, p->offset + at + 4), pads = rd(c, p->offset + at + 8);
        if ((w0 & 0xffff) != 0xa5a5u || (uint64_t)at + 16 + (pads >> 16) + bytes > end) return -4;
        if ((w0 >> 16) == item) {
            if ((pads & 0xffff) > bytes) return -4;
            *off = p->offset + at + 16 + (pads >> 16); *bytes_out = bytes - (pads & 0xffff); return 0;
        }
        at += 16 + (pads >> 16) + bytes;
    }
    if (at != end) return -4;
    const uint32_t header = (16 + p->cacheline - 1) & ~(p->cacheline - 1), last = rd(c, p->offset + 16);
    if (p->size < header) return -4;
    uint32_t e = p->size - header;
    for (unsigned guard = 0; e > last && guard < 4096; ++guard) {
        const uint32_t w0 = rd(c, p->offset + e), bytes = rd(c, p->offset + e + 4), pads = rd(c, p->offset + e + 8);
        if ((w0 & 0xffff) != 0xa5a5u || bytes > e || (pads & 0xffff) > bytes) return -4;
        if ((w0 >> 16) == item) {*off = p->offset + e - bytes; *bytes_out = bytes - (pads & 0xffff); return 0;}
        if (e < bytes + header) return -4;
        e -= bytes + header;
    }
    return -7;
}

// SMMUv2 SMR: valid bit 31, mask 30:16, id 15:0 (as the touch snapshot's surveySmmu).
static inline int aw0_smr_matches(uint32_t smr, unsigned stream) {
    if (!(smr & 0x80000000u)) return 0;
    const unsigned mask = (smr >> 16) & 0x7fff;
    return ((smr ^ stream) & 0xffffu & ~mask) == 0;
}

// WPSS SMP2P "slave-kernel" in-bits (Linux qcom_q6v5): 0 fatal, 1 ready, 2 handover, 3 stop-ack.
static inline const char *aw0_slave_kernel_text(uint32_t v) {
    static char buf[64];
    snprintf(buf, sizeof buf, " (fatal=%u ready=%u handover=%u stopack=%u)", (unsigned)(v & 1), (unsigned)((v >> 1) & 1),
             (unsigned)((v >> 2) & 1), (unsigned)((v >> 3) & 1));
    return buf;
}

// TLMM pin: config pull 1:0, function 5:2, drive 8:6, output enable 9; in/out bit 0 input level, bit 1 output level.
static inline const char *aw0_tlmm_text(uint32_t cfg, uint32_t io) {
    static char buf[64];
    snprintf(buf, sizeof buf, "func=%u oe=%u pull=%u in=%u out=%u", (unsigned)((cfg >> 2) & 15), (unsigned)((cfg >> 9) & 1), (unsigned)(cfg & 3),
             (unsigned)(io & 1), (unsigned)((io >> 1) & 1));
    return buf;
}

// PMIC5 GPIO registers read in aw0_pin_regs order: 0x08 status, 0x40 mode (1:0: 0 input, 1 output, 2 in/out), 0x41 voltage source,
// 0x42 pull (5 none), 0x44 output source (3:0 function: 0 normal, 2 func1; bit 7 level for normal), 0x46 enable (bit 7).
static inline void aw0_pin_text(const uint8_t v[6], char *out, size_t cap) {
    static const char *const modes[4] = {"input", "output", "in/out", "mode3"};
    snprintf(out, cap, "en=%u %s func=%u level=%u pull=%u vin=%u", (unsigned)(v[5] >> 7), modes[v[1] & 3], (unsigned)(v[4] & 15),
             (unsigned)(v[4] >> 7), (unsigned)v[3], (unsigned)v[2]);
}
#endif
