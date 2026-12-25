// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test (check-boot1.py names): the sample's app name and the closing app's time, as the log prints them. The driver's own functions, cut out of
// NativeAdrenoPublish.cpp by check-boot1.py (names.inc, close.inc), over the real submit/ring/VM code of test_hang.cpp's phone; the row printers are the board's.
#define main hang_main
#define native_adreno_vm_owner rig_owner
#include "test_hang.cpp"
#undef native_adreno_vm_owner
#undef main
#include <stdarg.h>
#include <string>
#include <functional>
static std::string out;
__attribute__((format(printf, 1, 2))) static void hostLog(const char *f, ...) {char b[2048]; va_list a; va_start(a, f); const int n = vsnprintf(b, sizeof b, f, a); va_end(a); CHECK(n > 0 && (size_t)n < sizeof b); out += b;}
#define AGC2_LOG hostLog
#define IOLog hostLog
#include "AmethystGpuCapture.h"
static bool has(const std::string &s) {return out.find(s) != std::string::npos;}
extern "C" uint64_t (*native_adreno_vm_now_us)(void);
static uint64_t nowUs() {return clock_us;}
// ---- what the cut code reaches for ----
static bool locked;
static std::function<void()> onSleep;
static unsigned sleeps;
static int theLock;
static int selfPid;
#define proc_selfpid() selfPid
#define IOLockLock(l) do {CHECK((l) == &theLock && !locked); locked = true;} while (0)
#define IOLockUnlock(l) do {CHECK((l) == &theLock && locked); locked = false;} while (0)
#define IOSleep(ms) do {CHECK(!locked); ++sleeps; clock_us += (ms) * 1000u; if (onSleep) onSleep();} while (0)
static struct {bool published = true; NativeAdrenoVm *vm = nullptr; NativeAdrenoSubmit *submit = nullptr; int *lock = &theLock; NativeAdrenoRingClock clock{};} g;
#include "names.inc"
static struct AGXDeviceUserClient *gMailboxOwner;
struct AGXDeviceUserClient {
    IOReturn result = 0; uint64_t takes = 0; unsigned views = 0, retains = 0, releases = 0, ended = 0;
    void dropViews(uint32_t) {CHECK(!locked); ++views;}
    IOReturn teardown(uint32_t, uint32_t *step) {CHECK(locked); clock_us += takes; *step = result ? 1 : 0; return result;}
    void retain() {++retains;} void release() {CHECK(!locked); ++releases;} void terminate() {CHECK(!locked); ++ended;}
    IOReturn clientClose();
};
extern "C" {volatile uint32_t native_adreno_teardown[8];}
#include "close.inc"
static void lateRow(uint32_t late) {
#include "late.inc"
}
// ---- one app connects as mount() does it, sends as a process does, is sampled ----
static void connect(Client &c, const char *comm, int pid) {gSelf = comm;   /* proc_selfname copies at most size - 1 bytes and a zero, as the kernel's */ selfPid = pid; char name[20]{}; proc_selfname(name, sizeof name); locked = true; noteVmName(&c.vm, name); locked = false;}
static uint32_t sent;
static void job(Rig *r, Client &c, int pid) {selfPid = pid; CHECK(!send(r, c, &sent));}
static bool sample(Rig *r, Client &c, int pid, std::function<void()> later = nullptr) {   // the look waits for a job of c that has just begun
    std::memset((void *)&native_adreno_watched, 0, sizeof native_adreno_watched);
    cp.hangs.clear(); job(r, r->bb, 52); sleeps = 0;
    onSleep = [&] {if (sleeps == 2) {cp.hangs = {c.iova}; job(r, r->bb, 52); job(r, c, pid); if (later) later();}};
    const bool looked = native_adreno_healthy_look(50); onSleep = nullptr; CHECK(!locked);
    if (looked) {out.clear(); agc2_sample_row(&native_adreno_watched.sample, 780);}
    return looked;
}
static uint32_t regs0(uint32_t reg) {return reg == NAC_APERTURE ? 0x3000u : 0u;}
static int nread(uint32_t reg, uint32_t *v) {*v = regs0(reg); return 0;}
static int nwrite(uint32_t, uint32_t) {return 0;}
static Rig *fresh() {
    Rig *r = rig(1, 0);
    native_adreno_watch = NAC_WATCH_CAPTURE; native_adreno_capture_io = {nread, nwrite}; native_adreno_vm_now_us = nowUs;
    std::memset((void *)gVmNames, 0, sizeof gVmNames); gVmNamesUsed = 0; g.vm = &r->kernel.vm; g.submit = &r->submit; g.clock = ringclock;
    connect(r->bb, "backboardd", 52);
    return r;
}
static void ended(Rig *r, Client &c) {cp.hangs.clear(); cpRun(); CHECK(!r->submit.forgetVm(&c.vm, &ringclock, 2000000));}
int main() {
    // 1. a normal app: its own name and process id, not those of whoever sent before it
    Rig *r = fresh();
    connect(r->web, "MobileNotes", 401);
    CHECK(sample(r, r->web, 401) && has("fence " + std::to_string(sent) + " of MobileNotes (pid 401) base"));
    // 2. the app exits right after the look: the row still says who it was, also when the next app gets its old address
    const NacSample kept = native_adreno_watched.sample;
    ended(r, r->web); connect(r->web, "Preferences", 402);
    out.clear(); agc2_sample_row(&kept, 780); CHECK(has(" of MobileNotes (pid 401) "));
    CHECK(sample(r, r->web, 402) && has(" of Preferences (pid 402) ") && !has("MobileNotes"));
    // 3. it exits during the look: no job of it is left, so nobody is named; the look ends by itself after its 50 ms
    ended(r, r->web); connect(r->web, "Gone", 403);
    CHECK(!sample(r, r->web, 403, [&] {ended(r, r->web);}) && sleeps == 51 && !native_adreno_watched.sample.done);
    // 4. no name: "?", never an empty or an older one
    connect(r->web, "", 404);
    CHECK(sample(r, r->web, 404) && has(" of ? (pid 404) ")); ended(r, r->web);
    // 5. a very long one: cut to 19 characters, ended by a zero, nothing after it touched
    connect(r->web, "com.apple.WebKit.GPU.a-name-that-does-not-end-here-0123456789", 405); connect(r->sb, "SpringBoard", 27);
    CHECK(sample(r, r->web, 405) && has(" of com.apple.WebKit.GP (pid 405) ")); ended(r, r->web);
    CHECK(sample(r, r->sb, 27) && has(" of SpringBoard (pid 27) ")); ended(r, r->sb);
    {char all[20]; std::memset(all, 'x', sizeof all); locked = true; noteVmName(&r->app.vm, all); locked = false; CHECK(strlen(native_adreno_vm_owner(&r->app.vm)) == 19);}   // a name without its zero
    // 6. the table is full (128 connections in a boot): a returning address gets the new name, a new address "?"; never the exited app's
    r = fresh(); static char places[126]; connect(r->web, "Exited", 410);
    static const char other[20] = "Other"; for (char &p : places) {locked = true; noteVmName(&p, other); locked = false;}
    CHECK(gVmNamesUsed == 128);
    CHECK(sample(r, r->web, 410) && has(" of Exited (pid 410) ")); ended(r, r->web);
    connect(r->web, "NewApp", 411); connect(r->sb, "Late", 412);
    CHECK(gVmNamesUsed == 128 && sample(r, r->web, 411) && has(" of NewApp (pid 411) ") && !has("Exited")); ended(r, r->web);
    CHECK(sample(r, r->sb, 412) && has(" of ? (pid 0) ") && !nah_bannable(native_adreno_vm_owner(&r->sb.vm))); ended(r, r->sb);
    // 7. the closing app's time: the lock's hold only; the last, when it ended, the longest
    out.clear(); lateRow(1); CHECK(out.empty());   // nobody closed yet: no row
    g.clock = ringclock; clock_us = 5000000;
    AGXDeviceUserClient a; a.takes = 37000; CHECK(!a.clientClose() && a.ended == 1 && a.views == 1 && !locked);
    lateRow(2); CHECK(has("late frame 2: the last closing app held the driver 37 ms, until uptime 5037 ms"));
    AGXDeviceUserClient b; b.takes = 400; clock_us = 9000000; gMailboxOwner = &b; CHECK(!b.clientClose() && b.releases == 1 && !gMailboxOwner);   // under 1 ms: 0, and the longest stays
    out.clear(); lateRow(3); CHECK(has("held the driver 0 ms, until uptime 9000 ms") && native_adreno_close_ms[0] == 2 && native_adreno_close_ms[3] == 37);
    AGXDeviceUserClient stuck; stuck.result = kIOReturnTimeout; stuck.takes = 2000000; clock_us = 10000000;   // it could not finish: its 2 s count too, and it waits for the retry
    CHECK(stuck.clientClose() == kIOReturnTimeout && !stuck.ended && stuck.retains == 1 && native_adreno_teardown[4] == 1);
    out.clear(); lateRow(4); CHECK(has("held the driver 2000 ms, until uptime 12000 ms") && native_adreno_close_ms[3] == 2000);
    CHECK(!a.clientClose() && a.ended == 2 && native_adreno_close_ms[0] == 4);   // a process that exits closes a second time: harmless
    g.clock.now_us = nullptr; CHECK(!b.clientClose() && native_adreno_close_ms[0] == 4);   // no clock: no value rather than a wrong one
    std::printf("PASS gr2b names: the sample's app (normal, exited after and during the look, no name, very long, full table) and the closing app's time (37 ms, 0 ms, stuck 2000 ms, no clock)\n");
    return 0;
}
