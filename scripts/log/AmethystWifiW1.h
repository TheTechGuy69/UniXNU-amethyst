// SPDX-License-Identifier: BSD-2-Clause-Patent
// W1 (PLAN-wifi.md sections 29-30): the step engine and the pure gates of the WPSS bring-up, plain C so check-wifi-w1.c drives the same
// order, gates and stop rule the kernel runs (AmethystWifiW1.cpp supplies the step callbacks). Order: asteroids 699a7b7 WpssProbe.cpp
// start()/startGlink(), with the read-only work first (owner: pins + SHA-256 before any PAS call):
//   0 firmware   wpss.b00..bNN + wpss.mdt read once from image/qca6750, every file's size and SHA-256 equal to its pin (no write anywhere)
//   1 gates      read-only: the carveout 0x9bb00000 + 0x1900000 outside XNU's managed memory (gPhysBase..+gPhysSize), the windows
//                mapped, the APPS-WPSS SMEM partition, 617 not showing a running WPSS, cx.lvl/mx.lvl and level 384 in cmd-db, the AOSS
//                magic, the image parsed and its metadata copied into a contiguous page (all before the first write)
//   2 sleepclk   PMK8550 GPIO5: N3b's 5 writes, kept (W1-1)          3 wlen   TLMM 44 high
//   4 smem       616 allocated under TCSR mutex 3 (617 must not show a running WPSS)
//   5 smp2p      the 4 out entries                                    6 ipcc   receive enables (24,0) (24,2), the SMP2P kick
//   7 qmp        AOSS load_state wpss on                              8 arc    cx.lvl + mx.lvl at 384 through RSC TCS 1
//   9 pas-init   10 pas-setup   11 pas-load (segments into the carveout)   12 pas-auth
//   13 ready (<= 5 s)   14 glink (IPCRTR up, <= 10 s)   15 wlfw (service 69 announced, <= 10 s)   16 watch (60 s: fatal bit, 617)
// Stop rule (decision 7, owner W1): a failing step stops the run; nothing is undone, nothing is retried, nothing is shut down. This
// interface has no shutdown, un-vote or load_state-off callback, and the SCM table below holds no PAS shutdown. A failure at or after
// step 9 (the secure world holds state) logs DSP STATE UNKNOWN; from step 12 on the crash reason is read (read-only) first.
#ifndef AMETHYST_WIFI_W1_H
#define AMETHYST_WIFI_W1_H
#include <stdint.h>

#define AW1_STEPS 17u
#define AW1_FIRST_PAS 9u
#define AW1_READY_MS 5000u
#define AW1_GLINK_MS 10000u
#define AW1_WLFW_MS 10000u
#define AW1_WATCH_S 60u
#define AW1_VERDICT(step) (-400 - (int)(step))

// ---- addresses (PLAN-wifi.md 14.1 / 29.1; asteroids WpssProbe.cpp, AdspProbe.cpp)
#define AW1_CARVEOUT 0x9bb00000ull
#define AW1_CARVEOUT_BYTES 0x1900000ull
#define AW1_PAS 6u
#define AW1_REMOTE_PID 13u
#define AW1_ITEM_OUT 616u
#define AW1_ITEM_IN 617u
#define AW1_ITEM_GLINK_DESC 478u
#define AW1_ITEM_GLINK_TX 479u
#define AW1_ITEM_GLINK_RX 480u
#define AW1_ITEM_CRASH 626u
#define AW1_GLINK_FIFO 0x4000u
#define AW1_SMEM 0x81d00000ull
#define AW1_SMEM_BYTES 0x200000u
#define AW1_MUTEX 0x01f43000ull
#define AW1_IPCC 0x00405000ull
#define AW1_IPCC_CLIENT_WPSS 24u
#define AW1_SIGNAL_GLINK 0u
#define AW1_SIGNAL_SMP2P 2u
#define AW1_AOSS 0x0c300000ull
#define AW1_AOSS_BYTES 0x400u
#define AW1_RSC 0x17a20000ull
#define AW1_RSC_TCS_OFFSET 0xd00u
#define AW1_TCS 1u
#define AW1_LEVEL 384u
#define AW1_TLMM_PIN44 0x0f12c000ull
#define AW1_WLFW 69u
#define AW1_FATAL (1u << 0)
#define AW1_READY (1u << 1)
#define AW1_HANDOVER (1u << 2)

// ---- the SCM calls W1 may make: exactly three function ids, PAS 6 only. No shutdown (0x42000206) exists in this table, and the kernel
// glue builds x0 only from it (object proof: the constant 0x42000206 does not occur in the W1 object).
enum {AW1_SCM_INIT = 0, AW1_SCM_SETUP = 1, AW1_SCM_AUTH = 2, AW1_SCM_COUNT = 3};
static const uint32_t aw1_scm_fn[AW1_SCM_COUNT] = {0x42000201u, 0x42000202u, 0x42000205u};
static const uint32_t aw1_scm_arginfo[AW1_SCM_COUNT] = {0x82u, 0x03u, 0x01u};   // (2, VAL, RW) = 2 | 2 << 6, (3), (1)
static inline int aw1_scm_allowed(unsigned call, uint64_t pas) {return call < AW1_SCM_COUNT && pas == AW1_PAS;}

// ---- pure gates
// The carveout must not overlap XNU's managed range.
static inline int aw1_carveout_ok(uint64_t base, uint64_t bytes, uint64_t phys_base, uint64_t phys_size) {
    if (!bytes || base + bytes < base || !phys_size) return 0;
    return base + bytes <= phys_base || base >= phys_base + phys_size;
}
// TLMM 44 before: input, pull-down, low (config 0x001, in/out bit 1 clear). After: config 0x200 (GPIO, output, 2 mA, no pull), level 1.
static inline int aw1_tlmm_pre_ok(uint32_t cfg, uint32_t io) {return (cfg & 0x7ffu) == 0x001u && !(io & 2u);}
static inline int aw1_tlmm_post_ok(uint32_t cfg, uint32_t io) {return (cfg & 0x7ffu) == 0x200u && (io & 2u);}
// A store into the RSC window (offset from the DRV base) is allowed only inside TCS 1's registers, or as the write-1-to-clear of TCS 1's
// own bit in the shared IRQ_CLEAR register (qcom_rpmh_active_request / qcom_rpmh_finish write it).
static inline int aw1_rsc_store_ok(uint32_t off, uint32_t value, uint32_t tcs_stride, uint32_t irq_clear) {
    const uint32_t lo = AW1_RSC_TCS_OFFSET + tcs_stride * AW1_TCS;
    if (off == AW1_RSC_TCS_OFFSET + irq_clear) return value == (1u << AW1_TCS);
    return tcs_stride && off >= lo && off < lo + tcs_stride && !(off & 3u);
}
// TLMM 44 page: config +0, in/out +4 only.
static inline int aw1_tlmm_store_ok(uint32_t off) {return off == 0u || off == 4u;}
// IPCC: SEND, RECV_ENABLE, RECV_CLEAR only.
static inline int aw1_ipcc_store_ok(uint32_t off) {return off == 0x0cu || off == 0x14u || off == 0x1cu;}
// The doorbells W1 rings or enables: the WPSS's GLINK and SMP2P signals and the AOP's QMP signal.
static inline int aw1_ring_ok(uint32_t client, uint32_t signal) {
    return (client == AW1_IPCC_CLIENT_WPSS && (signal == AW1_SIGNAL_GLINK || signal == AW1_SIGNAL_SMP2P)) || (client == 0u && signal == 0u);
}
// The slave-kernel bits at the smem step: a WPSS that is already running (any bit) is left alone (asteroids -114).
static inline int aw1_not_running(int have_in, uint32_t slave) {return !have_in || slave == 0u;}

// ---- firmware: the pieces the image's program headers name, against the files found and the pins
// piece_size[i]: p_filesz of program header i; file_size[i]: wpss.bNN's size or -1 absent; pin_size[i]: its pin's size or -1 unpinned.
// Every non-empty header needs its file with exactly that size and a pin of that size; an empty one must have no file.
// Returns 0 or -(1 + first bad index); -1000 for no headers.
static inline int aw1_pieces_ok(const uint64_t *piece_size, const int64_t *file_size, const int64_t *pin_size, unsigned count) {
    if (!count) return -1000;
    for (unsigned i = 0; i < count; ++i) {
        if (!piece_size[i]) {if (file_size[i] >= 0) return -(1 + (int)i); continue;}
        if (file_size[i] < 0 || (uint64_t)file_size[i] != piece_size[i] || pin_size[i] != file_size[i]) return -(1 + (int)i);
    }
    return 0;
}
static inline int aw1_sha_eq(const uint8_t *a, const uint8_t *b) {uint8_t d = 0; for (unsigned i = 0; i < 32; ++i) d |= (uint8_t)(a[i] ^ b[i]); return d == 0;}

// ---- the engine
typedef struct {
    void *ctx;
    // each returns 0 (done) or a negative code; step 15 (wlfw) returns the WLFW instance (>= 0) or a negative code; step 13 (ready)
    // returns 0 ready, -60 timeout, -5 fatal
    int (*step[AW1_STEPS])(void *ctx);
    void (*crash)(void *ctx);   // reads and logs the crash reason; read-only
    void (*log)(void *ctx, const char *fmt, ...);
} Aw1Io;

static const char *const aw1_names[AW1_STEPS] = {"firmware", "gates", "sleepclk", "wlen", "smem", "smp2p", "ipcc", "qmp", "arc",
                                                 "pas-init", "pas-setup", "pas-load", "pas-auth", "ready", "glink", "wlfw", "watch"};

typedef struct {int verdict, step_reached, last_rc, wlfw_instance, unknown;} Aw1Result;

// Runs the steps in order and stops at the first failure. Returns the verdict (1 or AW1_VERDICT(step)).
static inline int aw1_run(Aw1Io *io, Aw1Result *r) {
    r->verdict = 1; r->step_reached = -1; r->last_rc = 0; r->wlfw_instance = -1; r->unknown = 0;
    for (unsigned s = 0; s < AW1_STEPS; ++s) {
        r->step_reached = (int)s;
        const int rc = io->step[s](io->ctx);
        if (s == 15 && rc >= 0) {r->wlfw_instance = rc; continue;}
        if (rc == 0) continue;
        r->last_rc = rc;
        r->verdict = AW1_VERDICT(s);
        io->log(io->ctx, "AMETHYST WIFI: w1 stop step=%u (%s) rc=%d: nothing undone, nothing retried, nothing shut down\n", s, aw1_names[s], rc);
        if (s >= AW1_FIRST_PAS) {
            if (s >= 12 && io->crash) io->crash(io->ctx);
            r->unknown = 1;
            io->log(io->ctx, "AMETHYST WIFI: w1 DSP STATE UNKNOWN (stopped at %s): left as it is; a reboot clears it\n", aw1_names[s]);
        }
        return r->verdict;
    }
    return r->verdict;
}
#endif
