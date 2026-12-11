// SPDX-License-Identifier: BSD-2-Clause-Patent
// Wi-Fi W3 (amethyst-wifi=6, PLAN-wifi.md sections 38-39): the module thread. AmethystWifiW1.cpp has started the WPSS, opened GLINK
// IPCRTR without a router of its own and voted the rails + S1J; it then calls amethyst_wifi_w3_module_start with the link (Aw3Link) and
// keeps servicing GLINK. This thread runs vendor/asteroids-wifi drivers/Ath11kWifi (Linux ath11k + mac80211 + cfg80211, the owner's fork,
// branch amethyst-w3) as filipnavara's package/AsteroidsWifi.cpp does, with our parts in place of asteroids': the link (W1's GLINK)
// for asteroids_wpss_*, W2's rails/S1J/CPR (W3-3: ath11k's CPR report is voted on the W0 thread), W0's pinned board files for the modem
// partition reads. Logic and limits: AmethystWifiW3.h (host-checked by check-wifi-w3.c).
// Order: DMA window (48 MiB at 0x8ac00000, every page outside XNU's memory, mapped Normal non-cacheable) -> the WLAN streams 0x1400/0x1401
// routed into the UFS pass-through bank (after touch 2a's route; read back) -> nw_wifi_start (ath11k's own WLFW session, W3-2) ->
// interface (stage 4): end-point power save exit + SoC wake (icnss2's SMP2P messages, asteroids' wifi-awake), radio on -> the self-test
// scan 2 s later, networks logged as SSID/BSSID length + hash (W3-5) -> 300 s soak with no WPSS fatal (W3-6) -> "w3 done verdict=1".
// Interrupts: none attached (decision 5): the module polls its lines every millisecond. ath11k maps only the register window WLFW reports
// (aw3_map_ok); every other request is refused. No PMIC write here (W3-4: the sleep clock and S1J are W1's and W2's, already set).
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <sys/errno.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include "nw_abi.h"
#include "nw_control_endpoint.h"
#include "AmethystWifiW1Glue.h"
#include "AmethystWifiW3.h"
#include "AmethystWifiW4.h"

// The module's entry points, weak: an archive without the module objects (every stage before W3) still links, and W3 then stops at once.
extern "C" {
int nw_wifi_start(const struct lx_platform *p, const struct nw_board *b) __attribute__((weak_import));
int nw_wifi_control_transport_set(const struct nw_control_transport *t) __attribute__((weak_import));
void nw_wifi_set_platform(const struct lx_platform *p) __attribute__((weak_import));
void nw_wifi_set_events(const struct nw_wifi_events *ev) __attribute__((weak_import));
int nw_wifi_step(void) __attribute__((weak_import));
void nw_wifi_poll(void) __attribute__((weak_import));
unsigned nw_wifi_wait_ms(unsigned maximum) __attribute__((weak_import));
void nw_wifi_qrtr_rx(const void *packet, size_t len) __attribute__((weak_import));
void nw_wifi_qrtr_down(void) __attribute__((weak_import));
int nw_wifi_self_scan(void) __attribute__((weak_import));
void nw_wifi_power(int enabled) __attribute__((weak_import));
int nw_wifi_bss_count(void) __attribute__((weak_import));
int nw_wifi_bss_get(int i, struct nw_bss_info *out) __attribute__((weak_import));
extern struct nw_wifi_stats nw_wifi_stats __attribute__((weak_import));
extern unsigned nw_wifi_idle_ps __attribute__((weak_import));   // the module's: IMPS between scans (asteroids' default 1, wifi-idle-ps)
extern unsigned nw_wifi_wmi_mem __attribute__((weak_import));   // the module's: answer the firmware's WMI host memory requests (default 1)
}
// W4 (AmethystWifiW4.cpp, in the archive only with AMETHYST_W4=1): weak, so a W3 archive links without it
extern "C++" const struct nw_control_transport *amethyst_wifi_w4_transport(void) __attribute__((weak_import));
extern "C++" int amethyst_wifi_w4_mac(uint8_t m[6]) __attribute__((weak_import));
extern "C++" void amethyst_wifi_w4_start(struct Aw4Progress *p, const uint8_t mac[6], uint64_t now) __attribute__((weak_import));
extern "C++" void amethyst_wifi_w4_round(struct Aw4Progress *p, uint64_t now, uint64_t *nextRow) __attribute__((weak_import));
extern "C" int pmap_valid_address(uint64_t physical);   // XNU: is this page managed memory
extern "C" void _disable_preemption(void);
extern "C" void _enable_preemption(void);

namespace {
const Aw3Link *gLink;
uint64_t gT0;
uint64_t nowNs() {uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time(), &ns); return ns;}
uint64_t nowMs() {return nowNs() / 1000000ull;}
uint64_t sinceT0() {uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time() - gT0, &ns); return ns / 1000000ull;}

// ---- the module's log: MAC-shaped text hashed (aw3_redact), repeats within the last 16 lines dropped, debug lines (7) only with
// wifi-debug; at most 600 lines, then warnings and errors only (the 4 MiB log carries the boot)
unsigned gDebug, gModLines, gModDropped;
void pLog(int level, const char *line) {
    if (level >= 7 && !gDebug) return;
    char text[192];
    strlcpy(text, line, sizeof text);
    aw3_redact(text);
    static uint32_t recent[16];
    const uint32_t h = aw3_hash(reinterpret_cast<const uint8_t *>(text), strlen(text)) ^ (uint32_t)level;
    for (uint32_t r : recent) if (r == h) {++gModDropped; return;}
    memmove(&recent[1], &recent[0], sizeof recent - sizeof recent[0]);
    recent[0] = h;
    if (++gModLines > 600 && level > 4) {++gModDropped; return;}
    IOLog("AMETHYST WIFI: w3 m%d %s\n", level, text);
}
void logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void logf(const char *fmt, ...) {
    char line[224]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    IOLog("AMETHYST WIFI: w3 %s\n", line);
}

// ---- the DMA window (asteroids' arena: first-fit blocks, 64-byte or power-of-two alignment), bus address = physical (pass-through)
constexpr unsigned kArenaBlocks = 16384;
struct Arena {uint8_t *va; uint64_t pa; size_t bytes; struct Block {uint32_t off, size; bool used;} *blocks; unsigned count; size_t used, peak;
              unsigned failures; IOMemoryMap *map;} gArena;
// What the CPU's mapping of va is: AT S1E1R -> PAR_EL1 (bit 0 fault; attribute byte in 63:56: 0x44 Normal non-cacheable).
uint64_t parOf(const volatile void *va) {
    uint64_t par;
    __asm__ volatile("at s1e1r, %1\n\tisb\n\tmrs %0, par_el1" : "=r"(par) : "r"(va) : "memory");
    return par;
}
int arenaInit() {
    for (uint64_t pa = AW3_DMA_PA; pa < AW3_DMA_PA + AW3_DMA_BYTES; pa += 4096)
        if (pmap_valid_address(pa)) {logf("dma page %llx is XNU memory: stop", pa); return AW3_E_DMA_MANAGED;}
    gArena.blocks = static_cast<Arena::Block *>(IOMallocData(kArenaBlocks * sizeof(Arena::Block)));
    IODeviceMemory *device = IODeviceMemory::withRange(AW3_DMA_PA, AW3_DMA_BYTES);
    gArena.map = device ? device->map(kIOMapAnywhere | kIOMapWriteCombineCache) : nullptr;
    if (device) device->release();
    if (!gArena.blocks || !gArena.map) {logf("dma window map failed (blocks %d map %d)", gArena.blocks != nullptr, gArena.map != nullptr); return AW3_E_DMA_MAP;}
    gArena.va = reinterpret_cast<uint8_t *>(gArena.map->getVirtualAddress());
    const uint64_t a = parOf(gArena.va), b = parOf(gArena.va + AW3_DMA_BYTES - 4096);
    const unsigned attrA = (unsigned)(a >> 56), attrB = (unsigned)(b >> 56);
    const bool ok = !(a & 1) && !(b & 1) && attrA == 0x44 && attrB == 0x44 && (a & 0xfffffffff000ull) == AW3_DMA_PA &&
                    (b & 0xfffffffff000ull) == AW3_DMA_PA + AW3_DMA_BYTES - 4096;
    logf("dma window %llx+%llu MiB: par %llx / %llx attr %02x/%02x %s", AW3_DMA_PA, AW3_DMA_BYTES >> 20, a, b, attrA, attrB,
         ok ? "Normal non-cacheable (ok)" : "NOT Normal non-cacheable at the window's address: stop, not zeroed");
    if (!ok) return AW3_E_DMA_ATTR;
    gArena.pa = AW3_DMA_PA; gArena.bytes = AW3_DMA_BYTES;
    gArena.blocks[0] = {0, (uint32_t)AW3_DMA_BYTES, false}; gArena.count = 1;
    bzero(gArena.va, AW3_DMA_BYTES);
    return 0;
}
void *arenaAlloc(size_t n, uint64_t *bus) {
    n = (n + 63) & ~(size_t)63;
    if (n >= 4096) n = (n + 4095) & ~(size_t)4095;
    uint32_t align = 64;
    if (n >= 4096) {align = 4096; while (align < n && align < (1u << 20)) align <<= 1;}
    for (unsigned i = 0; i < gArena.count; ++i) {
        Arena::Block &b = gArena.blocks[i];
        if (b.used) continue;
        const uint32_t start = (b.off + align - 1) & ~(align - 1), pad = start - b.off;
        if (b.size < pad + n) continue;
        const bool tail = b.size > pad + n;
        const unsigned extra = (pad ? 1u : 0u) + (tail ? 1u : 0u);
        if (gArena.count + extra > kArenaBlocks) continue;
        const Arena::Block whole = b;
        memmove(&gArena.blocks[i + extra], &gArena.blocks[i], (gArena.count - i) * sizeof(Arena::Block));
        gArena.count += extra;
        unsigned at = i;
        if (pad) {gArena.blocks[at] = {whole.off, pad, false}; ++at;}
        gArena.blocks[at] = {start, (uint32_t)n, true};
        if (tail) gArena.blocks[at + 1] = {start + (uint32_t)n, whole.size - pad - (uint32_t)n, false};
        gArena.used += n;
        if (gArena.used > gArena.peak) gArena.peak = gArena.used;
        bzero(gArena.va + start, n);
        if (bus) *bus = gArena.pa + start;
        return gArena.va + start;
    }
    if (++gArena.failures <= 8) logf("dma window full: want %zu used %zu of %zu", n, gArena.used, gArena.bytes);
    return nullptr;
}
void arenaFree(void *p) {
    if (!p || (uint8_t *)p < gArena.va || (uint8_t *)p >= gArena.va + gArena.bytes) return;
    const uint32_t off = (uint32_t)((uint8_t *)p - gArena.va);
    for (unsigned i = 0; i < gArena.count; ++i) {
        if (gArena.blocks[i].off != off || !gArena.blocks[i].used) continue;
        gArena.used -= gArena.blocks[i].size;
        gArena.blocks[i].used = false;
        if (i + 1 < gArena.count && !gArena.blocks[i + 1].used) {
            gArena.blocks[i].size += gArena.blocks[i + 1].size;
            memmove(&gArena.blocks[i + 1], &gArena.blocks[i + 2], (gArena.count - i - 2) * sizeof(Arena::Block));
            --gArena.count;
        }
        if (i > 0 && !gArena.blocks[i - 1].used) {
            gArena.blocks[i - 1].size += gArena.blocks[i].size;
            memmove(&gArena.blocks[i], &gArena.blocks[i + 1], (gArena.count - i - 1) * sizeof(Arena::Block));
            --gArena.count;
        }
        return;
    }
}

// ---- the apps SMMU: plain 32-bit loads and stores only (Gunyah emulates them from the syndrome; asteroids wifi42-50)
IOMemoryMap *gSmmuMap;
uint32_t gGfsrBase;
uint32_t smmuRd(void *c, unsigned o) {
    uint32_t v;
    __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(reinterpret_cast<uintptr_t>(c) + o) : "memory");
    return v;
}
void smmuWr(void *c, unsigned o, uint32_t v) {
    __asm__ volatile("str %w0, [%1]" : : "r"(v), "r"(reinterpret_cast<uintptr_t>(c) + o) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}
void *smmuCtx() {return gSmmuMap ? reinterpret_cast<void *>(gSmmuMap->getVirtualAddress()) : nullptr;}
int routeStreams() {
    IODeviceMemory *m = IODeviceMemory::withRange(AW3_SMMU_PA, AW3_SMMU_BYTES);
    gSmmuMap = m ? m->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (m) m->release();
    if (!gSmmuMap) {logf("smmu window map failed"); return AW3_E_SMMU_MAP;}
    void *c = smmuCtx();
    unsigned waited = 0;
    while (!aw3_touch_routed(smmuRd, c) && waited < AW3_TOUCH_WAIT_MS) {IOSleep(250); waited += 250;}
    logf("smmu: touch route %s after %u ms", aw3_touch_routed(smmuRd, c) ? "present" : "ABSENT (waited the limit; W3 routes alone)", waited);
    static const uint32_t streams[2] = {0x1400, 0x1401};
    for (uint32_t stream : streams) {
        const Aw3Route plan = aw3_route_plan(smmuRd, c, stream, AW3_DMA_PA, AW3_DMA_BYTES);
        logf("smmu stream %x plan: valid=%d slot=%u bank=%u reuse=%d (%s)", stream, plan.valid, plan.slot, plan.bank, plan.reuse, plan.why);
        if (!plan.valid) return AW3_E_ROUTE_PLAN;
        const int rc = aw3_route_commit(smmuRd, smmuWr, c, stream, &plan, AW3_DMA_PA, AW3_DMA_BYTES);
        logf("smmu stream %x commit rc=%d smr[%u]=%08x s2cr=%08x", stream, rc, plan.slot, smmuRd(c, 0x800 + 4 * plan.slot), smmuRd(c, 0xc00 + 4 * plan.slot));
        if (rc) return rc == -22 ? AW3_E_ROUTE_PLAN : AW3_E_ROUTE_COMMIT;
    }
    gGfsrBase = smmuRd(c, 0x48);
    logf("smmu: both WLAN streams in the pass-through bank; gfsr at start %08x", gGfsrBase);
    return 0;
}
// A new global fault: nonzero and different from the value at route time.
uint32_t gfsrNew() {
    void *c = smmuCtx();
    if (!c) return 0;
    const uint32_t g = smmuRd(c, 0x48);
    return g && g != gGfsrBase ? g : 0;
}

// ---- packets from the W0 thread (rx: on that thread; copied into the ring here) and the worker's wake-up
IOLock *gRxLock;
Aw3Ring gRx;
volatile uint32_t gWake, gLinkDown;
void wakeWorker() {__atomic_store_n(&gWake, 1u, __ATOMIC_RELEASE); thread_wakeup(event_t(&gWake));}
}  // namespace
extern "C" void amethyst_wifi_w3_wake(void) {wakeWorker();}   // W4: the control socket and WifiNet wake the module thread
namespace {
void linkRx(const uint8_t *data, uint32_t length) {
    uint8_t *copy = length ? static_cast<uint8_t *>(IOMallocData(length)) : nullptr;
    if (!copy) {++gRx.dropped; return;}
    memcpy(copy, data, length);
    IOLockLock(gRxLock);
    const int rc = aw3_ring_push(&gRx, copy, length);
    IOLockUnlock(gRxLock);
    if (rc) IOFreeData(copy, length);
    wakeWorker();
}
void linkState(int up) {if (!up) __atomic_store_n(&gLinkDown, 1u, __ATOMIC_RELEASE); wakeWorker();}
void drainRx() {
    for (;;) {
        Aw3Packet k;
        IOLockLock(gRxLock);
        const int got = aw3_ring_pop(&gRx, &k);
        IOLockUnlock(gRxLock);
        if (!got) break;
        nw_wifi_qrtr_rx(k.data, k.length);
        IOFreeData(k.data, k.length);
    }
    if (__atomic_exchange_n(&gLinkDown, 0u, __ATOMIC_ACQ_REL)) nw_wifi_qrtr_down();
}
void waitWork(unsigned ms) {
    if (__atomic_exchange_n(&gWake, 0u, __ATOMIC_ACQ_REL)) return;
    assert_wait_timeout(event_t(&gWake), THREAD_UNINT, ms, NSEC_PER_MSEC);
    if (__atomic_exchange_n(&gWake, 0u, __ATOMIC_ACQ_REL)) {clear_wait(current_thread(), THREAD_AWAKENED); return;}
    thread_block(THREAD_CONTINUE_NULL);
    __atomic_store_n(&gWake, 0u, __ATOMIC_RELEASE);
}

// ---- the platform callbacks (lx_platform) and the board (nw_board)
uint64_t pNow() {return nowMs();}
uint64_t pNowNs() {return nowNs();}
uint64_t pBootNs() {uint64_t ns = 0; absolutetime_to_nanoseconds(mach_continuous_time(), &ns); return ns;}
void pSleep(unsigned ms) {IOSleep(ms);}
void pBusyDelayUs(unsigned us) {IODelay(us);}
void pPoll() {drainRx(); nw_wifi_poll();}
void pHalt() {logf("module halted: this thread sleeps for the boot"); for (;;) IOSleep(1000);}
void *hAlloc(size_t n) {
    uint8_t *p = static_cast<uint8_t *>(IOMallocData(n + 16));
    if (!p) return nullptr;
    *reinterpret_cast<size_t *>(p) = n + 16;
    return p + 16;
}
void hFree(void *q) {if (!q) return; uint8_t *p = static_cast<uint8_t *>(q) - 16; IOFreeData(p, *reinterpret_cast<size_t *>(p));}
void *pDmaAlloc(size_t n, uint64_t *bus) {return arenaAlloc(n, bus);}
void pDmaFree(size_t, void *p, uint64_t) {arenaFree(p);}
uint64_t pDmaMap(void *p, size_t, int) {
    if ((uint8_t *)p < gArena.va || (uint8_t *)p >= gArena.va + gArena.bytes) return 0;
    return gArena.pa + ((uint8_t *)p - gArena.va);
}
void pDmaSync(uint64_t, size_t, int) {}   // the window is Normal non-cacheable on the CPU side
unsigned gFwServed, gFwRefused;
bool gW4;                 // amethyst-wifi=7
uint8_t gW4Mac[6];        // W4: the device tree's derived address (never printed)
char gW4MacText[24];      // W4: wlan_mac.bin as the module parses it
size_t gW4MacLength;
int pFwGet(const char *path, const uint8_t **data, size_t *size) {
    if (gW4 && gW4MacLength) {   // W4-3: the module's address file is the device tree's address, so en0, the firmware and MobileGestalt agree
        const char *base = path;
        for (const char *c = path; *c; ++c) if (*c == '/') base = c + 1;
        if (!strcmp(base, "wlan_mac.bin")) {
            ++gFwServed; logf("firmware %s -> the device tree's address (%zu bytes)", path, gW4MacLength);
            *data = reinterpret_cast<const uint8_t *>(gW4MacText); *size = gW4MacLength;
            return 0;
        }
    }
    char name[24];
    const uint8_t *d = nullptr; uint32_t n = 0;
    const int mapped = aw3_fw_name(path, name, sizeof name);
    const int rc = mapped ? -1 : gLink->file(name, &d, &n);
    if (rc) {++gFwRefused; logf("firmware %s: %s", path, mapped ? "not served (not a pinned board file)" : "pinned name not read");}
    else {++gFwServed; logf("firmware %s -> %s (%u bytes, pinned)", path, name, n); *data = d; *size = n;}
    return rc ? -1 : 0;
}
unsigned gMapRefused;
int ctlSend(void *, uint64_t, const void *, size_t) {return NW_CONTROL_SEND_CLOSED;}
void ctlWake(void *) {}
void *pMapPhys(uint64_t pa, size_t n) {
    if (!aw3_map_ok(pa, n)) {++gMapRefused; logf("map %llx+%zx REFUSED (only %llx+%llx)", pa, n, AW3_BAR_PA, AW3_BAR_BYTES); return nullptr;}
    IODeviceMemory *m = IODeviceMemory::withRange(pa, n);
    IOMemoryMap *map = m ? m->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (m) m->release();
    logf("register window %llx+%zx %s", pa, n, map ? "mapped" : "map failed");
    return map ? reinterpret_cast<void *>(map->getVirtualAddress()) : nullptr;   // kept for the boot
}
int pQrtrSend(const void *packet, size_t len) {return len > 0xffffffffu || gLink->send(packet, (uint32_t)len) ? -EAGAIN : 0;}
int pRprocUp(unsigned waitMs) {
    for (unsigned waited = 0; !gLink->up(); waited += 50) {if (waited >= waitMs) return 0; IOSleep(50);}
    return 1;
}
int pSmp2pWlan(uint32_t mask, uint32_t value) {return gLink->smp2p(1, mask, value);}
uint32_t gCprMv;
void pCprVoltage(uint32_t mv) {gCprMv = mv; gLink->cpr(mv);}

// icnss2's SMP2P messages (value = sequence << 16 | message): entry 3 wlan_ep_power_save 7 = exit, entry 2 wlan_soc_wake 4 = request.
uint32_t gSeq[4];
int smp2pMessage(int entry, uint32_t message) {return gLink->smp2p(entry, 0xffffffffu, (gSeq[entry]++ & 0xffff) << 16 | message);}
int socWake() {
    const int32_t before = gLink->smp2p_in("wlan_soc_wake");
    const int rc = smp2pMessage(2, 4);
    const uint64_t start = nowMs();
    int32_t now = before;
    while (!rc && nowMs() - start < 500 && (now = gLink->smp2p_in("wlan_soc_wake")) == before) IOSleep(1);
    const int ms = !rc && now != before ? (int)(nowMs() - start) : -60;
    logf("soc wake request: queued %d, in %x -> %x, %s %d ms", rc, before, now, ms >= 0 ? "ack after" : "no ack in", ms >= 0 ? ms : 500);
    return ms;
}

volatile int gScanDone;
void scanDone() {gScanDone = 1; wakeWorker();}
uint32_t logNetworks() {
    const int count = nw_wifi_bss_count();
    struct nw_bss_info *bss = static_cast<struct nw_bss_info *>(IOMallocData(sizeof(struct nw_bss_info)));
    if (!bss) return count > 0 ? (uint32_t)count : 0;
    for (int i = 0; i < count && i < 64; ++i) {
        if (nw_wifi_bss_get(i, bss)) continue;
        logf("network %d: ssid len=%u h=%08x bssid h=%08x %u MHz %d dBm", i, bss->ssid_len, aw3_hash(bss->ssid, bss->ssid_len < 32 ? bss->ssid_len : 32),
             aw3_hash(bss->bssid, 6), bss->freq_mhz, bss->signal_dbm);
    }
    IOFreeData(bss, sizeof(struct nw_bss_info));
    return count > 0 ? (uint32_t)count : 0;
}

void done(int verdict, const Aw3Progress &p) {
    logf("done verdict=%d step=%s stage=%u scans=%u networks=%u fatal=%d gfsr=%08x cpr=%u mV fw served/refused %u/%u maps refused %u dma used/peak "
         "%zu/%zu KiB failures %u module lines %u dropped %u t=%llu ms%s", verdict, aw3_code_name(verdict), nw_wifi_stats.stage, nw_wifi_stats.scans,
         p.networks, p.fatal, p.gfsr, gCprMv, gFwServed, gFwRefused, gMapRefused, gArena.used >> 10, gArena.peak >> 10, gArena.failures, gModLines,
         gModDropped, sinceT0(), verdict == 1 ? " (radio on; serviced for the boot)" : "");
}

void moduleThread(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "amethyst-wifi-w3");
    Aw3Progress p{};
    int stop = 0;
    if (!&nw_wifi_start || !&nw_wifi_control_transport_set || !&nw_wifi_stats || !&nw_wifi_idle_ps || !&nw_wifi_wmi_mem) {
        logf("module not linked in this archive: stop (nothing mapped, nothing routed)");
        stop = AW3_E_THREAD;
    }
    if (!stop && gW4) {   // W4: its pieces linked, and the address in the device tree, before anything is mapped
        if (!&amethyst_wifi_w4_transport || !&amethyst_wifi_w4_mac || !&amethyst_wifi_w4_start || !&amethyst_wifi_w4_round) {
            logf("W4 not linked in this archive: stop (nothing mapped, nothing routed)");
            stop = AW3_E_THREAD;
        } else if (amethyst_wifi_w4_mac(gW4Mac)) {
            IOLog("AMETHYST WIFI: w4 done verdict=%d step=%s (nothing mapped, nothing routed)\n", AW4_E_MAC, aw4_code_name(AW4_E_MAC));
            thread_terminate(current_thread()); return;
        } else {
            gW4MacLength = aw4_mac_text(gW4Mac, gW4MacText, sizeof gW4MacText);
        }
    }
    if (!stop) stop = arenaInit();
    if (!stop) stop = routeStreams();
    if (stop) {done(stop, p); thread_terminate(current_thread()); return;}
    static const struct lx_platform plat = {pNow, pSleep, pPoll, pLog, pHalt, hAlloc, hFree, pDmaAlloc, pDmaFree, pDmaMap, pDmaSync, pFwGet,
                                            pNowNs, pBootNs, pBusyDelayUs, _disable_preemption, _enable_preemption,
                                            nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};   // one executor
    nw_wifi_set_platform(&plat);
    static struct nw_board board;
    board.irq_base = AW3_IRQ_BASE;
    board.map_phys = pMapPhys;
    board.msi_addr = AW3_MSI_ADDR; board.msi_spi_first = AW3_MSI_SPI; board.msi_count = AW3_MSI_COUNT;
    board.qrtr_send = pQrtrSend; board.rproc_up = pRprocUp; board.smp2p_wlan = pSmp2pWlan; board.cpr_voltage = pCprVoltage;
    PE_parse_boot_argn("wifi-debug", &board.debug_mask, sizeof board.debug_mask);
    gDebug = board.debug_mask;
    nw_wifi_idle_ps = 1;   // as asteroids' board (its wifi-idle-ps default): the firmware may enter IMPS between scans
    nw_wifi_wmi_mem = 1;
    static const struct nw_wifi_events events = {scanDone, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    nw_wifi_set_events(&events);
    gLink->attach(linkRx, linkState);
    // cfg80211's start binds the module's control endpoint, which needs a transport (W3 boot 1: without one, nl80211_init -> -16).
    // asteroids installs its kernel-control socket here; W3 has no userspace client, so the transport is closed: no session can attach,
    // send is never reached (and would answer CLOSED), wake is not needed (this thread polls every 1 ms). W4: the real one
    // (AmethystWifiW4.cpp: org.unixnu.wifi.control, registered after the scan; sessions attach only once it exists).
    static const struct nw_control_transport transport = {nullptr, ctlSend, ctlWake};
    const struct nw_control_transport *real = gW4 ? amethyst_wifi_w4_transport() : nullptr;
    const int ctl = gW4 && !real ? -ENOMEM : nw_wifi_control_transport_set(real ? real : &transport);
    if (gW4) logf("control transport (W4: the supplicant's socket, registered after the scan) rc=%d", ctl);
    else logf("control transport (closed: no userspace client in W3) rc=%d", ctl);
    logf("module start (ath11k_ahb, WCN6750; interrupts not attached: 1 ms polling)");
    p.start_at = nowMs();
    p.start_rc = ctl ? -EBUSY : nw_wifi_start(&plat, &board);
    p.started = 1;
    logf("module start rc=%d stage=%u", p.start_rc, nw_wifi_stats.stage);
    bool powered = false;
    uint64_t scanDue = 0, nextRow = nowMs() + 30000;
    int verdict = 0, w4verdict = 0;
    bool w4on = false;
    Aw4Progress w4{};
    uint64_t w4Row = 0;
    for (;;) {
        const int busy = p.start_rc ? 0 : nw_wifi_step();
        p.stage = nw_wifi_stats.stage;
        p.fatal = gLink->fatal(); p.gfsr = gfsrNew(); p.link_down = !gLink->up();
        if (!powered && !p.start_rc && p.stage >= 4) {
            powered = true;
            logf("interface up at %llu ms after start: ep power save exit %d", nowMs() - p.start_at, smp2pMessage(3, 7));
            socWake();
            nw_wifi_power(1);
            scanDue = nowMs() + AW3_SCAN_DELAY_MS;
        }
        if (powered && !p.scan_asked && nowMs() >= scanDue) {
            p.scan_asked = 1; p.scan_at = nowMs();
            p.scan_rc = nw_wifi_self_scan();
            logf("self-test scan asked: rc=%d", p.scan_rc);
        }
        if (gScanDone && !p.scan_done) {
            gScanDone = 0; p.scan_done = 1; p.scan_done_at = nowMs();
            p.networks = logNetworks();
            logf("scan done after %llu ms: %u networks; soak %u s starts", p.scan_done_at - p.scan_at, p.networks, AW3_SOAK_MS / 1000);
        }
        if (!verdict) {
            verdict = aw3_judge(&p, nowMs());
            if (gW4 && !verdict && p.scan_done) verdict = 1;   // W4: W3's part ends at the scan; the soak is W4's 300 s connected hold
            if (verdict) done(verdict, p);
            if (gW4 && verdict == 1) {
                logf("w4 start: en0, the control socket, the launch service (scan done; W3's soak is replaced by W4's hold)");
                amethyst_wifi_w4_start(&w4, gW4Mac, nowMs());
                w4on = true; w4Row = nowMs() + 60000;
            } else if (gW4 && verdict) {
                IOLog("AMETHYST WIFI: w4 done verdict=%d step=w3 (W3 stopped first)\n", verdict);
            }
            else if (nowMs() >= nextRow) {
                nextRow = nowMs() + 30000;
                logf("progress t=%llu ms stage=%u scans=%u bss=%u frames=%u beacons=%u last_err=%d dma used %zu KiB", sinceT0(), nw_wifi_stats.stage,
                     nw_wifi_stats.scans, nw_wifi_stats.bss_seen, nw_wifi_stats.frames, nw_wifi_stats.beacons, nw_wifi_stats.last_err, gArena.used >> 10);
            }
        }
        if (w4on) {
            const uint64_t now = nowMs();
            amethyst_wifi_w4_round(&w4, now, &w4Row);
            w4.fatal = p.fatal; w4.gfsr = p.gfsr; w4.link_down = p.link_down;
            if (!w4verdict && (w4verdict = aw4_judge(&w4, now)) != 0)
                IOLog("AMETHYST WIFI: w4 done verdict=%d step=%s joins=%u ups=%u drops=%u fatal=%d gfsr=%08x t=%llu ms%s\n", w4verdict,
                      aw4_code_name(w4verdict), w4.joins, w4.ups, w4.drops, w4.fatal, w4.gfsr, sinceT0(),
                      w4verdict == 1 ? " (connected 300 s; serviced for the boot)" : " (serviced for the boot)");
        }
        if (p.start_rc) {thread_terminate(current_thread()); return;}   // nothing to service: the module did not start
        if (!busy) {const unsigned wait = nw_wifi_wait_ms(1); if (wait) waitWork(wait);}
    }
}
}  // namespace

extern "C++" int amethyst_wifi_w3_module_start(const Aw3Link *link, uint64_t t0) {
    gLink = link; gT0 = t0;
    unsigned mode = 0;
    gW4 = PE_parse_boot_argn("amethyst-wifi", &mode, sizeof mode) && mode == AW4_MODE;
    gRxLock = IOLockAlloc();
    if (!gRxLock) return AW3_E_THREAD;
    thread_t thread = nullptr;
    if (kernel_thread_start(moduleThread, nullptr, &thread) != KERN_SUCCESS) return AW3_E_THREAD;
    thread_deallocate(thread);
    return 0;
}
