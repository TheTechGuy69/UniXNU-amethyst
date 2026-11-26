// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G5f (PLAN-gpu-G5f.md): mode 19, sheng-gpu-power=19. After G5e, with GX held: A. the 1480-byte power-up register list; B. the zap through
// TrustZone (five SMC calls, the load segment into gpu_microcode_region); C. CP_SET_SECURE_MODE 0 and a memory write, then Linux's GMEM_PROTECT
// re-write; then the release and power-down. A refused call stops everything after it: no further SMC, no region write, no secure-mode exit.
// No store to SECVID_TRUST_CNTL exists. This header: every allowed access, the guards and the verdict. Host-tested by check-gpu-g5f.c and, through the
// real probe against a TrustZone model and a software CP, check-gpu-chain.cpp. (Prefix ag5g: ag5f is G5e's.)
#ifndef AMETHYST_GPU_G5F_H
#define AMETHYST_GPU_G5F_H
#include <stdint.h>
#include "NativeAdrenoA810HwInit.h"
#include "AmethystGpuG5e.h"

// ---- A: the power-up list ----
#define AG5G_IFPC NATIVE_ADRENO_A810_IFPC_COUNT          // 72
#define AG5G_PREEMPT NATIVE_ADRENO_A810_PWRUP_COUNT      // 45
#define AG5G_DYNAMIC 44u
#define AG5G_LIST_BYTES 1480u
#define AG5G_LIST_WORDS (AG5G_LIST_BYTES / 4u)
#define AG5G_LIST_READS (AG5G_IFPC + AG5G_PREEMPT + AG5G_DYNAMIC)   // 161
#define AG5G_APERTURES (AG5G_DYNAMIC + 2u)                          // 46: 0, one per triplet, 0
// The n-th dynamic triplet (pipes BR..DDE_BV, each entry whose mask has the pipe): its pipe and register. 0 when n is out of range.
static inline int ag5g_dynamic(unsigned n, uint32_t *pipe, uint32_t *reg) {
    unsigned at = 0;
    for (uint32_t p = A810_PIPE_BR; p <= A810_PIPE_DDE_BV; ++p)
        for (unsigned i = 0; i < NATIVE_ADRENO_A810_DYN_PWRUP_COUNT; ++i) {
            if (!(NativeAdrenoA810DynPwrup[i][1] & (1u << p))) continue;
            if (at++ == n) {*pipe = p; *reg = NativeAdrenoA810DynPwrup[i][0]; return 1;}
        }
    return 0;
}
// The i-th register read of the list (dword offset), in order.
static inline uint32_t ag5g_list_register(unsigned i) {
    if (i < AG5G_IFPC) return NativeAdrenoA810IfpcRegs[i];
    if (i < AG5G_IFPC + AG5G_PREEMPT) return NativeAdrenoA810PwrupRegs[i - AG5G_IFPC];
    uint32_t pipe = 0, reg = 0;
    return ag5g_dynamic(i - AG5G_IFPC - AG5G_PREEMPT, &pipe, &reg) ? reg : 0u;
}
// The k-th aperture value.
static inline uint32_t ag5g_aperture_value(unsigned k) {
    uint32_t pipe = 0, reg = 0;
    if (k == 0 || k > AG5G_DYNAMIC || !ag5g_dynamic(k - 1u, &pipe, &reg)) return 0u;
    return pipe << A810_CP_APERTURE_CNTL_HOST_PIPEID_SHIFT;
}
// 0 when the page holds exactly the list's shape (values are free), the rest zero; else the first bad word index + 1.
static inline unsigned ag5g_list_check(const volatile uint32_t *page) {
    if (page[0] || page[1] || page[2]) return 1;
    if (page[3] != (AG5G_IFPC | AG5G_PREEMPT << 8 | AG5G_DYNAMIC << 16)) return 4;
    unsigned w = 4;
    for (unsigned i = 0; i < AG5G_IFPC + AG5G_PREEMPT; ++i, w += 2) if (page[w] != ag5g_list_register(i)) return w + 1;
    for (unsigned n = 0; n < AG5G_DYNAMIC; ++n, w += 3) {
        uint32_t pipe = 0, reg = 0;
        if (!ag5g_dynamic(n, &pipe, &reg) || page[w] != pipe << A810_CP_APERTURE_CNTL_HOST_PIPEID_SHIFT || page[w + 1] != reg) return w + 1;
    }
    if (w != AG5G_LIST_WORDS) return w + 1;
    for (; w < AG5F_PAGE / 4u; ++w) if (page[w]) return w + 1;
    return 0;
}

// ---- B: the SMC calls ----
#define AG5G_CALLS 5u
#define AG5G_PAS 13u
#define AG5G_REGION 0x9ea9a000ull
#define AG5G_REGION_BYTES 0x2000u
#define AG5G_SPAN 0x1000u
#define AG5G_ZAP_BYTES 12088u
#define AG5G_META_BYTES 0xfccu
#define AG5G_LOAD_OFFSET 0x1000u
#define AG5G_LOAD_BYTES 0x378u
#define AG5G_INTERRUPTED 1u
#define AG5G_MAX_AGAIN 1000u
#define AG5G_CALL_US 1000000u
static const uint8_t ag5g_zap_sha256[32] = {0xeb, 0x60, 0xfa, 0x4b, 0x8c, 0x4c, 0xcf, 0x75, 0xcd, 0x62, 0xe3, 0x3b, 0x38, 0x15, 0xa0, 0xd3,
                                            0x71, 0x2b, 0x23, 0xdf, 0xfa, 0x8d, 0xed, 0x18, 0x0f, 0x8c, 0xbd, 0x12, 0x66, 0x56, 0xc5, 0x1f};
enum {AG5G_CALL_AVAIL, AG5G_SUPPORTED, AG5G_INIT_IMAGE, AG5G_MEM_SETUP, AG5G_AUTH};
static const char *const ag5g_call_name[AG5G_CALLS] = {"is_call_avail", "is_supported", "init_image", "mem_setup", "auth_and_reset"};
// x0, x1, x2, x3, x4 (x5-x7 zero); init_image's x3 is the metadata page's physical address, taken from the guard.
static const uint64_t ag5g_call[AG5G_CALLS][5] = {
    {0x42000601ull, 0x01, 0x02000207ull, 0, 0},
    {0x42000207ull, 0x01, AG5G_PAS, 0, 0},
    {0x42000201ull, 0x82, AG5G_PAS, 0, 0},
    {0x42000202ull, 0x03, AG5G_PAS, AG5G_REGION, AG5G_SPAN},
    {0x42000205ull, 0x01, AG5G_PAS, 0, 0},
};
struct ag5g_guard {
    unsigned enabled, refused;
    unsigned list_reads, apertures;            // A
    unsigned done, in_flight, failed, again;   // B: calls succeeded; a call issued and not yet answered; one failed (nothing more); continuations
    unsigned region_next;                      // bytes written into the region
    uint64_t meta_pa;
    const uint8_t *zap;                        // the file, already hash-checked
    unsigned exit_stored, dropped, retries, fence4_seen, gmem;   // C
    const volatile uint32_t *ring, *pwrup;
    uint32_t list_copy[AG5G_LIST_WORDS];       // the list as built, for the secure-exit rule
    uint32_t first_refused_offset;
    uint64_t first_refused_value;
};
static inline int ag5g_refuse(struct ag5g_guard *g, uint32_t offset, uint64_t value) {
    if (!g->refused++) {g->first_refused_offset = offset; g->first_refused_value = value;}
    return 0;
}
static inline int ag5g_list_read_allowed(struct ag5g_guard *g, uint32_t byte_offset) {
    if (!g->enabled || g->refused || g->done || g->in_flight || g->list_reads >= AG5G_LIST_READS || byte_offset != ag5g_list_register(g->list_reads) * 4u)
        return ag5g_refuse(g, byte_offset, 0);
    ++g->list_reads;
    return 1;
}
static inline int ag5g_list_aperture_allowed(struct ag5g_guard *g, uint32_t value) {
    if (!g->enabled || g->refused || g->done || g->in_flight || g->apertures >= AG5G_APERTURES || value != ag5g_aperture_value(g->apertures))
        return ag5g_refuse(g, AG5F_APERTURE, value);
    ++g->apertures;
    return 1;
}
// r = x0..x7 as about to be issued. A fresh call: the next in the table, the previous succeeded, none failed. A continuation: only while that call
// answered "interrupted" (x0 = 1, x6 = its session; x1-x5 unchanged).
static inline int ag5g_smc_allowed(struct ag5g_guard *g, const uint64_t r[8]) {
    if (!g->enabled || g->refused || g->failed || g->done >= AG5G_CALLS || g->list_reads != AG5G_LIST_READS || g->apertures != AG5G_APERTURES)
        return ag5g_refuse(g, 0, r[0]);
    const uint64_t *c = ag5g_call[g->done];
    if (!g->meta_pa || (g->meta_pa & 0xfffull)) return ag5g_refuse(g, 0, g->meta_pa);
    for (unsigned i = 1; i < 5; ++i) {
        const uint64_t want = g->done == AG5G_INIT_IMAGE && i == 3 ? g->meta_pa : c[i];
        if (r[i] != want) return ag5g_refuse(g, i, r[i]);
    }
    if (r[5] || r[7]) return ag5g_refuse(g, 5, r[5] | r[7]);
    if (g->done == AG5G_AUTH && g->region_next != AG5G_LOAD_BYTES) return ag5g_refuse(g, 0, r[0]);
    if (!g->in_flight) {
        if (r[0] != c[0] || r[6]) return ag5g_refuse(g, 0, r[0]);
        g->in_flight = 1; g->again = 0;
        return 1;
    }
    if (r[0] != AG5G_INTERRUPTED || g->again >= AG5G_MAX_AGAIN) return ag5g_refuse(g, 0, r[0]);
    ++g->again;
    return 1;
}
static inline int ag5g_reply_ok(unsigned call, uint64_t x0, uint64_t x1) {return !x0 && (call < AG5G_INIT_IMAGE ? x1 != 0 : x1 == 0);}
// After the call returned something other than "interrupted", or was given up on. 1: succeeded.
static inline int ag5g_smc_answered(struct ag5g_guard *g, int finished, uint64_t x0, uint64_t x1) {
    if (!g->in_flight) return 0;
    g->in_flight = 0;
    if (!finished || !ag5g_reply_ok(g->done, x0, x1)) {g->failed = 1; return 0;}
    ++g->done;
    return 1;
}
// The region: only after mem_setup succeeded and before auth_and_reset, the load segment's own bytes in order.
static inline int ag5g_region_allowed(struct ag5g_guard *g, uint32_t offset, uint8_t byte) {
    if (!g->enabled || g->refused || g->failed || g->in_flight || g->done != AG5G_AUTH || !g->zap || offset != g->region_next || offset >= AG5G_LOAD_BYTES ||
        byte != g->zap[AG5G_LOAD_OFFSET + offset])
        return ag5g_refuse(g, offset, byte);
    ++g->region_next;
    return 1;
}

// ---- C: the secure-mode exit ----
#define AG5G_RING_USED 50u
#define AG5G_SCRATCH_VALUE 0x05ec0ff1u
#define AG5G_GMEM_OFFSET 0x23824u
#define AG5G_GMEM_VALUE 0x00900000u
#define AG5G_TRUST 0x3d000u                    // read only: it already reads 0 in secure mode here, so it proves nothing
static const uint32_t ag5g_ring_tail[AG5G_RING_USED - AG5F_RING_USED] = {
    0x70e60001u, 0x00000000u,                                   // CP_SET_SECURE_MODE 0
    0x703d8003u, 0x00302004u, 0x00000000u, AG5G_SCRATCH_VALUE,  // CP_MEM_WRITE
    AG5F_FENCE(4u),
};
static inline int ag5g_ring_ok(const struct ag5g_guard *g) {
    if (!g->ring || !g->pwrup) return 0;
    for (uint32_t i = 0; i < AG5F_RING_BYTES / 4u; ++i)
        if (g->ring[i] != (i < AG5F_RING_USED ? ag5f_ring[i] : i < AG5G_RING_USED ? ag5g_ring_tail[i - AG5F_RING_USED] : 0u)) return 0;
    if (ag5g_list_check(g->pwrup)) return 0;
    for (uint32_t i = 0; i < AG5G_LIST_WORDS; ++i) if (g->pwrup[i] != g->list_copy[i]) return 0;
    return 1;
}
// The ring's stores in this stage: the write pointer 50 (1: a repeat, 2: the first). Refused unless every call succeeded.
static inline int ag5g_wptr_allowed(struct ag5g_guard *g, uint32_t offset, uint32_t value) {
    if (!g->enabled || g->refused || g->failed || g->done != AG5G_CALLS || g->in_flight || offset != AG5F_WPTR || value != AG5G_RING_USED || !ag5g_ring_ok(g))
        return ag5g_refuse(g, offset, value);
    if (!g->exit_stored) {g->exit_stored = 1; g->dropped = 0; return 2;}
    if (!g->dropped || g->retries >= AG5F_MAX_RETRIES) return ag5g_refuse(g, offset, value);
    ++g->retries;
    return 1;
}
// GMEM_PROTECT after the exit's fence: aperture BR, the register, aperture 0.
static inline int ag5g_gmem_allowed(struct ag5g_guard *g, uint32_t offset, uint32_t value) {
    static const uint32_t want[3][2] = {{AG5F_APERTURE, AG5F_APERTURE_BR}, {AG5G_GMEM_OFFSET, AG5G_GMEM_VALUE}, {AG5F_APERTURE, 0}};
    if (!g->enabled || g->refused || !g->fence4_seen || g->gmem >= 3u || offset != want[g->gmem][0] || value != want[g->gmem][1]) return ag5g_refuse(g, offset, value);
    ++g->gmem;
    return 2;
}
// ---- result and verdict ----
struct ag5g_reply {uint64_t x[4]; unsigned issued, again, finished, ok; uint64_t us;};
struct ag5g_result {
    unsigned ran, stop, list_status, list_bytes, list_bad, precondition;
    struct ag5g_reply call[AG5G_CALLS];
    unsigned region_bad, submit_status, fence_state, fence4, observed, wptr_dropped, state_read, idle;
    uint32_t scratch, trust_before, trust_after, rptr, rbbm, int0, cp_global, fsr, gfsr_before, gfsr, cx_busy;
    uint64_t meta_pa;
    unsigned flushes, flush_failed;
};
static inline int ag5g_faulted(const struct ag5g_result *r) {
    return r->cp_global || (r->int0 & AG5F_INT0_HANG) || (r->fsr & AG5F_FSR_FAULTS) || r->gfsr != r->gfsr_before;
}
static inline int ag5g_idle_now(uint32_t rptr, uint32_t rbbm, uint32_t int0, uint32_t cx_busy) {
    return rptr == AG5G_RING_USED && !(rbbm & ~1u) && !(int0 & AG5F_INT0_HANG) && !(cx_busy & AG5F_CX_BUSY_BIT);
}
// 1 PASS; -100 not run or incomplete; -101 guard refused; -102 power-up list; -103 zap preconditions (nothing sent); -104 call unavailable or PAS 13
// unsupported; -105 init_image; -106 mem_setup; -107 auth_and_reset or the region read-back; -108 a call did not finish; -109 secure-exit fence,
// scratch or write pointer; -110 fault, not idle or trust_cntl not 0; -99 access failed, GMU fault or GX off.
static inline int ag5g_verdict(const struct ag5g_guard *g, const struct ag5g_result *r) {
    if (!r->ran) return -100;
    if (r->stop) return -99;
    if (g->refused) return -101;
    if (r->list_status || r->list_bad || r->list_bytes != AG5G_LIST_BYTES) return -102;
    if (r->precondition) return -103;
    for (unsigned i = 0; i < AG5G_CALLS; ++i) {
        const struct ag5g_reply *c = &r->call[i];
        if (i == AG5G_AUTH && r->region_bad) return -107;
        if (!c->issued) return -100;
        if (!c->finished) return -108;
        if (!c->ok) return i < AG5G_INIT_IMAGE ? -104 : i == AG5G_INIT_IMAGE ? -105 : i == AG5G_MEM_SETUP ? -106 : -107;
    }
    if (r->wptr_dropped) return -109;
    if (ag5g_faulted(r)) return -110;
    if (!r->fence4 || r->scratch != AG5G_SCRATCH_VALUE) return -109;
    if (!r->idle || r->trust_after) return -110;
    if (g->done != AG5G_CALLS || g->gmem != 3u || !g->exit_stored || !r->state_read) return -100;
    return 1;
}
#endif
