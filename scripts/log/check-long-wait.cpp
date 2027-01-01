// SPDX-License-Identifier: BSD-2-Clause-Patent
// g9a-nm-fix-1 (check-long-wait.py): a caller's GPU wait over the real driver (submit, ring, VM, recover of test_hang.cpp's phone; runCore's own wait code: wait.inc;
// NativeAdrenoLongWait.h) and the real board half (AmethystGpuLongWait.h, g7fIdle: idle.inc). Threads and time are real. Played: the GPU, the kernel's lock and sleep.
#define main hang_main
#include "test_hang.cpp"
#undef main
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include "NativeAdrenoUserClient.h"
#include "AmethystGpuG7d.h"
constexpr IOReturn kIOReturnAborted = 99;
static std::string gOut; static std::mutex gOutLock;
static void IOLog(const char *f, ...) {char b[900]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); std::lock_guard<std::mutex> g(gOutLock); gOut += b;}
static uint64_t gArg = 8186201110519ull;
static bool PE_parse_boot_argn(const char *, void *v, int size) {if (size == 8) memcpy(v, &gArg, 8); else {uint32_t x = uint32_t(gArg); memcpy(v, &x, 4);} return true;}
static uint64_t realUs() {return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
// the kernel's lock: knows who holds it, for how long at most, and whether anybody slept with it
struct IOLock {std::timed_mutex m; std::atomic<uint64_t> since{0}, longest{0};};
static thread_local int tHolds; static std::atomic<unsigned> gSleptHolding{0}, gGateInReset{0};
static void got(IOLock *l) {++tHolds; l->since = realUs();}
static void IOLockLock(IOLock *l) {l->m.lock(); got(l);}
static bool IOLockTryLock(IOLock *l) {if (!l->m.try_lock()) return false; got(l); return true;}
static void IOLockUnlock(IOLock *l) {const uint64_t h = realUs() - l->since; if (h > l->longest) l->longest = h; --tHolds; l->m.unlock();}
static void rest(uint64_t us) {if (tHolds) ++gSleptHolding; std::this_thread::sleep_for(std::chrono::microseconds(us));}
static void realDelay(unsigned us) {rest(us);}
static void realSleep(unsigned ms) {rest(ms * 1000ull);}
#define IODelay realDelay
#define IOSleep realSleep
// the board
static std::atomic<bool> gInReset{false}, gGxLost{false}; static std::atomic<int> gShutdown{0}; static thread_local const std::atomic<bool> *tKilled;
volatile bool gG7fClosed; static ag7f_idle gG7fIdle; static ag7f_result amethyst_gpu_g7f;
static uint64_t g4fNow(void *) {return realUs();}
static unsigned g5dGate(void *) {if (gInReset) ++gGateInReset; return gGxLost ? 1u : 0u;}
extern "C" {int current_thread_aborted(void) {return tKilled && *tKilled;} int get_system_inshutdown(void) {return gShutdown;}}
#include "idle.inc"
// the driver's half
// as private as the real one: friends.inc = the real class's own "friend struct" lines; waitCall stands for runCore, the rest is the test
class AGXDeviceUserClient {
protected:
    bool live_ = true; NativeAdrenoUserClient *core_ = nullptr;
#include "friends.inc"
    friend struct Case; friend int main(int, char **); friend IOReturn waitCall(AGXDeviceUserClient *, uint32_t, const void *, size_t, void *, size_t);
};
static struct {IOLock *lock; NativeAdrenoRingClock clock;} g;
#include "wait.inc"
#include "AmethystGpuLongWait.h"
static uint64_t gStuck; static uint64_t now0(void *) {return gStuck;}

struct Case {
    Rig *r; IOLock lock; AGXDeviceUserClient me, other; NativeAdrenoUserClient core, core2; uint32_t fence = 0;
    explicit Case(bool on, uint64_t (*now)(void *) = nullptr) {
        gArg = on ? 8186201110519ull : 8186201110519ull - (1ull << 41);
        r = rig(1, 0); gG7fClosed = false; gGxLost = false; gShutdown = 0; gInReset = false; gG7fIdle = {}; amethyst_gpu_g7f = {}; gSleptHolding = 0; gGateInReset = 0;
        native_adreno_wait_stats = {}; for (auto &v : native_adreno_wait_outer) v = 0;
        g.lock = &lock; g.clock = {nullptr, now ? now : g4fNowDriver, g7fIdle};
        CHECK(!core.open(NativeAdrenoAbiVersion, &r->bb.vm, &r->submit, &r->ring, 32, 40)); CHECK(!core2.open(NativeAdrenoAbiVersion, &r->sb.vm, &r->submit, &r->ring, 32, 40));
        me.core_ = &core; other.core_ = &core2; gOut.clear(); alw_setup(); CHECK(gAlwOn == on);
        cp.hangs = {r->bb.iova}; CHECK(!send(r, r->bb, &fence));   // backboardd's job: runs until the GPU is let go
    }
    static uint64_t g4fNowDriver(void *) {return realUs();}
    IOReturn wait(uint64_t ms, uint64_t *took, AGXDeviceUserClient *who = nullptr, uint32_t f = 0) {
        const NativeAdrenoAbiWaitFence q = {f ? f : fence, ms == ~0ull ? ~0ull : ms * 1000000ull}; const uint64_t a = realUs(); const IOReturn s = waitCall(who ? who : &me, NativeAdrenoMethodWaitFence, &q, sizeof q, nullptr, 0); *took = realUs() - a; return s;
    }
    void finish() {std::lock_guard<std::timed_mutex> l(lock.m); cp.hangs.clear(); cpRun();}   // the GPU ends the job
    // one waiter on its own thread, something happens after `ms`; the time from there to the wait's end
    IOReturn during(uint64_t limit_ms, uint64_t after_ms, const std::function<void()> &what, uint64_t *late, uint64_t *took, const std::atomic<bool> *killed = nullptr) {
        IOReturn s = -1; uint64_t ended = 0; std::thread t([&] {tKilled = killed; s = wait(limit_ms, took); ended = realUs();});
        std::this_thread::sleep_for(std::chrono::milliseconds(after_ms)); const uint64_t at = realUs(); what(); t.join(); *late = ended > at ? ended - at : 0; return s;
    }
};
static std::string gRow;
static void row(unsigned t) {gOut.clear(); alw_second(t); gRow = gOut;}
static IOReturn slowReset(void *, NativeAdrenoRing *ring, uint32_t done) {gInReset = true; std::this_thread::sleep_for(std::chrono::milliseconds(120)); gInReset = false; return ring->restart(done);}
// the driver's own 500 ms thread, its time shortened to 5 ms a look; how many looks until the hang is seen
static unsigned looks(Case &c) {
    for (unsigned n = 1; n <= 20; ++n) {std::this_thread::sleep_for(std::chrono::milliseconds(5)); bool hung = false; IOLockLock(&c.lock); const IOReturn s = c.r->submit.hangCheck(&hung); IOLockUnlock(&c.lock); CHECK(!s); if (hung) return n;}
    return 0;
}
int main(int argc, char **argv) {
    const std::string c = argc > 1 ? argv[1] : ""; const uint64_t ms = argc > 2 ? strtoull(argv[2], nullptr, 10) : 0; uint64_t took = 0, late = 0;
    if (c == "job") {   // a job of ms: the wait lasts that long and succeeds, and everybody else gets the lock meanwhile
        Case k(true); std::atomic<bool> stop{false}; uint64_t calls = 0, worst = 0;
        std::thread busy([&] {while (!stop) {const uint64_t a = realUs(); IOLockLock(&k.lock); const uint64_t d = realUs() - a; if (d > worst) worst = d; ++calls; IOLockUnlock(&k.lock); std::this_thread::sleep_for(std::chrono::microseconds(500));}});
        const IOReturn s = k.during(60000, ms, [&] {k.finish();}, &late, &took); stop = true; busy.join();
        CHECK(s == kIOReturnSuccess && took >= ms * 1000 - 1000 && late < 30000); CHECK(calls > ms / 4 && worst < 20000 && !gSleptHolding);
        const auto &n = native_adreno_wait_stats; CHECK(n.waits == 1 && n.ended[NAW_DONE] == 1 && !n.wrong && n.over50 == (ms > 50) && n.over100 == (ms > 100) && n.over500 == (ms > 500) && n.longest_us + 1000 >= ms * 1000);
        row(300); CHECK(gRow.find("verdict 1\n") != std::string::npos && gRow.find("waits 1, longest") != std::string::npos);
        printf("ok: %llu ms, other calls meanwhile %llu, none waited over %llu us\n", (unsigned long long)took / 1000, (unsigned long long)calls, (unsigned long long)worst);
    } else if (c == "time") {   // the GPU takes longer than asked: Timeout, not before the time
        Case k(true); CHECK(k.wait(200, &took) == kIOReturnTimeout && took >= 200000 && took < 260000 && !native_adreno_wait_stats.wrong && native_adreno_wait_stats.ended[NAW_TIME] == 1);
        CHECK(k.wait(0, &took) == kIOReturnTimeout && native_adreno_wait_stats.waits == 1); printf("ok\n");   // a poll stays a poll
    } else if (c == "reset" || c == "failedreset") {   // never ends; another thread's job, waited for too, hangs: the reset ends both at once, while it still runs
        Case k(true); uint32_t f2 = 0; CHECK(!send(k.r, k.r->sb, &f2)); IOReturn s2 = -1; uint64_t took2 = 0; std::thread t([&] {s2 = k.wait(~0ull, &took2, &k.other, f2);});
        NativeAdrenoRecovery out{}; const bool fails = c == "failedreset";
        const IOReturn s = k.during(~0ull, 300, [&] {IOLockLock(&k.lock); (void)k.r->submit.recover(fails ? [](void *, NativeAdrenoRing *, uint32_t) -> IOReturn {std::this_thread::sleep_for(std::chrono::milliseconds(120)); return kIOReturnIOError;} : slowReset, nullptr, &ringclock, &out); IOLockUnlock(&k.lock);}, &late, &took);
        t.join(); CHECK(s == kIOReturnAborted && s2 == kIOReturnAborted && late < 60000 && took2 < 400000 && !gGateInReset && native_adreno_wait_stats.ended[NAW_RESET] == 2);
        if (!fails) CHECK(!k.wait(1000, &took, &k.other, f2));   // and a new wait for the job that ran again is answered
        printf("ok: both waits ended %llu us after the reset began (it took 120 ms)\n", (unsigned long long)late);
    } else if (c == "dies") {   // also while the lock is held by somebody else
        Case k(true); std::atomic<bool> dead{false}, free{false}; std::thread holder([&] {std::this_thread::sleep_for(std::chrono::milliseconds(250)); IOLockLock(&k.lock); while (!free) std::this_thread::sleep_for(std::chrono::milliseconds(1)); IOLockUnlock(&k.lock);});
        const IOReturn s = k.during(~0ull, 300, [&] {dead = true;}, &late, &took, &dead); free = true; holder.join();
        CHECK(s == kIOReturnAborted && late < 30000 && native_adreno_wait_stats.ended[NAW_KILLED] == 1); printf("ok: %llu us\n", (unsigned long long)late);
    } else if (c == "shutdown") {
        Case k(true); const IOReturn s = k.during(~0ull, 300, [&] {gShutdown = 1;}, &late, &took); CHECK(s == kIOReturnAborted && late < 30000 && native_adreno_wait_stats.ended[NAW_SHUTDOWN] == 1); printf("ok: %llu us\n", (unsigned long long)late);
    } else if (c == "closed" || c == "gx" || c == "service") {
        Case k(true); const IOReturn s = k.during(~0ull, 300, [&] {if (c == "gx") gGxLost = true; else if (c == "service") gG7fClosed = true; else {IOLockLock(&k.lock); k.me.live_ = false; IOLockUnlock(&k.lock);}}, &late, &took);
        CHECK(s == kIOReturnNotReady && late < 30000 && native_adreno_wait_stats.ended[c == "closed" ? NAW_CLOSED : NAW_STOPPED] == 1); CHECK((amethyst_gpu_g7f.stop == AG7F_GX) == (c == "gx")); printf("ok: %llu us\n", (unsigned long long)late);
    } else if (c == "hang") {   // found in the same number of looks with nobody waiting, and with four waits that never end
        unsigned n[2];
        for (int w = 0; w < 2; ++w) {
            Case k(true); std::thread t[4]; if (w) for (auto &x : t) x = std::thread([&] {uint64_t d; CHECK(k.wait(~0ull, &d) == kIOReturnAborted);});
            if (w) std::this_thread::sleep_for(std::chrono::milliseconds(80));
            n[w] = looks(k); NativeAdrenoRecovery out{}; IOLockLock(&k.lock); CHECK(!k.r->submit.recover(reset, nullptr, &ringclock, &out)); IOLockUnlock(&k.lock); CHECK(out.guilty == &k.r->bb.vm); if (w) for (auto &x : t) x.join();
        }
        CHECK(n[0] && n[0] == n[1] && n[0] == NativeAdrenoHangChecks); printf("ok: %u looks without a wait, %u with four endless ones\n", n[0], n[1]);
    } else if (c == "clock") {   // a clock that stands still: an error, counted as -892, not an endless wait
        Case k(true, now0); CHECK(k.wait(~0ull, &took) == kIOReturnAborted && native_adreno_wait_stats.wrong == 1); row(7); CHECK(gRow.find("code -892\n") != std::string::npos); row(8); CHECK(gRow.empty()); printf("ok\n");
    } else if (c == "off") {   // without the bit: the old loop, which ends a 95 ms wait after 50 ms
        Case k(false); CHECK(!native_adreno_long_wait && gOut.find("asked for 0\n") != std::string::npos); const IOReturn s = k.during(60000, 95, [&] {k.finish();}, &late, &took);
        CHECK(s == kIOReturnTimeout && took >= 45000 && took < 75000 && !native_adreno_wait_stats.waits && native_adreno_wait_outer[0] == 1); row(300); CHECK(gRow.empty()); printf("ok: ended after %llu us, as in g9a-wait\n", (unsigned long long)took);
    } else CHECK(!"no such case");
    return 0;
}
