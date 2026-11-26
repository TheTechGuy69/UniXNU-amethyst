// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G4e (PLAN-gpu-G4e.md): mode 10, sheng-gpu-power=10. One ShengGmuColdStart: G4d's 163-store firmware load (AmethystGpuG4d.h, unchanged)
// followed by the four HFI startup commands, then the reset reassert. Pure functions, host-tested by check-gpu-g4e.c. It contains mode 9's hardware work
// instead of calling mode 9's stage: HFI_CTRL_STATUS stays set after a reset (G4d log), so a second load in the same boot is refused.
// Device stores, 168 in all: the 163 of G4d's plan; 4 x HOST2GMU_INTR_SET (GMU window 0x47650) = 1, the doorbell; CM3_SYSRESET (0x47000) = 1 once.
// The doorbell's value is always 1, so ag4e_allow checks WHAT IT ANNOUNCES: before ring N it reads the host->GMU queue from RAM and requires exactly
// message N (header, write index, padding, and the payload rules of ag4e_check_message).
// No GX vote, no OOB request, no interrupt clear or mask.
#ifndef AMETHYST_GPU_G4E_H
#define AMETHYST_GPU_G4E_H
#include <stddef.h>
#include <stdint.h>
#include "AmethystGpuG4d.h"

#define AG4E_DOORBELL 0x47650u
#define AG4E_RINGS 4u
#define AG4E_STORES (AG4D_PLAN_TOTAL + AG4E_RINGS + 1u)   // 168
#define AG4E_ACKED 0xc6u                                  // AdrenoHfiStartup stages 1, 2, 6, 7
#define AG4E_MAX_WORDS 159u
#define AG4E_QUEUE_WORDS 1024u
#define AG4E_PAD 0xfafafafau
#define AG4E_CN0 0x50030u                                 // the command DB's CN0 address (G4a log)

static const unsigned ag4e_id[AG4E_RINGS] = {15u, 3u, 14u, 10u};      // TABLE (GPU_PERF), BW_VOTE_TBL, CORE_FW_START, START
static const unsigned ag4e_words[AG4E_RINGS] = {42u, 159u, 1u, 0u};   // payload words
static const char *const ag4e_name[AG4E_RINGS] = {"perf-table", "bandwidth-table", "core-start", "start"};
// The packet header AdrenoHfiSend writes for message n (0..3): sequence n + 1, size = payload + 1, id.
static inline uint32_t ag4e_header(unsigned n) {return ((n + 1u) << 20) | ((ag4e_words[n] + 1u) << 8) | ag4e_id[n];}
static inline unsigned ag4e_padded(unsigned n) {return (ag4e_words[n] + 1u + 3u) & ~3u;}   // 44, 160, 4, 4

// The performance table the G4a log read from this phone's command DB (g4a hfi rows).
static const uint32_t ag4e_gpu_vote[10] = {0x00000000u, 0x00380201u, 0x00400302u, 0x00800403u, 0x00c00504u, 0x00e00605u, 0x01000706u, 0x01400907u, 0x01800b08u, 0x01a00d09u};
static const uint32_t ag4e_gpu_dep[10] = {0xffffffffu, 0x0fffc2ffu, 0x0fffc3ffu, 0x0fffc4ffu, 0x0fffc5ffu, 0x0fffc6ffu, 0x0fffc7ffu, 0x0fffc9ffu, 0x0fffcbffu, 0x0fffcdffu};
static const uint32_t ag4e_gpu_khz[10] = {0u, 264000u, 362000u, 510000u, 644000u, 688000u, 763000u, 895000u, 960000u, 1050000u};
static const uint32_t ag4e_gmu_vote[3] = {0x00000000u, 0x00400302u, 0x00800403u};
static const uint32_t ag4e_gmu_khz[3] = {0u, 350000u, 650000u};

// Payload rules of message n. Returns 0, or 1 + the index of the first word that breaks a rule.
// 0 (performance) and 2/3 are exact. 1 (bandwidth): the DDR BCM addresses and the BCM 0/1 vote values come from command-DB data that has never been
// logged on this phone, so they are checked by structure only (what AdrenoHfiBuildBandwidth with sheng_bcm_policy can produce); everything else is exact.
static inline unsigned ag4e_check_message(unsigned n, const uint32_t *p) {
    if (n == 0) {
        const uint32_t head[4] = {0u, 1u, 10u, 3u};
        for (unsigned i = 0; i < 4; ++i) if (p[i] != head[i]) return 1 + i;
        for (unsigned i = 0; i < 10; ++i) {
            if (p[4 + 3 * i] != ag4e_gpu_vote[i]) return 5 + 3 * i;
            if (p[5 + 3 * i] != ag4e_gpu_dep[i]) return 6 + 3 * i;
            if (p[6 + 3 * i] != ag4e_gpu_khz[i]) return 7 + 3 * i;
        }
        if (p[34] != 3u) return 35;
        if (p[35] != 2u) return 36;
        for (unsigned i = 0; i < 3; ++i) {
            if (p[36 + 2 * i] != ag4e_gmu_vote[i]) return 37 + 2 * i;
            if (p[37 + 2 * i] != ag4e_gmu_khz[i]) return 38 + 2 * i;
        }
        return 0;
    }
    if (n == 1) {
        // counts: 8 bandwidths, 1 CNOC command, 3 DDR commands; CNOC waits; DDR wait mask = the commit bits, the last command always commits
        if (p[0] != 8u) return 1;
        if (p[1] != 1u) return 2;
        if (p[2] != 3u) return 3;
        if (p[3] != 1u) return 4;
        if (!(p[4] & 4u) || (p[4] & ~7u)) return 5;
        if (p[5] != AG4E_CN0) return 6;
        for (unsigned i = 6; i < 11; ++i) if (p[i]) return 1 + i;
        for (unsigned i = 0; i < 12; ++i) if (p[11 + i] != (i == 0 ? 0x40000000u : i == 6 ? 0x60000001u : 0u)) return 12 + i;
        for (unsigned i = 0; i < 3; ++i) {   // DDR addresses: set, word aligned, distinct, not CN0
            const uint32_t a = p[23 + i];
            if (!a || (a & 3u) || a == AG4E_CN0) return 24 + i;
            for (unsigned j = 0; j < i; ++j) if (a == p[23 + j]) return 24 + i;
        }
        for (unsigned i = 26; i < 31; ++i) if (p[i]) return 1 + i;
        for (unsigned row = 0; row < 16; ++row)
            for (unsigned col = 0; col < 8; ++col) {
                const unsigned at = 31 + 8 * row + col;
                const uint32_t d = p[at];
                if (row >= 8 || col >= 3) {if (d) return 1 + at; continue;}
                const uint32_t commit = (p[4] >> col) & 1u ? 0x40000000u : 0u;
                if (row == 0) {if (d != commit) return 1 + at; continue;}                       // bandwidth 0: no vote
                if (col == 2) {if (d != (commit | 0x20000000u | 4u)) return 1 + at; continue;}  // ACV: perfmode 4 on every nonzero bandwidth
                const uint32_t x = d & 0x3fffu, y = (d >> 14) & 0x3fffu;
                if ((d & 0xf0000000u) != (commit | 0x20000000u) || !x || x != y) return 1 + at;
                if (row > 1 && x < (p[at - 8] & 0x3fffu)) return 1 + at;                         // never falling with the bandwidth
            }
        return 0;
    }
    if (n == 2) return p[0] ? 1 : 0;
    return 0;   // 3: no payload
}

struct ag4e_guard {
    struct ag4d_guard *load;            // G4d's guard: the 163-store plan, the reassert and recovery stores, the refusal counters
    const volatile uint32_t *queue;     // the CPU view of the 16 KiB HFI payload
    uint32_t hfi_iova;
    unsigned rings;                     // doorbells allowed so far
    unsigned queue_refused;             // a ring whose queue content broke a rule (also counted in load->refused)
    unsigned bad_ring, bad_word;        // the first such ring (1-based) and rule: 1 queue header, 2 write index, 3 packet header, 4 padding, 100 + payload rule
    uint32_t packet[AG4E_RINGS][AG4E_MAX_WORDS + 1u];   // what each ring announced: header and payload, copied for the log
};
static inline void ag4e_init(struct ag4e_guard *g, struct ag4d_guard *load, const volatile uint32_t *queue, uint32_t hfi_iova) {
    *g = (struct ag4e_guard){0};
    g->load = load; g->queue = queue; g->hfi_iova = hfi_iova;
}
// Checks that queue 0 holds exactly message n at the place the n earlier messages leave, and copies it. 0 = good.
static inline unsigned ag4e_check_queue(struct ag4e_guard *g, unsigned n) {
    const volatile uint32_t *m = g->queue;
    if (!m) return 1;
    const volatile uint32_t *q = m + 6;   // queue 0's header
    if (m[0] != 0u || m[1] != 168u || m[2] != 6u || m[3] != 12u || m[4] != 3u || m[5] != 3u) return 1;
    if (q[0] != 1u || q[1] != g->hfi_iova + 4096u || q[3] != AG4E_QUEUE_WORDS) return 1;
    unsigned at = 0;
    for (unsigned i = 0; i < n; ++i) at += ag4e_padded(i);
    if (q[11] != at + ag4e_padded(n)) return 2;
    const volatile uint32_t *data = m + AG4E_QUEUE_WORDS + at;
    uint32_t *copy = g->packet[n];
    for (unsigned i = 0; i <= ag4e_words[n]; ++i) copy[i] = data[i];
    if (copy[0] != ag4e_header(n)) return 3;
    for (unsigned i = ag4e_words[n] + 1u; i < ag4e_padded(n); ++i) if (data[i] != AG4E_PAD) return 4;
    const unsigned rule = ag4e_check_message(n, copy + 1);
    return rule ? 100u + rule : 0u;
}
// Asked before EVERY device store of mode 10. 1 = the store may reach the bus; 0 = refused (counted in load->refused).
static inline int ag4e_allow(struct ag4e_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    struct ag4d_guard *d = g->load;
    if (window != AG4D_WIN_GMU || offset != AG4E_DOORBELL) return ag4d_allow(d, window, offset, value);
    // The doorbell: value 1, only after the whole load plan, never after a reset assert, four times at most, and only over the right message.
    if (d->ready && value == 1u && ag4d_plan_complete(d) && !d->post_pass && !d->extra_reset && !d->refused && g->rings < AG4E_RINGS) {
        const unsigned bad = ag4e_check_queue(g, g->rings);
        if (!bad) {++g->rings; return 1;}
        if (!g->queue_refused) {g->bad_ring = g->rings + 1u; g->bad_word = bad;}
        ++g->queue_refused;
    }
    if (!d->refused) {d->first_refused_window = window; d->first_refused_offset = offset; d->first_refused_value = value;}
    ++d->refused;
    return 0;
}
static inline unsigned ag4e_stores(const struct ag4e_guard *g) {return g->load->stores + g->rings;}

// ---- verdict (Home gate: 1 = PASS) ----
// Load: G4d's codes (-30 .. -41). -36 also an HFI command timeout. -42 STOP: a failure after stores and the reset could not be verified.
// -43 STOP: the protocol passed but the reset reassert or its read-back failed. -44 passed but a result field or store count differs from the plan.
// -45 HFI queue/transport error. -46 the firmware replied with an error. -47 the health check failed during the protocol (reset, HFI ready or a fault bit).
// protocol_status: AdrenoHfiStartupStatus (0 ok, 1 invalid = not attempted); transport: AdrenoHfiStatus (7 = firmware error).
struct ag4e_result_view {struct ag4d_result_view load; unsigned protocol_status, protocol_tried, transport, stage, acked, sent, health;};
static inline int ag4e_verdict(const struct ag4e_guard *g, const struct ag4e_result_view *r, unsigned reassert_verified) {
    const struct ag4d_guard *d = g->load;
    if (!d->ready) return -30;
    if (r->load.status != 0 && d->stores > 0 && !r->load.reset_verified) return -42;
    if (d->refused) return -38;
    if (r->load.status != 0) {
        if (!r->protocol_tried) return ag4d_verdict(d, &r->load, 0);
        if (r->protocol_status == 6u) return -36;      // timeout
        if (r->protocol_status == 7u) return -47;      // platform fault
        if (r->protocol_status == 4u || r->protocol_status == 5u) return -41;   // clock, wait
        if (r->protocol_status == 8u && r->transport == 7u) return -46;
        return -45;
    }
    if (!reassert_verified) return -43;
    if (!ag4d_plan_complete(d) || !d->released || !d->post_pass || d->extra_reset != 0u || g->rings != AG4E_RINGS || ag4e_stores(g) != AG4E_STORES) return -44;
    if (r->load.phase != 7u || !r->load.hash || !r->load.fw_ready || !r->load.hfi_ready) return -44;
    if (r->load.init_result != 0xbabefaceu && r->load.init_result != 0x100u) return -44;
    if (r->protocol_status != 0u || r->stage != 8u || r->acked != AG4E_ACKED || r->sent != AG4E_RINGS || r->health != 0u) return -44;
    return 1;
}
#endif
