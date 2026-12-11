// SPDX-License-Identifier: BSD-2-Clause-Patent
// Wi-Fi W3 (amethyst-wifi=6, PLAN-wifi.md sections 38-39): the logic of the ath11k stage, kept free of kernel calls so check-wifi-w3.c runs
// it on the host. AmethystWifiW1.cpp runs W1 to the GLINK channel (our QRTR router never starts: the module is the router) and W2's
// rails + S1J, then hands the channel to AmethystWifiW3.cpp, whose thread runs ath11k (vendor/asteroids-wifi drivers/Ath11kWifi) with
// the WLFW session its own (W3-2). Owner decisions W3-1..6: submodule, ath11k alone, our W2 rails/S1J/CPR, PA supply + sleep clock read
// only, SSIDs logged as length + hash, 300 s soak with no WPSS fatal.
// What is here: the limits and stop codes, the firmware names served (only pinned files), the one physical window ath11k may map, the
// SMMU route of the WLAN streams into the UFS pass-through bank (AmethystTouchRoute.h's rules, for streams 0x1400 and 0x1401), the
// packet ring between the two threads, the hash and the MAC redaction for log lines, and the judge that turns progress into a verdict.
#ifndef AMETHYST_WIFI_W3_H
#define AMETHYST_WIFI_W3_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// ---- facts (PLAN-wifi.md section 5.6 table; W2 measured the register window)
#define AW3_BAR_PA 0x61e00000ull        // WLFW device_info at W2/W2b/W2c: bar=61e00000+200000
#define AW3_BAR_BYTES 0x200000ull
#define AW3_DMA_PA 0x8ac00000ull        // mpss_mem (the modem never runs); below 4 GiB for ath11k's 32-bit mask
#define AW3_DMA_BYTES (48ull << 20)
#define AW3_DMA_CARVEOUT_BYTES (230ull << 20)
#define AW3_SMMU_PA 0x15000000ull
#define AW3_SMMU_BYTES 0xd0000u
#define AW3_UFS_SMR 0x80000060u         // the UFS stream's own entry (touch 2a survey: slot 113, bank 71)
#define AW3_TOUCH_SMR 0x80000563u       // touch 2a's route: W3 waits for it (one writer of the stream table at a time)
#define AW3_MSI_ADDR 0x17110040ull
#define AW3_MSI_SPI 0x300u
#define AW3_MSI_COUNT 32u
#define AW3_IRQ_BASE 1000
// ---- time limits (ms)
#define AW3_TOUCH_WAIT_MS 120000u       // the touch route, or 120 s of W3 waiting, before the WLAN streams are routed
#define AW3_UP_MS 60000u                // module start to the interface (module stage 4)
#define AW3_SCAN_DELAY_MS 2000u         // radio on to the self-test scan (asteroids)
#define AW3_SCAN_MS 30000u              // scan asked to scan done
#define AW3_SOAK_MS 300000u             // W3-6: scan done to the pass, with no WPSS fatal
// ---- stop codes (the done line's verdict; 1 = PASS)
#define AW3_E_PINS (-620)               // the W0b survey: pin_verdict or fw_verdict not 1
#define AW3_E_STEP_BASE (-600)          // -600 - step for W1/W2 steps 0..16 (aw3_names)
#define AW3_E_DMA_MANAGED (-630)        // a page of the DMA window is XNU's memory
#define AW3_E_DMA_MAP (-631)
#define AW3_E_DMA_ATTR (-632)           // the CPU mapping of the window is not Normal non-cacheable
#define AW3_E_SMMU_MAP (-633)
#define AW3_E_ROUTE_PLAN (-634)         // the stream table is not as surveyed (nothing written)
#define AW3_E_ROUTE_COMMIT (-635)       // a route write did not read back
#define AW3_E_START (-640)              // nw_wifi_start returned an error
#define AW3_E_UP (-641)                 // no interface in AW3_UP_MS
#define AW3_E_SCAN_REFUSED (-642)
#define AW3_E_SCAN_TIMEOUT (-643)
#define AW3_E_SCAN_EMPTY (-644)         // the scan finished with 0 networks
#define AW3_E_FATAL (-650)              // the WPSS reported fatal
#define AW3_E_SMMU_FAULT (-651)         // the SMMU's global fault status became nonzero
#define AW3_E_LINK (-652)               // the GLINK channel went down or broke
#define AW3_E_THREAD (-653)

#define AW3_STEPS 17u
static const char *const aw3_names[AW3_STEPS] = {"firmware", "gates", "sleepclk", "wlen", "smem", "smp2p", "ipcc", "qmp", "arc", "pas-init",
                                                 "pas-setup", "pas-load", "pas-auth", "ready", "glink", "vrm", "s1j"};

// ---- the engine for steps 0..16 (W1 to the GLINK channel, then W2's rails and S1J): as aw2_run, stop codes -600 - step
#define AW3_FIRST_PAS 9u
typedef struct {
    void *ctx;
    int (*step[AW3_STEPS])(void *ctx);   // 0 done or negative
    void (*crash)(void *ctx);
    void (*log)(void *ctx, const char *fmt, ...);
} Aw3Io;
typedef struct {int verdict, step_reached, last_rc, unknown;} Aw3Result;
static inline int aw3_run(Aw3Io *io, Aw3Result *r) {
    r->verdict = 1; r->step_reached = -1; r->last_rc = 0; r->unknown = 0;
    for (unsigned s = 0; s < AW3_STEPS; ++s) {
        r->step_reached = (int)s;
        const int rc = io->step[s](io->ctx);
        if (rc == 0) continue;
        r->last_rc = rc;
        r->verdict = AW3_E_STEP_BASE - (int)s;
        io->log(io->ctx, "AMETHYST WIFI: w3 stop step=%u (%s) rc=%d: nothing undone, nothing retried, nothing shut down\n", s, aw3_names[s], rc);
        if (s >= AW3_FIRST_PAS) {
            if (s >= 12 && io->crash) io->crash(io->ctx);
            r->unknown = 1;
            io->log(io->ctx, "AMETHYST WIFI: w3 DSP STATE UNKNOWN (stopped at %s): left as it is; a reboot clears it\n", aw3_names[s]);
        }
        return r->verdict;
    }
    return r->verdict;
}

// ---- the physical window ath11k may map (lx_ioremap): only the register window WLFW reported. Anything else is refused.
static inline int aw3_map_ok(uint64_t pa, uint64_t n) {
    return n && pa >= AW3_BAR_PA && n <= AW3_BAR_BYTES && pa - AW3_BAR_PA <= AW3_BAR_BYTES - n;
}

// ---- firmware names: the module asks by last path component; only pinned files are served (W0's read, size + SHA-256 = pin).
// board-2.bin: none (the module then asks bdwlan.b<id>, then board.bin). board.bin is icnss2's default for board id 0xFF: bdwlan.elf (W2b).
// Returns 0 with the pinned name in out, -1 when the name is not served.
static inline int aw3_fw_name(const char *request, char *out, size_t cap) {
    const char *base = request;
    for (const char *c = request; *c; ++c) if (*c == '/') base = c + 1;
    const char *name = 0;
    if (!strcmp(base, "board.bin")) name = "bdwlan.elf";
    else if (!strcmp(base, "regdb.bin")) name = "regdb.bin";
    else if (!strncmp(base, "bdwlan.b", 8)) {
        const size_t n = strlen(base + 8);
        if (n < 2 || n > 3) return -1;
        for (size_t i = 0; i < n; ++i) {
            const char ch = base[8 + i];
            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return -1;
        }
        name = base;
    }
    if (!name || strlen(name) + 1 > cap) return -1;
    memcpy(out, name, strlen(name) + 1);
    return 0;
}

// ---- log privacy (W3-5): SSIDs and BSSIDs as length + FNV-1a hash; MAC-shaped text in the module's lines replaced by its hash
static inline uint32_t aw3_hash(const uint8_t *d, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) h = (h ^ d[i]) * 16777619u;
    return h;
}
static inline int aw3_hex(char c) {return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');}
// Rewrites every "hh:hh:hh:hh:hh:hh" in line (NUL-terminated) as "mac#xxxxxxxx" (shorter, so in place). Returns how many.
static inline unsigned aw3_redact(char *line) {
    unsigned count = 0;
    size_t len = strlen(line);
    for (size_t i = 0; i + 17 <= len; ++i) {
        int mac = 1;
        for (unsigned k = 0; k < 17 && mac; ++k) mac = (k % 3 == 2) ? line[i + k] == ':' : aw3_hex(line[i + k]);
        if (!mac || (i && (aw3_hex(line[i - 1]) || line[i - 1] == ':')) || (i + 17 < len && (aw3_hex(line[i + 17]) || line[i + 17] == ':'))) continue;
        uint8_t raw[17]; memcpy(raw, line + i, 17);
        for (unsigned k = 0; k < 17; ++k) if (raw[k] >= 'A' && raw[k] <= 'F') raw[k] = (uint8_t)(raw[k] + 32);
        const uint32_t h = aw3_hash(raw, 17);
        char rep[13];
        static const char x[] = "0123456789abcdef";
        memcpy(rep, "mac#", 4);
        for (unsigned k = 0; k < 8; ++k) rep[4 + k] = x[(h >> (28 - 4 * k)) & 15];
        rep[12] = 0;
        memcpy(line + i, rep, 12);
        memmove(line + i + 12, line + i + 17, len - i - 17 + 1);
        len -= 5; ++count; i += 11;
    }
    return count;
}

// ---- the SMMU route: AmethystTouchRoute.h's planner for any stream. Reads go through read (one plain 32-bit load each: Gunyah emulates
// only accesses with a valid syndrome). The bank is the UFS stream's (exact unmasked 0x80000060 entry, S2CR type 0) and must be the
// surveyed pass-through bank (SCTLR 0, CBAR 0x10000, CBA2R 1). An existing entry for the stream is reused only if it is the exact
// unmasked entry already routed to that bank; any other entry matching the stream (masked, or routed elsewhere) stops the plan.
typedef uint32_t (*Aw3Read)(void *, unsigned);
typedef void (*Aw3Write)(void *, unsigned, uint32_t);   // completes the store and its barrier before returning
struct Aw3Route {unsigned slot, bank; int reuse, valid; const char *why;};
static inline int aw3_smr_matches(uint32_t smr, uint32_t stream) {return (smr & 0x80000000u) && ((smr ^ stream) & 0xffffu & ~((smr >> 16) & 0x7fffu)) == 0;}
static inline struct Aw3Route aw3_route_plan(Aw3Read read, void *c, uint32_t stream, uint64_t dma, uint64_t bytes) {
    struct Aw3Route p = {~0u, ~0u, 0, 0, "id registers"};
    if (!read || !bytes || stream > 0xffffu) return p;
    const uint32_t id0 = read(c, 0x20), id1 = read(c, 0x24), id2 = read(c, 0x28);
    const unsigned count = id0 & 255, banks = id1 & 255, pages = 1u << (((id1 >> 28) & 7) + 1);
    if (!(id0 & (1u << 27)) || !(id0 & (1u << 30)) || !(id2 & (1u << 12)) || (id1 >> 31) || !count || count > 128 || !banks || banks > 128 ||
        (pages + banks) * 4096u > AW3_SMMU_BYTES) return p;
    static const unsigned widths[6] = {32, 36, 40, 42, 44, 48};
    for (unsigned shift = 0; shift <= 8; shift += 4) {
        const unsigned code = (id2 >> shift) & 15, bits = code < 6 ? widths[code] : 0;
        if (!bits || dma >= (1ull << bits) || bytes > (1ull << bits) - dma) {p.why = "address width"; return p;}
    }
    unsigned ufs = 0, mine = 0, mineSlot = ~0u, mineRoute = 0, freeSlot = ~0u;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t smr = read(c, 0x800 + 4 * i);
        if (!(smr & 0x80000000u)) {if (freeSlot == ~0u) freeSlot = i; continue;}
        if (aw3_smr_matches(smr, 0x60)) {
            if (smr != AW3_UFS_SMR || ++ufs != 1) {p.why = "UFS entry not exact or not single"; return p;}
            const uint32_t route = read(c, 0xc00 + 4 * i);
            if ((route >> 16) & 3) {p.why = "UFS route not a translation route"; return p;}
            p.bank = route & 255;
        }
        if (aw3_smr_matches(smr, stream)) {
            if (smr != (0x80000000u | stream) || ++mine != 1) {p.why = "conflicting entry for the stream"; return p;}
            mineSlot = i; mineRoute = read(c, 0xc00 + 4 * i);
        }
    }
    if (ufs != 1 || p.bank >= banks) {p.why = "no UFS bank"; return p;}
    if (read(c, (pages + p.bank) * 4096u) != 0 || read(c, 0x1000 + 4 * p.bank) != 0x10000u || read(c, 0x1800 + 4 * p.bank) != 1) {
        p.why = "UFS bank not the pass-through bank"; return p;
    }
    if (mine) {
        if (mineRoute != p.bank) {p.why = "stream routed to another bank"; return p;}
        p.slot = mineSlot; p.reuse = 1;
    } else {
        p.slot = freeSlot;
    }
    if (p.slot == ~0u) {p.why = "no free entry"; return p;}
    p.valid = 1; p.why = p.reuse ? "already routed" : "free entry";
    return p;
}
// Re-plans, then (new entry) writes the S2CR, reads it back, and only then publishes the stream match. 0 = routed and re-verified,
// -22 = stale or invalid plan (nothing written), -5 = a read-back differed (the table may hold a partial route: no DMA).
static inline int aw3_route_commit(Aw3Read read, Aw3Write write, void *c, uint32_t stream, const struct Aw3Route *plan, uint64_t dma, uint64_t bytes) {
    if (!read || !write || !plan || !plan->valid) return -22;
    struct Aw3Route now = aw3_route_plan(read, c, stream, dma, bytes);
    if (!now.valid || now.slot != plan->slot || now.bank != plan->bank || now.reuse != plan->reuse) return -22;
    const unsigned smr = 0x800 + 4 * plan->slot, s2cr = 0xc00 + 4 * plan->slot;
    if (!plan->reuse) {
        if (read(c, smr) & 0x80000000u) return -22;
        write(c, s2cr, plan->bank);
        if (read(c, s2cr) != plan->bank) return -5;
        write(c, smr, 0x80000000u | stream);
    }
    if (read(c, smr) != (0x80000000u | stream) || read(c, s2cr) != plan->bank) return -5;
    now = aw3_route_plan(read, c, stream, dma, bytes);
    return now.valid && now.reuse && now.slot == plan->slot && now.bank == plan->bank ? 0 : -5;
}
// Touch 2a's route is in the table (its stage has written the stream table, so W3 is the only writer from now on).
static inline int aw3_touch_routed(Aw3Read read, void *c) {
    const unsigned count = read(c, 0x20) & 255;
    for (unsigned i = 0; i < count && i < 128; ++i) if (read(c, 0x800 + 4 * i) == AW3_TOUCH_SMR) return 1;
    return 0;
}

// ---- the packet ring between the W0 thread (GLINK) and the W3 thread (the module): fixed slots of owned buffers; the caller locks.
#define AW3_RING 64u
struct Aw3Packet {uint8_t *data; uint32_t length;};
struct Aw3Ring {struct Aw3Packet slot[AW3_RING]; unsigned head, count; uint32_t dropped, total;};
static inline int aw3_ring_push(struct Aw3Ring *r, uint8_t *data, uint32_t length) {
    if (!data || !length || r->count >= AW3_RING) {++r->dropped; return -11;}
    r->slot[(r->head + r->count) % AW3_RING].data = data;
    r->slot[(r->head + r->count) % AW3_RING].length = length;
    ++r->count; ++r->total;
    return 0;
}
static inline int aw3_ring_pop(struct Aw3Ring *r, struct Aw3Packet *out) {
    if (!r->count) return 0;
    *out = r->slot[r->head];
    r->slot[r->head].data = 0; r->slot[r->head].length = 0;
    r->head = (r->head + 1) % AW3_RING; --r->count;
    return 1;
}

// ---- the judge: progress -> 0 (keep going), 1 (PASS), or a stop code. Times in ms on one clock.
struct Aw3Progress {
    int start_rc; int started; uint64_t start_at;
    uint32_t stage;                      // nw_wifi_stats.stage (4 = interface up)
    int scan_asked; int scan_rc; uint64_t scan_at;
    int scan_done; uint64_t scan_done_at; uint32_t networks;
    int fatal; uint32_t gfsr; int link_down;
};
static inline int aw3_judge(const struct Aw3Progress *p, uint64_t now) {
    if (p->fatal) return AW3_E_FATAL;
    if (p->gfsr) return AW3_E_SMMU_FAULT;
    if (p->link_down) return AW3_E_LINK;
    if (!p->started) return 0;
    if (p->start_rc) return AW3_E_START;
    if (p->stage < 4) return now - p->start_at >= AW3_UP_MS ? AW3_E_UP : 0;
    if (!p->scan_asked) return 0;
    if (p->scan_rc) return AW3_E_SCAN_REFUSED;
    if (!p->scan_done) return now - p->scan_at >= AW3_SCAN_MS ? AW3_E_SCAN_TIMEOUT : 0;
    if (!p->networks) return AW3_E_SCAN_EMPTY;
    return now - p->scan_done_at >= AW3_SOAK_MS ? 1 : 0;
}
static inline const char *aw3_code_name(int v) {
    switch (v) {
    case 1: return "pass";
    case AW3_E_PINS: return "survey";
    case AW3_E_DMA_MANAGED: return "dma-managed"; case AW3_E_DMA_MAP: return "dma-map"; case AW3_E_DMA_ATTR: return "dma-attr";
    case AW3_E_SMMU_MAP: return "smmu-map"; case AW3_E_ROUTE_PLAN: return "route-plan"; case AW3_E_ROUTE_COMMIT: return "route-commit";
    case AW3_E_START: return "start"; case AW3_E_UP: return "interface"; case AW3_E_SCAN_REFUSED: return "scan-refused";
    case AW3_E_SCAN_TIMEOUT: return "scan-timeout"; case AW3_E_SCAN_EMPTY: return "scan-empty"; case AW3_E_FATAL: return "wpss-fatal";
    case AW3_E_SMMU_FAULT: return "smmu-fault"; case AW3_E_LINK: return "link"; case AW3_E_THREAD: return "thread";
    default: return v <= AW3_E_STEP_BASE && v > AW3_E_STEP_BASE - (int)AW3_STEPS ? aw3_names[AW3_E_STEP_BASE - v] : "?";
    }
}
#endif
