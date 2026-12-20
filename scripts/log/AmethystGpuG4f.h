// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G4f (PLAN-gpu-G4f.md, section 12): mode 11, sheng-gpu-power=11. After G4e's cold start (NOT followed by a reset): one GX_BW_PERF_VOTE at
// level 1 (264 MHz, bandwidth index 1), the OOB GPU_SET request that turns GX on, status reads, and the release of the request. The GMU is left running.
// The sequence is V41's (gpb_gx_on), with the vote bounded by a clock, fault checks, a clean stop and a release.
// Host-tested by check-gpu-g4f.c and, through the real probe, check-gpu-chain.cpp.
// Device stores, 173 in all: 163 load + 4 startup doorbells (G4e), then
//   S1 GMU2HOST_INTR_CLR 0x47644 = 0xffffffff    S2 GMU2HOST_INTR_MASK 0x4764c = 0xff7fffff    S3 doorbell 0x47650 = 1 (the vote)
//   S4 0x47650 = 0x40000000 (OOB GPU_SET)        S5 0x47644 = 0x80000000 (clear the ack)       S6 0x47650 = 0x80000000 (OOB clear: release)
// On a failure only: S6 if S4 was stored, then CM3_SYSRESET = 1. Each of S1..S6 at most once, in this order (S6 only after S4).
#ifndef AMETHYST_GPU_G4F_H
#define AMETHYST_GPU_G4F_H
#include <stddef.h>
#include <stdint.h>
#include "AdrenoHfi.h"
#include "AmethystGpuG4e.h"
#include "AmethystGpuG4fBwTable.h"

#define AG4F_INTR_CLR 0x47644u
#define AG4F_INTR_INFO 0x47648u
#define AG4F_INTR_MASK 0x4764cu
#define AG4F_PWR_CLK_STATUS 0x46fa0u
#define AG4F_AO_STATUS_FATAL 0x29u
#define AG4F_CM3_FATAL 0x800000u
#define AG4F_GX_OFF_BITS 0x3u
#define AG4F_MASK_VALUE 0xff7fffffu
#define AG4F_OOB_SET 0x40000000u
#define AG4F_OOB_ACK 0x80000000u
#define AG4F_OOB_CLEAR 0x80000000u
#define AG4F_VOTE_ID 30u
#define AG4F_VOTE_HEADER 0x0050041eu     // sequence 5, 4 words, id 30
#define AG4F_VOTE_AT 212u                // queue 0 position after the four startup messages
#define AG4F_VOTE_ACK_TYPE 1u
#define AG4F_VOTE_PERF 1u                // 264 MHz, the lowest non-zero level
#define AG4F_VOTE_BW 1u                  // 2136718 kB/s, the lowest non-zero bandwidth
#define AG4F_VOTE_POLLS 1000u
#define AG4F_VOTE_TIMEOUT_US 100000u
#define AG4F_OOB_TRIES 100u
#define AG4F_SETTLE_US 100000u
#define AG4F_STORES (AG4D_PLAN_TOTAL + AG4E_RINGS + 6u)   // 173
static const uint32_t ag4f_rbbm[4] = {0x048u, 0x054u, 0x068u, 0x028u};   // RBBM_STATUS, GFX_STATUS, GFX_BR_STATUS, GBIF_HALT (GPU window)

// Is the bandwidth payload the logged one? 0, or 1 + the first differing word.
static inline unsigned ag4f_check_bandwidth(const volatile uint32_t *p) {
    for (unsigned i = 0; i < 159u; ++i) if (p[i] != ag4f_bandwidth_table[i]) return 1 + i;
    return 0;
}

// G7b, G7c (PLAN-gpu-G7.md sections 9, 12): the performance levels this build may vote, a closed table. khz, vote and dep are the HFI performance table's entry
// `perf` (G4a's log rows), bw the bandwidth-table row of the same kB/s (upstream's rule), row its three BCM words (AmethystGpuG4fBwTable.h).
struct ag4f_level {uint32_t perf, bw, khz, vote, dep, row[3];};
#define AG4F_LEVELS 3u
static const struct ag4f_level ag4f_levels[AG4F_LEVELS] = {
    {AG4F_VOTE_PERF, AG4F_VOTE_BW, 264000u, 0x00380201u, 0x0fffc2ffu, {0x60fe43f9u, 0x629b8a6eu, 0x60000004u}},
    {3u, 2u, 510000u, 0x00800403u, 0x0fffc4ffu, {0x61d8c763u, 0x64d95365u, 0x60000004u}},
    {6u, 5u, 763000u, 0x01000706u, 0x0fffc7ffu, {0x631a4c69u, 0x6824e093u, 0x60000004u}},   // G7c: the highest this build knows
};
// G8d (PLAN-gpu-G8.md section 13.27, owner decision 1): 763 MHz with bandwidth row 7 (18.6 GB/s; its BCM words are AmethystGpuG4fBwTable.h words 87-89),
// voted once by the live hold at 300 s of an amethyst-stage=g8d boot. Its own index, outside ag4f_levels: upstream's rule pairs perf 6 with
// bw 5 (check-gpu-g4f.c), so ag4f_level_for and the boot-arg levels stay as they were.
#define AG4F_RAISED 7u
static const struct ag4f_level ag4f_raised = {6u, 7u, 763000u, 0x1000706u, 0xfffc7ffu, {0x68a62298u, 0x6fffffffu, 0x60000004u}};   // vote, dep = level 6's
// G8d boot 2 (PLAN-gpu-G8.md section 13.29 B5): 895 MHz (HFI performance level 7, G4a's row "gpu7 895000k vote=01400907 dep=0fffc9ff") with the raised
// bandwidth row 7, voted once at 360 s of an amethyst-stage=g8d2 boot after the 300 s raise was acked. Its own index again; the thermal guard
// drops it to 510 MHz and returns to the raised 763 MHz entry, never to 895.
#define AG4F_CLIMB 8u
static const struct ag4f_level ag4f_climb = {7u, 7u, 895000u, 0x01400907u, 0x0fffc9ffu, {0x68a62298u, 0x6fffffffu, 0x60000004u}};   // row = the raised row 7
static inline const struct ag4f_level *ag4f_vote_level(unsigned i) {
    return i < AG4F_LEVELS ? &ag4f_levels[i] : i == AG4F_RAISED ? &ag4f_raised : i == AG4F_CLIMB ? &ag4f_climb : 0;
}
static inline const struct ag4f_level *ag4f_level_for(unsigned perf) {
    for (unsigned i = 0; i < AG4F_LEVELS; ++i) if (ag4f_levels[i].perf == perf) return &ag4f_levels[i];
    return 0;
}

struct ag4f_guard {
    struct ag4e_guard *e;               // G4e's guard (and through it G4d's): load, startup doorbells, refusal counters
    unsigned cleared, masked, vote_rung, oob_requested, ack_seen, ack_cleared, released, gx_on_seen;
    unsigned stores;                    // S1..S6 stored
    unsigned bad_vote;                  // why the vote ring was refused: 1 queue header, 2 write index, 3 packet
    const struct ag4f_level *level;     // what may be voted (level 1 unless the caller chose another)
};
static inline void ag4f_init(struct ag4f_guard *g, struct ag4e_guard *e) {*g = (struct ag4f_guard){0}; g->e = e; g->level = &ag4f_levels[0];}
// Queue 0 holds exactly the vote after the four startup messages.
static inline unsigned ag4f_check_vote(const struct ag4f_guard *g) {
    const volatile uint32_t *m = g->e->queue;
    if (!m || m[0] != 0u || m[1] != 168u || m[6] != 1u || m[7] != g->e->hfi_iova + 4096u || m[9] != AG4E_QUEUE_WORDS) return 1;
    if (m[6 + 11] != AG4F_VOTE_AT + 4u) return 2;
    const volatile uint32_t *p = m + AG4E_QUEUE_WORDS + AG4F_VOTE_AT;
    if (p[0] != AG4F_VOTE_HEADER || p[1] != AG4F_VOTE_ACK_TYPE || p[2] != g->level->perf || p[3] != g->level->bw) return 3;
    return 0;
}
// Queue 1 holds a reply to sequence 5 without a firmware error (walks the packets from the start; the queue never wraps in this stage).
static inline int ag4f_vote_acked(const struct ag4f_guard *g) {
    const volatile uint32_t *m = g->e->queue;
    const uint32_t write = m[18 + 11];
    if (write > AG4E_QUEUE_WORDS) return 0;
    for (uint32_t at = 0; at + 3u <= write;) {
        const volatile uint32_t *p = m + 2u * AG4E_QUEUE_WORDS + at;
        const uint32_t header = p[0], count = (header >> 8) & 255u;
        if (!count || count > 19u) return 0;
        if ((header & 255u) != 100u && count >= 3u && (p[1] >> 20) == 5u) return p[2] == 0u;
        at += (count + 3u) & ~3u;
    }
    return 0;
}
static inline int ag4f_refuse(struct ag4f_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    struct ag4d_guard *d = g->e->load;
    if (!d->refused) {d->first_refused_window = window; d->first_refused_offset = offset; d->first_refused_value = value;}
    ++d->refused;
    return 0;
}
// Asked before EVERY device store of mode 11. 1 = the store may reach the bus.
static inline int ag4f_allow(struct ag4f_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    struct ag4e_guard *e = g->e;
    struct ag4d_guard *d = e->load;
    const int clean = d->ready && !d->refused && !d->post_pass && !d->extra_reset;   // nothing refused, no reset asserted
    if (window == AG4D_WIN_GMU && offset == AG4E_DOORBELL) {
        if (value == 1u && e->rings < AG4E_RINGS) {
            // the second ring announces the bandwidth table: mode 11 requires it word for word, before G4e's own checks
            if (e->rings == 1u && e->queue && ag4f_check_bandwidth(e->queue + AG4E_QUEUE_WORDS + ag4e_padded(0) + 1u)) {
                e->bad_ring = 2u; e->bad_word = 200u; ++e->queue_refused;
                return ag4f_refuse(g, window, offset, value);
            }
            return ag4e_allow(e, window, offset, value);
        }
        if (value == 1u) {
            if (clean && e->rings == AG4E_RINGS && g->cleared && g->masked && !g->vote_rung) {
                g->bad_vote = ag4f_check_vote(g);
                if (!g->bad_vote) {g->vote_rung = 1; ++g->stores; return 1;}
            }
            return ag4f_refuse(g, window, offset, value);
        }
        if (value == AG4F_OOB_SET && !g->oob_requested) {
            if (clean && g->vote_rung && ag4f_vote_acked(g)) {g->oob_requested = 1; ++g->stores; return 1;}
            return ag4f_refuse(g, window, offset, value);
        }
        // The release: always allowed once the request is out, whatever else has happened (it only withdraws our own request).
        if (value == AG4F_OOB_CLEAR && g->oob_requested && !g->released) {g->released = 1; ++g->stores; return 1;}
        return ag4f_refuse(g, window, offset, value);
    }
    if (window == AG4D_WIN_GMU && offset == AG4F_INTR_CLR) {
        if (value == 0xffffffffu && clean && e->rings == AG4E_RINGS && !g->cleared) {g->cleared = 1; ++g->stores; return 1;}
        if (value == AG4F_OOB_ACK && clean && g->oob_requested && g->ack_seen && !g->ack_cleared) {g->ack_cleared = 1; ++g->stores; return 1;}
        return ag4f_refuse(g, window, offset, value);
    }
    if (window == AG4D_WIN_GMU && offset == AG4F_INTR_MASK) {
        if (value == AG4F_MASK_VALUE && clean && g->cleared && !g->masked) {g->masked = 1; ++g->stores; return 1;}
        return ag4f_refuse(g, window, offset, value);
    }
    return ag4e_allow(e, window, offset, value);   // the load, and CM3_SYSRESET = 1 as recovery
}
// Told about every read (the guard's own evidence for S5 and for the GPU-block reads).
static inline void ag4f_note_read(struct ag4f_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    if (window != AG4D_WIN_GMU) return;
    if (offset == AG4F_INTR_INFO && g->oob_requested && (value & AG4F_OOB_ACK)) g->ack_seen = 1;
    if (offset == AG4F_PWR_CLK_STATUS) g->gx_on_seen = g->oob_requested && !(value & AG4F_GX_OFF_BITS);
}
// Reads: as G4d/G4e (GMU window, RSCC 0x404); the four RBBM words of the GPU block only while the last PWR_CLK_STATUS read showed GX on.
static inline int ag4f_read_allowed(struct ag4f_guard *g, unsigned window, uint32_t offset) {
    if (window == AG4D_WIN_GPU && g->gx_on_seen)
        for (unsigned i = 0; i < 4; ++i) if (offset == ag4f_rbbm[i]) return 1;
    return ag4d_read_allowed(g->e->load, window, offset);
}
static inline unsigned ag4f_total_stores(const struct ag4f_guard *g) {return ag4e_stores(g->e) + g->stores;}

// ---- the sequence after the cold start ----
struct ag4f_io {
    void *cookie;
    int (*read32)(void *, unsigned window, uint32_t offset, uint32_t *out);   // 0 on success
    int (*write32)(void *, unsigned window, uint32_t offset, uint32_t value);  // 0 on success (the guard is inside)
    int (*barrier)(void *);
    void (*delay_us)(void *, unsigned us);
    uint64_t (*now_us)(void *);
    unsigned (*held)(void *);   // optional: run while the request is held and GX reads on, before the release; 0, or an AG4F_* failure (mode 13: G5a)
};
enum {AG4F_OK, AG4F_IO, AG4F_FAULT, AG4F_VOTE_TIMEOUT, AG4F_VOTE_ERROR, AG4F_VOTE_TRANSPORT, AG4F_NO_ACK, AG4F_GX_NOT_ON, AG4F_REFUSED};
static const char *const ag4f_fail_text[] = {"ok", "io", "fault", "vote-timeout", "vote-fw-error", "vote-transport", "no-oob-ack", "gx-not-on", "refused"};
struct ag4f_result {
    unsigned step, failed;              // step: last step started (1 clear/mask, 2 GX status, 3 vote, 4 OOB, 5 GX check, 6 RBBM, 7 release, 8 done)
    uint32_t info_before, ao_before, gx_before, wire_header, fw_error, vote_status, vote_polls, vote_us, oob_polls, info_ack;
    uint32_t gx_after, gx_later, gx_released, info_end, ao_end;
    uint32_t rbbm[4];
    unsigned rbbm_read;
    unsigned release_failed, reset_asserted, reset_verified;   // the clean stop (reset only on failure)
    uint32_t reset_readback;
};
static inline int ag4f_read(const struct ag4f_io *io, uint32_t offset, uint32_t *v) {return io->read32(io->cookie, AG4D_WIN_GMU, offset, v);}
static inline int ag4f_write(const struct ag4f_io *io, uint32_t offset, uint32_t v) {
    return io->write32(io->cookie, AG4D_WIN_GMU, offset, v) || io->barrier(io->cookie);
}
#define AG4F_AO_STATUS 0x57c14u
#define AG4F_HFI_STATUS 0x47600u
// 0 healthy; AG4F_IO; AG4F_FAULT (a fatal bit, the core in reset, or HFI ready lost).
static inline unsigned ag4f_health(const struct ag4f_io *io, uint32_t *ao_out, uint32_t *info_out) {
    uint32_t ao = 0, info = 0, reset = 0, hfi = 0;
    if (ag4f_read(io, AG4F_AO_STATUS, &ao) || ag4f_read(io, AG4F_INTR_INFO, &info) || ag4f_read(io, AG4D_SYSRESET, &reset) ||
        ag4f_read(io, AG4F_HFI_STATUS, &hfi)) return AG4F_IO;
    if (ao_out) *ao_out = ao;
    if (info_out) *info_out = info;
    return (ao & AG4F_AO_STATUS_FATAL) || (info & AG4F_CM3_FATAL) || reset != 0u || !(hfi & 1u) ? AG4F_FAULT : AG4F_OK;
}
#define AG4F_TRY(x) do {const unsigned ag4f_e = (x); if (ag4f_e) {r->failed = ag4f_e; goto stop;}} while (0)
// A store the guard refuses never reaches the bus and is an AG4F_REFUSED failure.
static inline unsigned ag4f_store(const struct ag4f_io *io, const struct ag4f_guard *g, uint32_t offset, uint32_t value) {
    const unsigned before = g->e->load->refused;
    if (!ag4f_write(io, offset, value)) return AG4F_OK;
    return g->e->load->refused != before ? AG4F_REFUSED : AG4F_IO;
}
// Runs after a successful ShengGmuColdStart on the same transport (hfi), with no reset in between. No log line in here: the caller logs afterwards.
static inline void ag4f_run(const struct ag4f_io *io, struct ag4f_guard *g, AdrenoHfi *hfi, struct ag4f_result *r) {
    *r = (struct ag4f_result){0};
    // 1: V41's interrupt clear and mask, after looking for a fault the clear would erase
    r->step = 1;
    AG4F_TRY(ag4f_health(io, &r->ao_before, &r->info_before));
    AG4F_TRY(ag4f_store(io, g, AG4F_INTR_CLR, 0xffffffffu));
    AG4F_TRY(ag4f_store(io, g, AG4F_INTR_MASK, AG4F_MASK_VALUE));
    // 2: GX before (expected off)
    r->step = 2;
    AG4F_TRY(ag4f_read(io, AG4F_PWR_CLK_STATUS, &r->gx_before) ? AG4F_IO : 0);
    // 3: the vote, bounded by polls and by the clock
    r->step = 3;
    {
        const uint32_t vote[3] = {AG4F_VOTE_ACK_TYPE, g->level->perf, g->level->bw};
        const unsigned refused = g->e->load->refused;
        const uint64_t begin = io->now_us(io->cookie);
        r->vote_status = (uint32_t)AdrenoHfiSend(hfi, AG4F_VOTE_ID, vote, 3, &r->wire_header);
        if (r->vote_status != AdrenoHfiSuccess) {r->failed = g->e->load->refused != refused ? AG4F_REFUSED : AG4F_VOTE_TRANSPORT; goto stop;}
        for (;;) {
            uint32_t out[16];
            size_t words = 0;
            AG4F_TRY(ag4f_health(io, 0, 0));
            ++r->vote_polls;
            r->vote_status = (uint32_t)AdrenoHfiPoll(hfi, out, 16, &words, &r->fw_error);
            r->vote_us = (uint32_t)(io->now_us(io->cookie) - begin);
            if (r->vote_status == AdrenoHfiSuccess) {   // a reply past the 100 ms bound does not count, as in AdrenoHfiStartupRun
                if (r->vote_us >= AG4F_VOTE_TIMEOUT_US) {r->failed = AG4F_VOTE_TIMEOUT; goto stop;}
                break;
            }
            if (r->vote_status == AdrenoHfiFirmwareError) {r->failed = AG4F_VOTE_ERROR; goto stop;}
            if (r->vote_status != AdrenoHfiEmpty) {r->failed = AG4F_VOTE_TRANSPORT; goto stop;}
            if (r->vote_polls >= AG4F_VOTE_POLLS || r->vote_us >= AG4F_VOTE_TIMEOUT_US) {r->failed = AG4F_VOTE_TIMEOUT; goto stop;}
            io->delay_us(io->cookie, 100);
        }
    }
    // 4: OOB GPU_SET, wait for the ack (Linux: 100 us apart, 10 ms), clear it
    r->step = 4;
    AG4F_TRY(ag4f_store(io, g, AG4E_DOORBELL, AG4F_OOB_SET));
    for (r->oob_polls = 1;; ++r->oob_polls) {
        AG4F_TRY(ag4f_health(io, 0, &r->info_ack));
        if (r->info_ack & AG4F_OOB_ACK) break;
        if (r->oob_polls >= AG4F_OOB_TRIES) {r->failed = AG4F_NO_ACK; goto stop;}
        io->delay_us(io->cookie, 100);
    }
    AG4F_TRY(ag4f_store(io, g, AG4F_INTR_CLR, AG4F_OOB_ACK));
    // 5: GX on? Only then is the GPU block read.
    r->step = 5;
    AG4F_TRY(ag4f_read(io, AG4F_PWR_CLK_STATUS, &r->gx_after) ? AG4F_IO : 0);
    if (r->gx_after & AG4F_GX_OFF_BITS) {r->failed = AG4F_GX_NOT_ON; goto stop;}
    r->step = 6;
    for (unsigned i = 0; i < 4; ++i) {
        AG4F_TRY(io->read32(io->cookie, AG4D_WIN_GPU, ag4f_rbbm[i], &r->rbbm[i]) ? AG4F_IO : 0);
        ++r->rbbm_read;
    }
    io->delay_us(io->cookie, AG4F_SETTLE_US);
    AG4F_TRY(ag4f_health(io, 0, 0));
    AG4F_TRY(ag4f_read(io, AG4F_PWR_CLK_STATUS, &r->gx_later) ? AG4F_IO : 0);
    if (r->gx_later & AG4F_GX_OFF_BITS) {r->failed = AG4F_GX_NOT_ON; goto stop;}
    if (io->held) AG4F_TRY(io->held(io->cookie));
    // 7: release the request; the GMU stays running. What GX does next is reported, not judged.
    r->step = 7;
    AG4F_TRY(ag4f_store(io, g, AG4E_DOORBELL, AG4F_OOB_CLEAR));
    io->delay_us(io->cookie, AG4F_SETTLE_US);
    AG4F_TRY(ag4f_health(io, &r->ao_end, &r->info_end));
    AG4F_TRY(ag4f_read(io, AG4F_PWR_CLK_STATUS, &r->gx_released) ? AG4F_IO : 0);
    r->step = 8;
    return;
stop:
    // The clean stop: withdraw the request if it is out, then hold the CM3 in reset and read it back.
    if (g->oob_requested && !g->released && ag4f_store(io, g, AG4E_DOORBELL, AG4F_OOB_CLEAR)) r->release_failed = 1;
    r->reset_asserted = !ag4f_write(io, AG4D_SYSRESET, 1);
    if (!ag4f_read(io, AG4D_SYSRESET, &r->reset_readback)) r->reset_verified = r->reset_asserted && r->reset_readback == 1u;
}
#undef AG4F_TRY

// ---- verdict (Home gate: 1 = PASS) ----
// Cold start: G4e's codes. After it: -36 vote timeout, -46 firmware error, -45 queue/transport, -47 fault, -37 I/O, -38 guard refusal,
// -49 no OOB ack, -50 GX not on, -42 STOP: a failure and the reset not verified, -44 a field or the store count differs from the plan.
static inline int ag4f_verdict(const struct ag4f_guard *g, int cold_verdict_ok, const struct ag4f_result *r) {
    const struct ag4d_guard *d = g->e->load;
    if (!cold_verdict_ok) return -44;
    if (r->failed) {
        if (!r->reset_verified) return -42;
        switch (r->failed) {
        case AG4F_IO: return -37;
        case AG4F_FAULT: return -47;
        case AG4F_VOTE_TIMEOUT: return -36;
        case AG4F_VOTE_ERROR: return -46;
        case AG4F_VOTE_TRANSPORT: return -45;
        case AG4F_NO_ACK: return -49;
        case AG4F_GX_NOT_ON: return -50;
        default: return -38;
        }
    }
    if (d->refused) return -38;
    if (r->step != 8u || !g->released || !g->ack_cleared || d->post_pass || d->extra_reset || g->e->rings != AG4E_RINGS || ag4f_total_stores(g) != AG4F_STORES) return -44;
    if (r->wire_header != AG4F_VOTE_HEADER || r->fw_error || r->rbbm_read != 4u) return -44;
    return 1;
}
// The cold start alone (before ag4f_run): everything G4e's verdict requires except the reset, which G4f does not do.
static inline int ag4f_cold_ok(const struct ag4e_guard *e, const struct ag4e_result_view *v) {
    const struct ag4d_guard *d = e->load;
    return d->ready && !d->refused && ag4d_plan_complete(d) && d->released && !d->post_pass && !d->extra_reset && e->rings == AG4E_RINGS &&
           v->load.status == 0u && v->load.phase == 7u && v->load.hash && v->load.fw_ready && v->load.hfi_ready &&
           (v->load.init_result == 0xbabefaceu || v->load.init_result == 0x100u) && v->protocol_status == 0u && v->stage == 8u && v->acked == AG4E_ACKED &&
           v->sent == AG4E_RINGS && v->health == 0u;
}
#endif
