// SPDX-License-Identifier: BSD-2-Clause-Patent
// Replay of the submissions a real boot logged (corpus/*.json, written by extract-replay.py) through the REAL driver objects of the chain
// (GpuContext bring-up on a software SMMU peer, Vm, Ring, Submit, UserClient: the objects check-gpu-chain.py builds, same flags, same fixture header)
// with a software CP and a SIMULATED clock (nothing sleeps). The IOKit layer of NativeAdrenoPublish.cpp (mount, clientClose, the hangcheck thread, the
// user-open path) cannot be compiled on the host; Stand-in below follows those functions line by line, and check-gpu-replay.py fails "stand-in out of
// date" when the text of the originals differs from the hashes in scenarios.toml.
//   check-gpu-replay <input.txt> <check|s1|s2|s3|s4>      prints "KEY value" lines; check-gpu-replay.py judges them against scenarios.toml
// input.txt (written by check-gpu-replay.py from the corpus): "stuck F", then per submission "sub F T_S DECLARED RECORDED IB,IB.." and "w hex hex ..."
#include "chain_host.h"
#include "NativeAdrenoGpuContext.h"
#include "NativeAdrenoUserClient.h"
#include "NativeAdrenoSubmit.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

// ---- host doubles the driver objects name (the chain's own, as check-gpu-chain.cpp defines them) ----
void *chain_phys(uint64_t, uint64_t) {std::fprintf(stderr, "replay: unmodelled physical range\n"); std::exit(2);}
IOReturn NativeAdrenoQueryCpu4K(NativeAdrenoCpuState *state) {*state = {}; return kIOReturnSuccess;}
IOReturn NativeAdrenoMaintainOwnedPages(void *, size_t, NativeAdrenoCacheOperation) {return kIOReturnSuccess;}
IOReturn NativeAdrenoSetPagesCacheMode(const NativeAdrenoPhysicalSpan *spans, size_t count, bool) {return spans && count ? kIOReturnSuccess : kIOReturnBadArgument;}
IOReturn NativeAdrenoReassertWriteCombined(const NativeAdrenoPhysicalSpan *, size_t, uint32_t *reset) {if (reset) *reset = 0; return kIOReturnSuccess;}
IOReturn NativeAdrenoMaintainPhysicalPages(uint64_t, size_t, NativeAdrenoCacheOperation) {return kIOReturnSuccess;}
bool NativeAdrenoPagesUncached(const NativeAdrenoPhysicalSpan *, size_t) {return false;}
void NativeAdrenoNotePhase(unsigned, size_t) {}
extern "C" int proc_selfpid(void) {return 0;}
// G8b-3b: NativeAdrenoSubmit.cpp names the submitting process (backboardd never yields); the replay's submits are no render server.
extern "C" void proc_selfname(char *buf, int size) {if (size > 0) {buf[0] = 0; for (int i = 0; i + 1 < size && "replay"[i]; ++i) {buf[i] = "replay"[i]; buf[i + 1] = 0;}}}
void chain_sleep(unsigned) {}   // G8b-5: IOSleep in the turn snapshot (never reached by a replay scenario)
extern "C" unsigned int native_pmap_user_mappings(ppnum_t, void **, uint64_t *, char *) {return 0;}

extern "C" volatile uint32_t native_adreno_unstick[15];   // NativeAdrenoSubmit.cpp
struct ArmSmmu4KMmio;
extern "C" ArmSmmu4KStatus ArmSmmu4KBindMmio(ArmSmmu4KMmio *, ArmSmmu4KIo *) {return ArmSmmu4KArgument;}   // only the Bringup wrappers name it; bringUp(io) is used
// ---- the simulated machine: clock, SMMU register peer, CP ----
static uint64_t gNow = 1000000;                       // microseconds, starts at 1 s
static void advance(uint64_t us) {gNow += us;}
namespace {
constexpr size_t kSmmuBytes = 0x40000;
alignas(8) uint32_t mmio[kSmmuBytes / 4];
int sread32(void *, size_t at, uint32_t *v) {*v = mmio[at / 4]; return 0;}
int sread64(void *, size_t at, uint64_t *v) {std::memcpy(v, mmio + at / 4, 8); return 0;}
int swrite32(void *, size_t at, uint32_t v) {if ((at & 0xfff) == 0x58 && at >= 0x20000) {mmio[at / 4] &= ~v; return 0;} mmio[at / 4] = v; return 0;}
int swrite64(void *, size_t at, uint64_t v) {std::memcpy(mmio + at / 4, &v, 8); return 0;}
int sbarrier(void *) {return 0;}
}

struct Retire {uint32_t fence; uint32_t wptr; uint64_t at_us;};   // the CP retires a submission at at_us; UINT64_MAX never
static std::vector<uint32_t> regs(0x10000);
static volatile uint32_t *memptrs;
static uint32_t *ringWords;
static size_t ringSize;
static std::vector<Retire> pending;
static uint32_t lastWptr, submissionsSeen;
static uint32_t stuckFence;                           // 0: nothing stuck
static std::map<uint32_t, std::vector<uint32_t>> ringWritten;   // fence -> the words the driver put in the ring for it
static bool gHaltWriteFaults;                         // an assumption of scenario s3: the GBIF halt writes of a hung GPU fail (see check-gpu-replay.py)
static void cpRun() {                                 // the CP's progress to now
    for (auto it = pending.begin(); it != pending.end();) {
        if (it->at_us <= gNow) {memptrs[1] = it->fence; regs[0x0806] = it->wptr; it = pending.erase(it);} else ++it;
    }
}
static int cwrite(void *, uint32_t reg, uint32_t v) {
    if (gHaltWriteFaults && (reg == 0x3c45 || reg == 0x0016) && !pending.empty() && pending.front().at_us == UINT64_MAX) return -1;
    regs[reg] = v;
    if (reg == 0x0807 && v != lastWptr) {   // the same value again is the stall handler's kick (NativeAdrenoRing::kick): no new work
        const uint32_t mask = uint32_t(ringSize / 4 - 1), fence = ++submissionsSeen;
        std::vector<uint32_t> words;
        for (uint32_t i = lastWptr; i != v; i = (i + 1) & mask) words.push_back(ringWords[i]);
        ringWritten[fence] = words;
        lastWptr = v;
        // the CP retires in order: a hang on the stuck fence completes nothing after it (G7f-1g: 828 stuck with 829 behind it; the word stayed 827)
        pending.push_back({fence, v, stuckFence && fence >= stuckFence ? UINT64_MAX : gNow + 1000});
    }
    return 0;
}
static int cread(void *, uint32_t reg, uint32_t *v) {cpRun(); *v = regs[reg]; return 0;}
static int cbarrier(void *) {return 0;}
static int cpublish(void *, const volatile uint32_t *, size_t) {return 0;}
static int cacquire(void *, volatile uint32_t *, size_t) {cpRun(); return 0;}
static uint64_t cnow(void *) {return gNow;}
static int cidle(void *) {advance(100); cpRun(); return 0;}   // a poll that finds nothing waits about 100 us (the board's pause is at most that)
static const NativeAdrenoRingIo ringio{nullptr, cwrite, cread, cbarrier, nullptr, nullptr};
static const NativeAdrenoRingCache ringcache{nullptr, cpublish, cacquire};
static const NativeAdrenoRingClock clock_{nullptr, cnow, cidle};
static const NativeAdrenoAbiDeviceInfo info = {0x43050a01u, 3u << 20, 0x1000000ull, 0x1fffffffff000ull, 0x20000000ull, 0x60000000ull, 16, 6, 1, 4, NativeAdrenoDeviceClientIova, 0};

// ---- the input ----
struct Sub {uint32_t fence, t_s, declared, recorded; std::vector<std::pair<uint64_t, uint32_t>> ibs; std::vector<uint32_t> words;};
static std::vector<Sub> subs;
static void load(const char *path) {
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream s(line);
        std::string tag; s >> tag;
        if (tag == "stuck") s >> stuckFence;
        else if (tag == "sub") {
            Sub b; std::string ibs;
            s >> b.fence >> b.t_s >> b.declared >> b.recorded >> ibs;
            for (size_t p = 0; p < ibs.size();) {
                const size_t c = ibs.find(',', p), e = c == std::string::npos ? ibs.size() : c, colon = ibs.find(':', p);
                b.ibs.push_back({std::stoull(ibs.substr(p, colon - p), nullptr, 16), uint32_t(std::stoul(ibs.substr(colon + 1, e - colon - 1)))});
                p = e + 1;
            }
            subs.push_back(b);
        } else if (tag == "w") {
            std::string w; while (s >> w) subs.back().words.push_back(uint32_t(std::stoul(w, nullptr, 16)));
        }
    }
}

// ---- the kernel side, as NativeAdrenoPublish.cpp builds it ----
static NativeAdrenoGpuContext *context;
static NativeAdrenoRing ring;
static NativeAdrenoSubmit execbuf;
// the fixture numbers its IOReturns 0..12; the phone's log has Apple's values (IOReturn.h), which is what scenarios.toml compares
static uint32_t real(IOReturn s) {
    static const uint32_t apple[] = {0, 0xe00002c2, 0xe00002d5, 0xe00002be, 0xe00002bd, 0xe00002c7, 0xe00002d8, 0xe00002ca, 0xe00002d6, 0xe00002f0, 0xe00002c8, 0xe00002e2, 0xe00002cb};
    return s >= 0 && s <= 12 ? apple[s] : 0xdeadbeef;
}
static void report(const char *k, uint64_t v) {std::printf("%s %llu\n", k, (unsigned long long)v);}
static void reporth(const char *k, uint64_t v) {std::printf("%s 0x%llx\n", k, (unsigned long long)v);}
static bool build() {
    std::memset(mmio, 0, sizeof mmio);
    mmio[0] = 0x002f0406; mmio[0x20 / 4] = 0x4c017e18; mmio[0x24 / 4] = 0x40000016; mmio[0x28 / 4] = 0x1433;
    for (unsigned i = 0; i < 24; ++i) mmio[(0xc00 + 4 * i) / 4] = 0x20000;
    static const ArmSmmu4KIo io{nullptr, kSmmuBytes, sread32, sread64, swrite32, swrite64, sbarrier};
    context = new NativeAdrenoGpuContext;
    NativeAdrenoGmuContextReport rep;
    const unsigned slots[2] = {2, 3};
    const uint16_t sids[2] = {0, 1};
    if (context->bringUp(&io, 1, 2, slots, sids, nullptr, &rep)) {std::fprintf(stderr, "replay: bring-up failed at step %u\n", rep.step); return false;}
    const NativeAdrenoMemory &ringmem = context->buffer(1), &memory = context->buffer(2);
    memptrs = static_cast<volatile uint32_t *>(memory.mapping());
    ringWords = static_cast<uint32_t *>(ringmem.mapping()); ringSize = ringmem.bytes();
    if (ring.setRegisters(NativeAdrenoRegisterTable::gen8())) return false;
    if (ring.attach(&ringio, &ringcache, ringmem.mapping(), ringmem.bytes(), GpuRingIova, memory.mapping(), memory.bytes(), GpuMemptrsIova)) return false;
    if (execbuf.attach(context->vm(), &ring)) return false;
    lastWptr = regs[0x0807]; submissionsSeen = 0; pending.clear(); ringWritten.clear(); memptrs[1] = 0;
    // NativeAdrenoPublish.cpp native_adreno_publish: per-process address spaces, the CPU writes TTBR0 (table mode 1, as the phone ran)
    if (context->enableSwitching()) return false;
    if (execbuf.setTableSwitching(1, [](void *c, uint64_t ttbr0) -> IOReturn {return static_cast<NativeAdrenoGpuContext *>(c)->writeTtbr0(ttbr0);}, context)) return false;
    return true;
}

// ---- Stand-in: NativeAdrenoPublish.cpp's layer (g, mount, clientClose, the hangcheck tick), the same statements in the same order ----
struct ClientRecord {char name[20]; uint32_t opens, refused, closes, slot, peak_mib, last_refusal;};
static struct G {
    NativeAdrenoVm *vm = nullptr; NativeAdrenoSubmit *submit = nullptr; NativeAdrenoRing *ring = nullptr; NativeAdrenoRingClock clock{};
    const NativeAdrenoAbiDeviceInfo *info = nullptr; NativeAdrenoGpuContext *context = nullptr;
    bool rows[4]{}; uint32_t next_client = 1; bool kernel_client = false; uint32_t input_bits = 0, output_bits = 0, opened = 0, closed = 0;
    NativeAdrenoStatus status;
    // the IOLock, as time: how long it was held in total and the longest hold (the hangcheck thread cannot run while it is held)
    uint64_t taken = 0, hold_max = 0, hold_total = 0;
} g;
static uint32_t mount_fail[4];
static ClientRecord records[8];
static ClientRecord *clientRecord(const char *name) {
    for (auto &r : records) {
        if (!r.name[0]) {std::snprintf(r.name, sizeof r.name, "%s", name); r.slot = 0xff; return &r;}
        if (!std::strncmp(r.name, name, sizeof r.name)) return &r;
    }
    return nullptr;
}
static void lockLock() {g.taken = gNow;}
static void lockUnlock() {const uint64_t held = gNow - g.taken; g.hold_total += held; if (held > g.hold_max) g.hold_max = held;}
struct Conn {   // AGXDeviceUserClient
    bool live_ = false, kernel_ = false; NativeAdrenoUserClient *core_ = nullptr; NativeAdrenoProcessVm *space_ = nullptr; unsigned row_ = 4; char name_[20]{};
    uint8_t torn_ = 0;   // G7f-2j: teardown steps already done (1 released, 2 forgotten)
    bool mount(bool kernel);
    IOReturn clientClose();
    IOReturn teardown(uint32_t timeout_us, uint32_t *step);   // G7f-1d: with the lock held; 0 when the connection is gone
    IOReturn newUserClient();   // the tail of native_adreno_new_user_client: the refusal and the client row
};
bool Conn::mount(bool kernel) {
    NativeAdrenoUserClient *core = new NativeAdrenoUserClient;
    lockLock();
    bool ok = false;
    NativeAdrenoProcessVm *space = nullptr;
    IOReturn opened = kIOReturnSuccess;
    if (kernel) opened = g.kernel_client ? kIOReturnBusy : kIOReturnSuccess;
    else opened = g.context ? g.context->createVm(&space) : kIOReturnNotReady;
    NativeAdrenoVm *vm = kernel ? g.vm : space ? space->vm() : nullptr;
    if (!opened && !vm) opened = kIOReturnNotReady;
    if (!opened) opened = core->open(NativeAdrenoAbiVersion, vm, g.submit, g.ring, g.input_bits, g.output_bits);
    if (opened != kIOReturnSuccess) {mount_fail[0] = space ? 2 : 1; mount_fail[1] = uint32_t(opened); mount_fail[2] = 0; mount_fail[3] = mount_fail[3] + 1;}
    if (opened == kIOReturnSuccess) {
        if (g.info) core->attachDeviceInfo(g.info);
        core->attachStatus(&g.status);
        uint64_t base = 0;
        IOReturn scoped = kIOReturnSuccess;
        if (!kernel) {
            base = (uint64_t)g.next_client * NativeAdrenoQueueRange;
            const uint64_t window = (g.input_bits > 32 && g.input_bits <= 48) ? (UINT64_C(1) << g.input_bits) - GpuClientVaStart : 0;
            scoped = !g.next_client || !window ? kIOReturnNoResources : core->setScope(base, GpuClientVaStart, window);
        } else scoped = core->setScope(0, 0, 0);
        if (scoped == kIOReturnSuccess) {
            if (!kernel) ++g.next_client;
            unsigned row = 4;
            const bool server = !kernel && !std::strncmp(name_, "backboardd", sizeof name_);
            if (server && !g.rows[0]) row = 0;
            for (unsigned i = 1; !server && row == 4 && i < 4; ++i) if (!g.rows[i]) row = i;
            if (row < 4) g.rows[row] = true;
            core->setStatsSlot(row);
            core_ = core; core = nullptr; space_ = space; space = nullptr; row_ = row; kernel_ = kernel; live_ = true; ok = true;
            if (kernel) g.kernel_client = true;
            ++g.opened;
            if (ClientRecord *record = clientRecord(name_)) record->slot = row;
        } else {
            mount_fail[0] = 3; mount_fail[1] = uint32_t(scoped); mount_fail[2] = uint32_t(base >> 32); mount_fail[3] = mount_fail[3] + 1;
            core->releaseAll(&g.clock, 0);
        }
    }
    if (space && g.context->destroyVm(space)) {}
    lockUnlock();
    if (core) delete core;
    return ok;
}
IOReturn Conn::newUserClient() {   // from "limit/cap" on: no cap by default (boot-arg sheng-gpu-metal-opens absent)
    lockLock();
    ClientRecord *record = clientRecord(name_);
    lockUnlock();
    IOReturn refusal = kIOReturnSuccess;
    if (!mount(false)) refusal = kIOReturnBusy;
    if (refusal) {
        lockLock();
        if (record) {record->refused = record->refused + 1; record->last_refusal = uint32_t(refusal);}
        lockUnlock();
        return refusal;
    }
    lockLock();
    if (record) record->opens = record->opens + 1;
    lockUnlock();
    return kIOReturnSuccess;
}
// G7f-1d (NativeAdreno e373257): the teardown factored out of clientClose; a failed one is kept on gPending (the original retains the object) and the
// hangcheck tick retries it with a 1 ms bound. teardown_stats = native_adreno_teardown.
static uint32_t teardown_stats[8];
static uint32_t close_ms[4];   // gr2b: native_adreno_close_ms
static constexpr unsigned PendingMax = 16;
static Conn *gPending[PendingMax];
static uint64_t gPendingSince[PendingMax];
IOReturn Conn::teardown(uint32_t timeout_us, uint32_t *step) {
    *step = 0;
    if (!live_) return kIOReturnSuccess;
    const uint64_t peak = core_->windowPeak();
    // G7f-2j (NativeAdreno amethyst-g7f2j): a retry resumes after the steps already done (releaseAll closes the core)
    IOReturn status = kIOReturnSuccess;
    if (!(torn_ & 1)) {*step = 1; status = core_->releaseAll(&g.clock, timeout_us); if (!status) torn_ |= 1;}
    if (!status && space_ && !(torn_ & 2)) {*step = 2; status = g.submit->forgetVm(space_->vm(), &g.clock, timeout_us); if (!status) torn_ |= 2;}
    if (!status && space_) {*step = 3; status = g.context->destroyVm(space_); if (!status) space_ = nullptr;}
    if (status) return status;
    live_ = false;
    if (kernel_) g.kernel_client = false;
    if (row_ < 4) g.rows[row_] = false;
    row_ = 4;
    ++g.closed;
    if (ClientRecord *record = clientRecord(name_)) {
        record->closes = record->closes + 1; record->slot = 0xff;
        if (peak >> 20 > record->peak_mib) record->peak_mib = uint32_t(peak >> 20);
    }
    return kIOReturnSuccess;
}
IOReturn Conn::clientClose() {   // dropViews and the mailbox hand-back are not modelled (no views or mailbox in the replay)
    lockLock();
    uint32_t step = 0;
    const uint64_t held = g.clock.now_us ? g.clock.now_us(g.clock.cookie) : 0;
    const IOReturn status = teardown(2000000, &step);
    if (held) {
        const uint64_t now = g.clock.now_us(g.clock.cookie); const uint32_t ms = (uint32_t)((now - held) / 1000);
        close_ms[0] = close_ms[0] + 1; close_ms[1] = ms; close_ms[2] = (uint32_t)(now / 1000);
        if (ms > close_ms[3]) close_ms[3] = ms;
    }
    if (status) {
        teardown_stats[0] = teardown_stats[0] + 1; teardown_stats[1] = uint32_t(status); teardown_stats[2] = step;
        bool queued = false;
        for (unsigned i = 0; i < PendingMax && !queued; ++i) if (gPending[i] == this) queued = true;
        for (unsigned i = 0; i < PendingMax && !queued; ++i) if (!gPending[i]) {
            gPending[i] = this; gPendingSince[i] = g.clock.now_us ? g.clock.now_us(g.clock.cookie) : 0; queued = true;
            teardown_stats[4] = teardown_stats[4] + 1;
        }
    }
    lockUnlock();
    return status;
}
static unsigned reap() {   // nativeAdrenoReap, with the lock held; the finished connections' terminate/release are not modelled
    unsigned n = 0;
    const uint64_t now = g.clock.now_us ? g.clock.now_us(g.clock.cookie) : 0;
    uint32_t oldest = 0;
    for (unsigned i = 0; i < PendingMax; ++i) {
        if (!gPending[i]) continue;
        uint32_t step = 0;
        teardown_stats[5] = teardown_stats[5] + 1;
        const IOReturn status = gPending[i]->teardown(1000, &step);
        const uint32_t age = now > gPendingSince[i] ? uint32_t((now - gPendingSince[i]) / 1000000) : 0;
        if (age > teardown_stats[7]) teardown_stats[7] = age;
        if (status) {teardown_stats[1] = uint32_t(status); teardown_stats[2] = step; if (age > oldest) oldest = age; continue;}
        gPending[i] = nullptr; ++n;
        teardown_stats[3] = teardown_stats[3] + 1;
        if (teardown_stats[4]) teardown_stats[4] = teardown_stats[4] - 1;
    }
    teardown_stats[6] = oldest;
    return n;
}
// one hangcheck tick (after its IOSleep(500)): the body of nativeAdrenoHangcheck's loop without the restart branch (g.restart is null: no board hook on
// the phone's service before G7f-1c). Returns the hang flag; the counters it would raise are the caller's.
static volatile uint32_t hang_fence;   // GR-1b: native_adreno_hang_fence, the last completed fence at the last hang (only the GR board reads it)
static IOReturn hangTick(bool *hung) {
    lockLock();
    *hung = false;
    IOReturn r = g.submit ? g.submit->hangCheck(hung) : kIOReturnNotReady;
    if (!r && *hung && g.ring) hang_fence = g.ring->currentFence();
    (void)reap();   // G7f-1d: nativeAdrenoReapUnlock (failed teardowns tried again), before the unlock
    lockUnlock();
    return r;
}

// ---- a client of the stand-in: allocates and maps the BOs of an IB list and submits it through dispatch (Submit is method 5) ----
struct Span {uint64_t lo, hi, handle;};
struct Client {
    Conn conn; std::vector<Span> spans;
    IOReturn call(uint32_t m, const void *in, void *out) {
        const size_t is = NativeAdrenoUserClient::inputSize(m), os = NativeAdrenoUserClient::outputSize(m);
        lockLock();
        const IOReturn st = conn.live_ ? conn.core_->dispatch(m, is ? in : nullptr, is, os ? out : nullptr, os, &g.clock) : kIOReturnNotReady;
        lockUnlock();
        return st;
    }
    bool cover(uint64_t lo, uint64_t hi) {   // map [lo,hi) (page aligned), merging with what is mapped: a span that grows is replaced
        for (auto &s : spans) if (lo >= s.lo && hi <= s.hi) return true;
        const NativeAdrenoAbiBoAlloc alloc{hi - lo, 12, 0};
        NativeAdrenoAbiBoAllocReply reply{};
        if (const IOReturn e = call(NativeAdrenoMethodBoAlloc, &alloc, &reply)) {std::fprintf(stderr, "replay: BoAlloc 0x%llx failed 0x%x\n", (unsigned long long)(hi - lo), uint32_t(e)); return false;}
        const NativeAdrenoAbiBoMap map{reply.handle, lo, 3, 0, 2, 0};
        NativeAdrenoAbiBoMapReply mr{};
        if (const IOReturn e = call(NativeAdrenoMethodBoMap, &map, &mr)) {std::fprintf(stderr, "replay: BoMap at %llx failed 0x%x\n", (unsigned long long)lo, uint32_t(e)); return false;}
        spans.push_back({lo, hi, reply.handle});
        return true;
    }
    const Span *find(uint64_t a, uint64_t bytes) const {for (auto &s : spans) if (a >= s.lo && a + bytes <= s.hi) return &s; return nullptr;}
    // IBs as the corpus has them; every IB gets its own BO (the corpus has no BO boundaries; overlapping IBs share the first BO that covers them)
    IOReturn submit(const std::vector<std::pair<uint64_t, uint32_t>> &ibs, uint64_t *fence) {
        for (auto &ib : ibs) {
            const uint64_t lo = ib.first & ~4095ull, hi = (ib.first + ib.second * 4ull + 4095) & ~4095ull;
            if (!find(ib.first, ib.second * 4ull) && !cover(lo, hi)) return kIOReturnNoResources;
        }
        NativeAdrenoAbiSubmit s{};
        s.buffer_count = uint32_t(ibs.size());
        for (size_t i = 0; i < ibs.size(); ++i) {
            const Span *sp = find(ibs[i].first, ibs[i].second * 4ull);
            s.buffers[i] = {sp->handle, ibs[i].first, ibs[i].second * 4ull};
        }
        NativeAdrenoAbiSubmitReply r{};
        const IOReturn st = call(NativeAdrenoMethodSubmit, &s, &r);
        if (!st) *fence = r.fence;
        return st;
    }
};

static Client *connect(const char *name) {
    Client *c = new Client;
    std::snprintf(c->conn.name_, sizeof c->conn.name_, "%s", name);
    return c->conn.newUserClient() ? nullptr : c;
}
static bool setup() {
    if (!build()) return false;
    g.vm = context->vm(); g.submit = &execbuf; g.ring = &ring; g.clock = clock_; g.info = &info; g.context = context;
    g.input_bits = context->inputBits(); g.output_bits = 40;
    return true;
}
// replay every recorded submission in fence order; fences the log did not keep are filled with the nearest recorded IB list (the ring words are compared only
// for recorded ones). Returns the client; fills the check counters.
struct Stats {unsigned recorded = 0, filler = 0; uint64_t words = 0, exact = 0, ib_words = 0, other_mismatch = 0; unsigned fence_ok = 0, count_ok = 0, ibs_ok = 0, incomplete = 0; std::vector<std::string> notes;};
static Client *replayAll(Stats &st, bool stopBeforeStuck) {
    Client *c = connect("backboardd");
    if (!c) {std::fprintf(stderr, "replay: first open refused\n"); std::exit(2);}
    uint32_t next = 1;
    size_t k = 0;
    {   // every BO of the whole log up front: the IB ranges of all submissions, overlapping ones merged into one BO (the log has no BO boundaries)
        std::vector<std::pair<uint64_t, uint64_t>> r;
        for (auto &s : subs) if (s.ibs.size() && s.ibs[0].first >= GpuClientVaStart) for (auto &i : s.ibs) if (i.first >= GpuClientVaStart) r.push_back({i.first & ~4095ull, (i.first + i.second * 4ull + 4095) & ~4095ull});
        std::sort(r.begin(), r.end());
        for (size_t a = 0; a < r.size();) {
            uint64_t lo = r[a].first, hi = r[a].second;
            for (++a; a < r.size() && r[a].first <= hi; ++a) hi = std::max(hi, r[a].second);
            if (!c->cover(lo, hi)) std::exit(2);
        }
    }
    auto doSub = [&](const std::vector<std::pair<uint64_t, uint32_t>> &ibs, const Sub *recorded, uint32_t want) {
        uint64_t fence = 0;
        const IOReturn sub = c->submit(ibs, &fence);
        if (sub) {std::fprintf(stderr, "replay: submit of fence %u failed: 0x%x (ibs %zu, first %llx:%u, spans %zu)\n", want, uint32_t(sub), ibs.size(),
                               (unsigned long long)ibs[0].first, ibs[0].second, c->spans.size()); std::exit(2);}
        if (!recorded) {++st.filler; return;}
        ++st.recorded;
        const std::vector<uint32_t> &got = ringWritten[uint32_t(fence)];
        st.fence_ok += fence == recorded->fence;
        st.count_ok += got.size() == recorded->declared;
        const bool partial = recorded->recorded < recorded->declared;
        st.incomplete += partial;
        const size_t n = std::min<size_t>(got.size(), recorded->words.size());
        st.words += n;
        // IB relocation is allowed: the two address words of a CP_INDIRECT_BUFFER packet are not compared (their number is reported)
        std::vector<bool> addr(n, false);
        unsigned gotIbs = 0;
        for (size_t i = 0; i + 3 < n; ++i) if (recorded->words[i] == 0x70bf8003) {addr[i + 1] = addr[i + 2] = true; i += 3;}
        for (size_t i = 0; i + 3 < got.size(); ++i) if (got[i] == 0x70bf8003) {++gotIbs; i += 3;}
        st.ibs_ok += gotIbs == recorded->ibs.size();
        for (size_t i = 0; i < n; ++i) {
            if (got[i] == recorded->words[i]) ++st.exact;
            else if (addr[i]) ++st.ib_words;
            else {++st.other_mismatch; if (st.notes.size() < 60) {char b[160]; std::snprintf(b, sizeof b, "fence %u word %zu recorded %08x replay %08x", recorded->fence, i, recorded->words[i], got[i]); st.notes.push_back(b);}}
        }
    };
    for (; next <= subs.back().fence; ++next) {
        if (stopBeforeStuck && next == stuckFence + 1) break;
        while (k < subs.size() && subs[k].fence < next) ++k;
        // a record without an IB (the board's own CP init and NOP submissions before publication) did not come through a client: filler, not compared
        // (or whose IBs lie below the client window: the kernel connection's self-tests, which a user client cannot address)
        // or that open with CP_SMMU_TABLE_UPDATE (70940004 right after the two header words): the board's CP table-switch check at publication (table mode 2, then the phone fell back to mode 1)
        auto client = [](const Sub &s) {
            if (s.ibs.empty() || (s.words.size() > 2 && s.words[2] == 0x70940004u)) return false;
            for (auto &i : s.ibs) if (i.first < GpuClientVaStart) return false;
            return true;
        };
        const bool have = k < subs.size() && subs[k].fence == next && client(subs[k]);
        size_t n = k < subs.size() ? k : subs.size() - 1;
        while (!client(subs[n]) && n > 0) --n;
        while (!client(subs[n]) && n + 1 < subs.size()) ++n;
        const Sub &near = have ? subs[k] : subs[n];
        doSub(near.ibs, have ? &subs[k] : nullptr, next);
        advance(have && k + 1 < subs.size() ? 1000 : 1000);
        cpRun();
    }
    return c;
}
static void printCheck(const Stats &st) {
    report("REPLAY_SUBMISSIONS_RECORDED", st.recorded); report("REPLAY_SUBMISSIONS_FILLER", st.filler);
    report("REPLAY_FENCE_MATCH", st.fence_ok); report("REPLAY_WORDCOUNT_MATCH", st.count_ok); report("REPLAY_IBCOUNT_MATCH", st.ibs_ok);
    report("REPLAY_INCOMPLETE_RECORDS", st.incomplete);
    report("REPLAY_WORDS_COMPARED", st.words); report("REPLAY_WORDS_EXACT", st.exact); report("REPLAY_WORDS_IB_ADDRESS_ONLY", st.ib_words);
    report("REPLAY_WORDS_OTHER_MISMATCH", st.other_mismatch);
    for (auto &n : st.notes) std::printf("REPLAY_NOTE %s\n", n.c_str());
}
static void printState(const char *tag, Client *c) {
    char key[64];
    auto K = [&](const char *s) {std::snprintf(key, sizeof key, "%s_%s", tag, s); return key;};
    report(K("OBJECTS_LIVE"), c && c->conn.core_ ? c->conn.core_->liveObjects() : 0);
    report(K("VMS_LIVE"), context->liveVms());
    report(K("OUTSTANDING"), execbuf.outstanding());
    report(K("CONN_LIVE"), c && c->conn.live_);
    report(K("ROW0_TAKEN"), g.rows[0]);
    report(K("CLOSED"), g.closed);
    report(K("RING_POISONED"), ring.poisoned()); report(K("SUBMIT_POISONED"), execbuf.poisoned());
}

int main(int argc, char **argv) {
    if (argc != 3) {std::fprintf(stderr, "usage: check-gpu-replay <input.txt> <check|s1|s2|s3|s4|s5>\n"); return 2;}
    load(argv[1]);
    const std::string mode = argv[2];
    if (subs.empty() || !stuckFence) {std::fprintf(stderr, "replay: the input has no submissions or no stuck fence\n"); return 2;}
    gHaltWriteFaults = std::getenv("REPLAY_ASSUME_HALT_WRITE_FAULT") != nullptr;
    if (!setup()) return 2;
    Stats st;
    if (mode == "check") {
        Client *c = replayAll(st, true);
        printCheck(st);
        report("REPLAY_PENDING_AT_END", execbuf.outstanding());
        (void)c;
        return 0;
    }
    // s1..s4: the fence the log shows stuck is submitted last and never retires
    Client *c = replayAll(st, false);
    report("STUCK_FENCE", stuckFence); report("LAST_SUBMITTED", ring.lastSubmitted());
    { uint32_t w = 0; ring.fenceValue(&w); report("FENCE_WRITTEN", w); }
    // the render server polls the stuck fence as Publish's WaitFence does (a zero-timeout wait per poll, a pause of the board's between), for REPLAY_POLL_MS
    {
        const uint64_t until = gNow + 1000ull * (std::getenv("REPLAY_POLL_MS") ? std::strtoull(std::getenv("REPLAY_POLL_MS"), nullptr, 10) : 3000);
        const NativeAdrenoAbiWaitFence poll{stuckFence, 0};
        NativeAdrenoAbiWaitFence out{};
        unsigned polls = 0, timeouts = 0;
        for (; gNow < until; ++polls) {
            if (c->call(NativeAdrenoMethodWaitFence, &poll, &out) != kIOReturnTimeout) break;
            ++timeouts;
            cidle(nullptr);
        }
        report("POLLS", polls); report("POLL_TIMEOUTS", timeouts);
        report("POLL_STALL_KICKS", native_adreno_unstick[0]); report("POLL_STALL_DRAINS", native_adreno_unstick[4]);
        report("POLL_RING_POISONED", ring.poisoned());
    } report("OUTSTANDING_BEFORE", execbuf.outstanding());
    if (mode == "s1" || mode == "s2") {   // the client dies with the stuck job pending: clientClose
        const uint64_t t0 = gNow;
        const IOReturn rc = c->conn.clientClose();
        reporth("CLOSE_STATUS", real(rc)); report("CLOSE_ELAPSED_US", gNow - t0); report("LOCK_HOLD_MAX_US", g.hold_max);
        report("CLOSE_TIME_RIGHT", close_ms[0] == 1 && close_ms[1] == (gNow - t0) / 1000 && close_ms[1] && close_ms[3] == close_ms[1]);   // gr2b
        report("TEARDOWN_FAILED", teardown_stats[0]); report("TEARDOWN_PENDING", teardown_stats[4]); report("TEARDOWN_STEP", teardown_stats[2]);
        report("STALL_KICKS", native_adreno_unstick[0]); report("STALL_DRAINS", native_adreno_unstick[4]);
        printState("AFTER_CLOSE", c);
        return 0;
    }
    if (mode == "s3") {   // respawn: the old connection died (its close ran, as in s1), a new backboardd mounts
        const IOReturn rc = c->conn.clientClose();
        reporth("CLOSE_STATUS", real(rc));
        Client *n = new Client;
        std::snprintf(n->conn.name_, sizeof n->conn.name_, "backboardd");
        const IOReturn open = n->conn.newUserClient();
        reporth("RESPAWN_OPEN_STATUS", real(open));
        report("MOUNT_FAIL_STAGE", mount_fail[0]); reporth("MOUNT_FAIL_STATUS", real(IOReturn(mount_fail[1]))); report("MOUNT_FAIL_COUNT", mount_fail[3]);
        if (ClientRecord *r = clientRecord("backboardd")) {report("CLIENT_OPENS", r->opens); report("CLIENT_REFUSED", r->refused); report("CLIENT_CLOSES", r->closes); reporth("CLIENT_LAST_REFUSAL", real(IOReturn(r->last_refusal)));}
        report("RING_POISONED", ring.poisoned()); report("SUBMIT_POISONED", execbuf.poisoned());
        return 0;
    }
    if (mode == "s4") {   // hangcheck every 500 ms for 220 s simulated with the stuck fence pending; the inputs of every tick are printed
        // hangCheck's own state (hang_fence_, progress_retries_) is private; the public inputs it decides on are printed every tick, and whether the CP's
        // progress words (what madeProgress compares) changed since the tick before
        unsigned hangs = 0, ticks = 0, progressTicks = 0;
        uint32_t before[6] = {};
        const uint64_t began = gNow, until = gNow + 220ull * 1000000;
        while (gNow < until) {
            advance(500000); cpRun();
            bool hung = false;
            const IOReturn r = hangTick(&hung);
            const uint32_t last = ring.lastSubmitted();
            uint32_t fence = 0, state[6] = {};
            ring.fenceValue(&fence); ring.progressState(state);
            bool changed = false;
            for (int i = 0; i < 6; ++i) changed |= state[i] != before[i];
            std::memcpy(before, state, sizeof before);
            ++ticks; progressTicks += changed;
            if (hung) ++hangs;
            std::printf("TICK %u t_ms %llu last_submitted %u observed_fence %u status 0x%x hung %d progress_changed %d words %08x %08x %08x %08x %08x %08x\n", ticks,
                        (unsigned long long)((gNow - began) / 1000), last, fence, uint32_t(r), hung, changed, state[0], state[1], state[2], state[3], state[4], state[5]);
        }
        report("HANG_TICKS", ticks); report("HANGS", hangs); report("PROGRESS_CHANGED_TICKS", progressTicks);
        report("HANGCHECK_HANGS_STAT", execbuf.stats().hangs);
        report("RING_POISONED", ring.poisoned()); report("SUBMIT_POISONED", execbuf.poisoned());
        return 0;
    }
    if (mode == "s5") {   // G7f-2j: a second connection closes while the first client's stuck job is outstanding, then the hangcheck retries it
        Client *n = connect("SpringBoard");
        report("SECOND_OPENED", n != nullptr);
        if (!n) return 0;
        const IOReturn rc = n->conn.clientClose();
        reporth("CLOSE_STATUS", real(rc)); report("TEARDOWN_STEP", teardown_stats[2]); report("TEARDOWN_PENDING", teardown_stats[4]);
        for (unsigned tick = 0; tick < 20; ++tick) {advance(500000); cpRun(); lockLock(); reap(); lockUnlock();}
        report("RETRIES", teardown_stats[5]); report("RETRY_STEP", teardown_stats[2]); reporth("RETRY_STATUS", real(IOReturn(teardown_stats[1])));
        report("SECOND_CONN_LIVE", n->conn.live_); report("SECOND_RELEASED", n->conn.torn_ & 1);
        report("RING_POISONED", ring.poisoned()); report("SUBMIT_POISONED", execbuf.poisoned());
        return 0;
    }
    std::fprintf(stderr, "replay: unknown mode %s\n", mode.c_str());
    return 2;
}
