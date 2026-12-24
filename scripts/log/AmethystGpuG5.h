// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G5-0 (PLAN-gpu-G5.md sections 2 and 14): mode 12, sheng-gpu-power=12. G4f's whole sequence (cold start, level-1 vote, OOB GPU_SET, GX on,
// release: AmethystGpuG4f.h, unchanged) and then Linux's non-legacy A8xx power-down (a6xx_gmu_shutdown at linux 734bef5): wait idle, GBIF bus halt,
// power counter off, HFI PREPARE_SLUMBER, AHB fence to allow, FALNEXT, wait CX idle, mask the GMU interrupts, hold the CM3 in reset, RSC sleep.
// Host-tested by check-gpu-g5.c and, through the real probe, check-gpu-chain.cpp.
// Slumber stores, in this order, each once (185 stores in all with G4f's 173):
//   P1..P3  GPU GBIF_HALT 0xf114 = 1, 2, 0
//   P4      CX_GMU_POWER_COUNTER_ENABLE 0x48040 = 0
//   P5      doorbell 0x47650 = 1, only over the PREPARE_SLUMBER message (id 33, bw 0, freq 0) in the queue
//   P6, P7  GMU_AO_AHB_FENCE_CTRL 0x57c40 = 0, CX_FALNEXT_INTF 0x46fb4 = 1
//   P8, P9  AO_HOST_INTERRUPT_MASK 0x57c18 = ~0, GMU2HOST_INTR_MASK 0x4764c = ~0
//   P10     CM3_SYSRESET 0x47000 = 1
//   P11,P12 RSCC_CONTROL_REQ 0x57c1c = 1, then 0
// On a failure: nothing further of the table (except that a requested RSC sleep is withdrawn, P12, as Linux does); the CM3 is held in reset.
// The only RSCC access is a read of RSC_STATUS0_DRV0 (0x10). No GX_GDSCR, GPUCC, PDC or CX_MISC access by this file.
#ifndef AMETHYST_GPU_G5_H
#define AMETHYST_GPU_G5_H
#include <stdint.h>
#include "AmethystGpuG4f.h"

#define AG5_GBIF_HALT 0xf114u
#define AG5_GBIF_HALT_ACK 0xf118u
#define AG5_RPMH_POWER_STATE 0x46fa4u
#define AG5_POWER_COUNTER_ENABLE 0x48040u
#define AG5_AHB_FENCE_CTRL 0x57c40u
#define AG5_FALNEXT 0x46fb4u
#define AG5_AO_MASK 0x57c18u
#define AG5_RSCC_CONTROL_REQ 0x57c1cu
#define AG5_CX_BUSY 0x57c30u
#define AG5_CX_BUSY_BIT (1u << 23)          // GPUBUSYIGNAHB
#define AG5_RSC_STATUS0 0x10u               // in the RSCC window
#define AG5_RSC_SLEEP_BIT (1u << 16)
#define AG5_SLUMBER_ID 33u
#define AG5_SLUMBER_HEADER 0x00600321u      // sequence 6, 3 words, id 33
#define AG5_SLUMBER_AT 216u                 // queue 0 position after the vote
#define AG5_ENTRIES 12u
#define AG5_E_DOORBELL 4u
#define AG5_E_RESET 9u
#define AG5_E_SLEEP_OFF 11u
#define AG5_STORES (AG4F_STORES + AG5_ENTRIES)   // 185
struct ag5_entry {unsigned window; uint32_t offset, value;};
static const struct ag5_entry ag5_plan[AG5_ENTRIES] = {
    {AG4D_WIN_GPU, AG5_GBIF_HALT, 1u}, {AG4D_WIN_GPU, AG5_GBIF_HALT, 2u}, {AG4D_WIN_GPU, AG5_GBIF_HALT, 0u},
    {AG4D_WIN_GMU, AG5_POWER_COUNTER_ENABLE, 0u},
    {AG4D_WIN_GMU, AG4E_DOORBELL, 1u},
    {AG4D_WIN_GMU, AG5_AHB_FENCE_CTRL, 0u}, {AG4D_WIN_GMU, AG5_FALNEXT, 1u},
    {AG4D_WIN_GMU, AG5_AO_MASK, 0xffffffffu}, {AG4D_WIN_GMU, AG4F_INTR_MASK, 0xffffffffu},
    {AG4D_WIN_GMU, AG4D_SYSRESET, 1u},
    {AG4D_WIN_GMU, AG5_RSCC_CONTROL_REQ, 1u}, {AG4D_WIN_GMU, AG5_RSCC_CONTROL_REQ, 0u},
};

struct ag5_guard {
    struct ag4f_guard *f;
    unsigned enabled;       // set by the probe only for mode 12, and only after G4f's sequence passed
    unsigned next;          // slumber entries stored
    unsigned hung;          // GR-1b: the GPU hangs (its bus halted first): CX busy is noted, not fatal, as Linux (a6xx_gmu_shutdown only logs it)
    unsigned bad_message;   // why the slumber ring was refused: 1 queue header, 2 write index, 3 packet
    unsigned revote_armed;  // G7f-2e: the probe arms exactly one doorbell for the level-1 vote at 70 C (cleared by that ring)
    unsigned revote_rung;   // G7f-2e: level-1 votes rung
    unsigned bad_revote;    // G7f-2e: why it was refused: 1 queue header, 2 write index, 3 packet, 4 level outside the table (W3 thermal guard)
    unsigned revote_level;  // W3 thermal guard: the ag4f_levels index the armed ring may vote (0 = G7f-2e's level 1; 1 = 510 MHz; 2 = 763 MHz)
};
static inline void ag5_init(struct ag5_guard *g, struct ag4f_guard *f) {*g = (struct ag5_guard){0}; g->f = f;}
// Queue 0 holds exactly PREPARE_SLUMBER after the vote.
static inline unsigned ag5_check_message(const struct ag5_guard *g) {
    const struct ag4e_guard *e = g->f->e;
    const volatile uint32_t *m = e->queue;
    if (!m || m[0] != 0u || m[1] != 168u || m[6] != 1u || m[7] != e->hfi_iova + 4096u || m[9] != AG4E_QUEUE_WORDS) return 1;
    if (m[6 + 11] != AG5_SLUMBER_AT + 4u) return 2;
    const volatile uint32_t *p = m + AG4E_QUEUE_WORDS + AG5_SLUMBER_AT;
    if (p[0] != AG5_SLUMBER_HEADER || p[1] != 0u || p[2] != 0u || p[3] != AG4E_PAD) return 3;
    return 0;
}
// G7f-2e (PLAN-gpu-G7f.md sections 46-47): the packet just published in queue 0 (ending at the write index, wrap-safe) is the level-1 vote:
// id 30 with 4 words (any sequence), ack type 1, performance level 1 (264 MHz), bandwidth level 1.
static inline unsigned ag5_check_revote(const struct ag5_guard *g) {
    const struct ag4e_guard *e = g->f->e;
    const volatile uint32_t *m = e->queue;
    if (!m || m[0] != 0u || m[1] != 168u || m[6] != 1u || m[7] != e->hfi_iova + 4096u || m[9] != AG4E_QUEUE_WORDS) return 1;
    const uint32_t write = m[6 + 11];
    if (write >= AG4E_QUEUE_WORDS) return 2;
    const volatile uint32_t *q = m + AG4E_QUEUE_WORDS;
    const uint32_t at = (write - 4u) & (AG4E_QUEUE_WORDS - 1u);
    const uint32_t w0 = q[at], w1 = q[(at + 1u) & (AG4E_QUEUE_WORDS - 1u)], w2 = q[(at + 2u) & (AG4E_QUEUE_WORDS - 1u)], w3 = q[(at + 3u) & (AG4E_QUEUE_WORDS - 1u)];
    if (g->revote_level == AG4F_RAISED)   // G8d: the raised bandwidth's packet, exactly
        return (w0 & 0xfffffu) != (AG4F_VOTE_HEADER & 0xfffffu) || w1 != AG4F_VOTE_ACK_TYPE || w2 != ag4f_raised.perf || w3 != ag4f_raised.bw ? 3 : 0;
    if (g->revote_level == AG4F_CLIMB)    // G8d boot 2: 895 MHz with bandwidth row 7, exactly
        return (w0 & 0xfffffu) != (AG4F_VOTE_HEADER & 0xfffffu) || w1 != AG4F_VOTE_ACK_TYPE || w2 != ag4f_climb.perf || w3 != ag4f_climb.bw ? 3 : 0;
    if (g->revote_level >= AG4F_LEVELS) return 4;
    const struct ag4f_level *lv = &ag4f_levels[g->revote_level];
    if ((w0 & 0xfffffu) != (AG4F_VOTE_HEADER & 0xfffffu) || w1 != AG4F_VOTE_ACK_TYPE || w2 != lv->perf || w3 != lv->bw) return 3;
    return 0;
}
// Asked before EVERY device store. Until enabled, G4f's guard alone decides.
static inline int ag5_allow(struct ag5_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    struct ag4f_guard *f = g->f;
    struct ag4d_guard *d = f->e->load;
    if (g->revote_armed && window == AG4D_WIN_GMU && offset == AG4E_DOORBELL && value == 1u) {   // G7f-2e: one armed ring, the armed level's vote only (W3: revote_level)
        g->revote_armed = 0;
        g->bad_revote = ag5_check_revote(g);
        if (!g->bad_revote) {++g->revote_rung; return 1;}
        return ag4f_refuse(f, window, offset, value);
    }
    if (!g->enabled) return ag4f_allow(f, window, offset, value);
    if (g->next < AG5_ENTRIES && f->released && !d->refused && !d->extra_reset && !d->post_pass) {   // no table entry after a recovery reset
        // The next entry; after a failed RSC sleep wait the withdrawal (P12) is the next entry anyway.
        const struct ag5_entry *e = &ag5_plan[g->next];
        if (window == e->window && offset == e->offset && value == e->value) {
            if (g->next == AG5_E_DOORBELL) {
                g->bad_message = ag5_check_message(g);
                if (g->bad_message) return ag4f_refuse(f, window, offset, value);
            }
            ++g->next;
            return 1;
        }
    }
    // Anything else: asserting reset stays possible (G4d's recovery rule); everything else is refused.
    if (window == AG4D_WIN_GMU && offset == AG4D_SYSRESET && value == 1u) return ag4d_allow(d, window, offset, value);
    return ag4f_refuse(f, window, offset, value);
}
// Reads: as G4f, plus GBIF_HALT_ACK (CX domain) while slumbering, and RSC_STATUS0 after the sleep request.
static inline int ag5_read_allowed(struct ag5_guard *g, unsigned window, uint32_t offset) {
    if (g->enabled && window == AG4D_WIN_GPU && offset == AG5_GBIF_HALT_ACK) return 1;
    if (g->enabled && window == AG4D_WIN_RSCC && offset == AG5_RSC_STATUS0 && g->next > AG5_E_RESET) return 1;
    return ag4f_read_allowed(g->f, window, offset);
}
static inline unsigned ag5_total_stores(const struct ag5_guard *g) {return ag4f_total_stores(g->f) + g->next;}

enum {AG5_OK, AG5_IO, AG5_FAULT, AG5_NOT_IDLE, AG5_NO_HALT_ACK, AG5_REPLY_TIMEOUT, AG5_REPLY_ERROR, AG5_CX_BUSY_STUCK, AG5_NO_RSC_SLEEP, AG5_GX_ON, AG5_REFUSED,
      AG5_NO_RESET};
static const char *const ag5_fail_text[] = {"ok", "io", "fault", "not-idle", "no-halt-ack", "reply-timeout", "reply-error", "cx-busy", "no-rsc-sleep", "gx-still-on",
                                            "refused", "reset-readback"};
struct ag5_result {
    unsigned step, failed;   // step: 1 idle, 2 bus halt, 3 slumber message, 4 fence + CX idle, 5 masks, 6 reset, 7 RSC sleep, 8 GX check, 9 done
    uint32_t power_state, ack1, ack2, wire_header, fw_error, reply_polls, reply_us, cx_busy, reset_readback, rsc_status, gx_after, info_end, ao_end;
    unsigned reset_asserted, reset_verified;
};
#define AG5_TRY(x) do {const unsigned ag5_e = (x); if (ag5_e) {r->failed = ag5_e; goto stop;}} while (0)
static inline unsigned ag5_store(const struct ag4f_io *io, const struct ag5_guard *g, unsigned window, uint32_t offset, uint32_t value) {
    const unsigned before = g->f->e->load->refused;
    if (!(io->write32(io->cookie, window, offset, value) || io->barrier(io->cookie))) return AG5_OK;
    return g->f->e->load->refused != before ? AG5_REFUSED : AG5_IO;
}
// Fatal bits and the core not in reset (HFI ready is not required once the firmware has been told to slumber).
static inline unsigned ag5_faults(const struct ag4f_io *io, uint32_t *ao_out, uint32_t *info_out) {
    uint32_t ao = 0, info = 0, reset = 0;
    if (ag4f_read(io, AG4F_AO_STATUS, &ao) || ag4f_read(io, AG4F_INTR_INFO, &info) || ag4f_read(io, AG4D_SYSRESET, &reset)) return AG5_IO;
    if (ao_out) *ao_out = ao;
    if (info_out) *info_out = info;
    return (ao & AG4F_AO_STATUS_FATAL) || (info & AG4F_CM3_FATAL) || reset != 0u ? AG5_FAULT : AG5_OK;
}
// Poll window/offset until (value & mask) == want: at most `tries` reads 100 us apart.
static inline unsigned ag5_poll(const struct ag4f_io *io, unsigned window, uint32_t offset, uint32_t mask, uint32_t want, unsigned tries, uint32_t *last, unsigned timeout_code) {
    for (unsigned i = 0; i < tries; ++i) {
        if (io->read32(io->cookie, window, offset, last)) return AG5_IO;
        if ((*last & mask) == want) return AG5_OK;
        io->delay_us(io->cookie, 100);
    }
    return timeout_code;
}
// Runs after a passed ag4f_run with the guard enabled. No log line in here.
static inline void ag5_slumber(const struct ag4f_io *io, struct ag5_guard *g, AdrenoHfi *hfi, struct ag5_result *r) {
    *r = (struct ag5_result){0};
    r->step = 1;
    AG5_TRY(ag5_faults(io, 0, 0));
    AG5_TRY(ag5_poll(io, AG4D_WIN_GMU, AG5_RPMH_POWER_STATE, 0xffffffffu, 0u, 1000, &r->power_state, AG5_NOT_IDLE));
    r->step = 2;   // a8xx_bus_clear_pending_transactions(gx_off = false)
    AG5_TRY(ag5_store(io, g, AG4D_WIN_GPU, AG5_GBIF_HALT, 1u));
    AG5_TRY(ag5_poll(io, AG4D_WIN_GPU, AG5_GBIF_HALT_ACK, 1u, 1u, 100, &r->ack1, AG5_NO_HALT_ACK));
    AG5_TRY(ag5_store(io, g, AG4D_WIN_GPU, AG5_GBIF_HALT, 2u));
    AG5_TRY(ag5_poll(io, AG4D_WIN_GPU, AG5_GBIF_HALT_ACK, 2u, 2u, 100, &r->ack2, AG5_NO_HALT_ACK));
    AG5_TRY(ag5_store(io, g, AG4D_WIN_GPU, AG5_GBIF_HALT, 0u));
    r->step = 3;
    AG5_TRY(ag5_store(io, g, AG4D_WIN_GMU, AG5_POWER_COUNTER_ENABLE, 0u));
    {
        const uint32_t msg[2] = {0u, 0u};   // bw, freq
        const unsigned refused = g->f->e->load->refused;
        const uint64_t begin = io->now_us(io->cookie);
        const AdrenoHfiStatus sent = AdrenoHfiSend(hfi, AG5_SLUMBER_ID, msg, 2, &r->wire_header);
        if (sent != AdrenoHfiSuccess) {r->failed = g->f->e->load->refused != refused ? AG5_REFUSED : AG5_REPLY_ERROR; goto stop;}
        for (;;) {
            uint32_t out[16];
            size_t words = 0;
            AG5_TRY(ag5_faults(io, 0, 0));
            ++r->reply_polls;
            const AdrenoHfiStatus got = AdrenoHfiPoll(hfi, out, 16, &words, &r->fw_error);
            r->reply_us = (uint32_t)(io->now_us(io->cookie) - begin);
            if (got == AdrenoHfiSuccess) {
                if (r->reply_us >= AG4F_VOTE_TIMEOUT_US) {r->failed = AG5_REPLY_TIMEOUT; goto stop;}
                break;
            }
            if (got != AdrenoHfiEmpty) {r->failed = AG5_REPLY_ERROR; goto stop;}
            if (r->reply_polls >= AG4F_VOTE_POLLS || r->reply_us >= AG4F_VOTE_TIMEOUT_US) {r->failed = AG5_REPLY_TIMEOUT; goto stop;}
            io->delay_us(io->cookie, 100);
        }
    }
    r->step = 4;
    AG5_TRY(ag5_store(io, g, AG4D_WIN_GMU, AG5_AHB_FENCE_CTRL, 0u));
    AG5_TRY(ag5_store(io, g, AG4D_WIN_GMU, AG5_FALNEXT, 1u));
    {
        const unsigned busy = ag5_poll(io, AG4D_WIN_GMU, AG5_CX_BUSY, AG5_CX_BUSY_BIT, 0u, 100, &r->cx_busy, AG5_CX_BUSY_STUCK);
        if (!(busy == AG5_CX_BUSY_STUCK && g->hung)) AG5_TRY(busy);
    }
    r->step = 5;
    AG5_TRY(ag5_store(io, g, AG4D_WIN_GMU, AG5_AO_MASK, 0xffffffffu));
    AG5_TRY(ag5_store(io, g, AG4D_WIN_GMU, AG4F_INTR_MASK, 0xffffffffu));
    r->step = 6;
    AG5_TRY(ag5_store(io, g, AG4D_WIN_GMU, AG4D_SYSRESET, 1u));
    AG5_TRY(ag4f_read(io, AG4D_SYSRESET, &r->reset_readback) ? AG5_IO : 0);
    r->reset_asserted = 1;
    r->reset_verified = r->reset_readback == 1u;
    if (!r->reset_verified) {r->failed = AG5_NO_RESET; return;}
    r->step = 7;   // a6xx_rpmh_stop: request, wait, withdraw the request (also after a timeout, as Linux)
    AG5_TRY(ag5_store(io, g, AG4D_WIN_GMU, AG5_RSCC_CONTROL_REQ, 1u));
    {
        const unsigned waited = ag5_poll(io, AG4D_WIN_RSCC, AG5_RSC_STATUS0, AG5_RSC_SLEEP_BIT, AG5_RSC_SLEEP_BIT, 100, &r->rsc_status, AG5_NO_RSC_SLEEP);
        const unsigned off = ag5_store(io, g, AG4D_WIN_GMU, AG5_RSCC_CONTROL_REQ, 0u);
        if (waited || off) {r->failed = waited ? waited : off; return;}   // the core is already held in reset
    }
    r->step = 8;
    io->delay_us(io->cookie, AG4F_SETTLE_US);
    (void)ag4f_read(io, AG4F_AO_STATUS, &r->ao_end);
    (void)ag4f_read(io, AG4F_INTR_INFO, &r->info_end);
    AG5_TRY(ag4f_read(io, AG4F_PWR_CLK_STATUS, &r->gx_after) ? AG5_IO : 0);
    if ((r->gx_after & AG4F_GX_OFF_BITS) != AG4F_GX_OFF_BITS) {r->failed = AG5_GX_ON; return;}
    r->step = 9;
    return;
stop:
    if (!r->reset_asserted) {
        r->reset_asserted = !(io->write32(io->cookie, AG4D_WIN_GMU, AG4D_SYSRESET, 1u) || io->barrier(io->cookie));
        if (!ag4f_read(io, AG4D_SYSRESET, &r->reset_readback)) r->reset_verified = r->reset_asserted && r->reset_readback == 1u;
    }
}
#undef AG5_TRY
// ---- verdict (Home gate: 1 = PASS), after G4f's own verdict was 1 ----
// -51 GMU not idle, -52 no bus-halt ack, -53 slumber reply timeout, -54 firmware error / queue, -55 CX stays busy, -56 no RSC sleep, -57 GX still on,
// -47 fault, -37 I/O, -38 refused, -42 STOP: reset not verified, -44 a field or the store count differs.
static inline int ag5_verdict(const struct ag5_guard *g, const struct ag5_result *r) {
    if (r->failed) {
        if (!r->reset_verified) return -42;
        static const int code[] = {0, -37, -47, -51, -52, -53, -54, -55, -56, -57, -38, -42};
        return code[r->failed];
    }
    if (g->f->e->load->refused) return -38;
    if (r->step != 9u || g->next != AG5_ENTRIES || g->f->e->load->extra_reset || ag5_total_stores(g) != AG5_STORES) return -44;
    if (r->wire_header != AG5_SLUMBER_HEADER || r->fw_error || !r->reset_verified) return -44;
    return 1;
}
#endif
