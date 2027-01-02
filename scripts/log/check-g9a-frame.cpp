// g9a-wait, check-g9a-frame.py: does the -886 rule see a frame that NATIVEMETAL finished? Real, cut out of the sources by the script: the shipped NativeMetal's
// display thread (Link::method, serveOne: nm.inc), the accelerator's tunnel (tunnel.inc), the display's hand-off (gop1.inc, gop2.inc, NativeGOPSwap.h), the driver's
// plugin choice (driver.inc) and the board's rows (AmethystGpuPlugin.h). Played: time, iOS bringing frames, and the GPU copy itself. No Turnip exists here.
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
static std::string out; static uint64_t gMs = 1000; static const char *gName = "backboardd"; static bool gLateIsLost;
static void IOLog(const char *f, ...) {char b[900]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); out += b;}
static void need(bool ok, const char *w) {if (!ok) {printf("FAIL %s at %.1f s\n%s", w, double(gMs) / 1000.0, out.c_str()); exit(1);}}
static bool PE_parse_boot_argn(const char *n, void *v, int size) {const uint64_t arg = 1589131343863ull; if (strcmp(n, "amethyst-webkit-lc") || size != 8) return false; memcpy(v, &arg, 8); return true;}
typedef int IOReturn; typedef unsigned UInt32; typedef int task_t;
enum : IOReturn {kIOReturnSuccess = 0, kIOReturnTimeout = int(0xe00002d6), kIOReturnNotReady = int(0xe00002d8), kIOReturnNoMemory = int(0xe00002bd), kIOReturnBadArgument = int(0xe00002c2), kIOReturnNotPermitted = int(0xe00002e2), kIOReturnUnsupported = int(0xe00002c7)};
struct IOLock {int held;}; static IOLock gLocks[2]; static int gLockCount;
static IOLock *IOLockAlloc() {return &gLocks[gLockCount++];}
static void IOLockLock(IOLock *l) {need(!l->held++, "lock taken twice");}
static void IOLockUnlock(IOLock *l) {need(!--l->held, "lock given back twice");}
static uint64_t mach_absolute_time() {return gMs * 1000000u;}
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) {*ns = t;}
enum {kMillisecondScale = 1000000, THREAD_ABORTSAFE = 0, THREAD_AWAKENED = 0, THREAD_TIMED_OUT = 1, kIOMapAnywhere = 1};
static void clock_interval_to_deadline(uint32_t n, uint32_t scale, uint64_t *d) {*d = mach_absolute_time() + uint64_t(n) * scale;}
typedef void *thread_call_param_t; struct Call {uint64_t at; thread_call_param_t p;}; typedef Call *thread_call_t; static Call gTimer;
static void thread_call_enter1_delayed(thread_call_t c, thread_call_param_t p, uint64_t d) {c->at = d; c->p = p;}
struct IOMemoryMap {uint64_t getVirtualAddress() {return 0x4000;} uint64_t getLength() {return 13234560;} void release() {}};
struct IOMemoryDescriptor {int refs = 1; void retain() {++refs;} void release() {need(--refs > 0, "frame memory given back twice");} IOMemoryMap *createMappingInTask(task_t, uint64_t, int) {static IOMemoryMap m; return &m;}};
#define OSSafeReleaseNULL(x) do {if (x) (x)->release(); (x) = nullptr;} while (0)
struct OSObject {std::string s; void retain() {} void release() {}};
struct OSString : OSObject { static OSString *withCString(const char *c) {static OSString pool[2]; static int n; OSString *o = &pool[n++ % 2]; o->s = c; return o;}};
extern "C" {
int proc_selfpid(void) {return 52;}
void proc_selfname(char *b, int size) {snprintf(b, size_t(size), "%s", gName);}
void proc_name(int, char *b, int size) {snprintf(b, size_t(size), "backboardd");}
void proc_signal(int, int) {}
void native_adreno_health(uint32_t o[8]) {o[6] = 0;}
bool native_adreno_fences(uint32_t *s, uint32_t *r) {*s = *r = 75 + (gMs > 27000 ? 22 : 0); return true;}
volatile uint32_t native_adreno_hang_fence, native_legacy_cpu_shown, native_gop_overdue_rows, native_legacy_backlog;
volatile uint64_t native_gop_gpu_offers, native_gop_gpu_completions, native_gop_gpu_failures, native_gop_gpu_abandoned, native_gop_gpu_expired, native_gop_gpu_refused_off, native_gop_gpu_refused, native_gop_gpu_stale,
    native_gop_gpu_last_done, native_gop_gpu_counted_failures, native_gop_handoff_refused, native_gop_wait_stats[7];
volatile uint32_t native_gop_gpu_off, native_gop_held, native_gop_copy_out;
extern volatile uint64_t native_adreno_busy[16] __attribute__((weak));
int native_adreno_turn_snapshot(char *, unsigned, unsigned) __attribute__((weak));
extern volatile uint32_t native_adreno_teardown[8] __attribute__((weak));
void native_legacy_gpu_complete(void *, int status) {if (status) native_legacy_cpu_shown = native_legacy_cpu_shown + 1;}   // the display then copies the frame itself
void native_legacy_gpu_stale(void *) {}
}
#include "NativeGOPWire.h"
#include "NativeGOPSwap.h"
#include "NativeGOPGate.h"
#include "NativeGOPRow.h"
#include "NativeGOPTiming.h"
#include "NativeGOPDamage.h"
#define G8D_WIRE 1
#define G8D_RAW_ROWS 0u
#define NGP_OVERDUE_ROWS 8u
static uint32_t ngpOverdueRows, g8dRawRows; static NgdState g8dDamage; static const void *g8dRequest;
static uint64_t ngsNowMs() {return gMs;}
static uint64_t ngsNowUs() {return gMs * 1000;}
static int IOLockSleepDeadline(IOLock *, void *, uint64_t deadline, int);
static bool gWoken; static void IOLockWakeup(IOLock *, void *, bool) {gWoken = true;}
struct NativeGOPPresenter;
static NativeGOPPresenter *gHandoff;
struct NativeGOPPresenter {
    NGPMode mode = {}; bool online = true, gpuMode = true; NgsState st = {}; NgrCounters lat = {}; NgrInterval interval = {}; NgtTiming timing = {}; thread_call_t expiry = &gTimer; IOLock *gate = nullptr;
    static void expireThunk(thread_call_param_t, thread_call_param_t); void act(const NgsAction &); void sayFall(const NgsFall &); void publish(); static const char *retryText(); bool ready();
    IOReturn waitSwap(task_t, uint64_t, NGPSwap *, NGPSwap2 * = nullptr); IOReturn completeSwap(uint64_t, int, uint32_t, const NGPComplete2 * = nullptr);
    static IOReturn handoffCall(uint32_t, task_t, const void *, size_t, void *, size_t); bool offer(void *, IOMemoryDescriptor *, uint64_t, uint32_t, uint32_t);
};
#include "gop1.inc"
#include "gop2.inc"
extern "C" uint64_t amethyst_g8_offers(void) {return gHandoff->st.offers + gHandoff->st.refused + gHandoff->st.refused_off;}
#include "AmethystGpuPlugin.h"
#include "driver.inc"
// ---- the accelerator: the call NativeMetal makes, as it arrives
static IOReturn native_gop_handoff_call(uint32_t op, task_t t, const void *in, size_t n, void *o, size_t m) {return NativeGOPPresenter::handoffCall(op, t, in, n, o, m);}
static task_t current_task() {return 1;}
struct IOExternalMethodArguments {const void *structureInput; uint32_t structureInputSize; void *structureOutput; uint32_t structureOutputSize;};
static struct {uint32_t probes, tunnel_calls, ext_status;} native_adreno_metal_diag;
#include "NativeAdrenoShaderLog.h"
static NativeAdrenoShaderLog gShaderLog = [] {NativeAdrenoShaderLog l = {}; l.pictures = 33; return l;}(); static NativeAdrenoHandOvers gHandOvers;   // rows about videos on: the timed way runs here too
enum : uint32_t {NativeAdrenoMethodSubmit = 5}; static uint64_t handOverUs() {return gMs * 1000;} static int current_thread() {return 1;} static uint64_t thread_tid(int) {return 7;}
struct Accelerator {
    const char *name_ = "backboardd"; void noteStatus(uint32_t, IOReturn) {}
#include "tunnel.inc"
} gAccelerator;
// ---- the shipped NativeMetal
typedef unsigned mach_port_t, task_port_t; typedef int kern_return_t; typedef uint64_t mach_vm_address_t, mach_vm_size_t; enum {KERN_SUCCESS = 0};
#define os_log_error(...) do {} while (0)
static void nap(uint64_t ms);
static int usleep(unsigned us) {nap(us / 1000); return 0;}
#include "NMV2ScanoutAnswer.h"
#include "nm.inc"
static int kernel(mach_port_t, uint32_t, const void *in, size_t n, void *o, size_t *m) {IOExternalMethodArguments a = {in, uint32_t(n), o, m ? uint32_t(*m) : 0}; return gAccelerator.call(&a);}
// ---- the phone
static uint64_t gFrom, gCopyMs = 8; static bool gCopyWorks = true; static IOMemoryDescriptor gFrame; static int gDisplay;
static void frame() {if (!gHandoff->offer(&gDisplay, &gFrame, 4880, 1220, 2712)) native_legacy_cpu_shown = native_legacy_cpu_shown + 1;}
static void millisecond() {
    ++gMs;
    if (gTimer.at && mach_absolute_time() >= gTimer.at) {const Call c = gTimer; gTimer.at = 0; NativeGOPPresenter::expireThunk(gHandoff, c.p);}
    if (gMs >= 26200 && gMs < 27200 && !(gMs % 200)) frame();   // the five at the start that every real boot has, before the display thread is there
    if (gFrom && gMs >= gFrom && !(gMs % 200)) frame();
    if (!(gMs % 1000)) agn_second(unsigned(gMs / 1000), 0);
}
static void nap(uint64_t ms) {while (ms--) millisecond();}
static int IOLockSleepDeadline(IOLock *l, void *, uint64_t deadline, int) {
    gWoken = false; IOLockUnlock(l);
    while (!gWoken && mach_absolute_time() < deadline) millisecond();
    IOLockLock(l); return gWoken ? THREAD_AWAKENED : THREAD_TIMED_OUT;
}
bool nm_v2_scanout::Server::copy(const Swap &s) {need(s.width == 1220 && s.height == 2712 && s.stride == 4880 && s.address == 0x4000, "the frame's record arrives whole"); nap(gCopyMs); return gCopyWorks;}
int main(int argc, char **argv) {
    const std::string c = argc > 1 ? argv[1] : "";
    NativeGOPPresenter p; gHandoff = &p; p.gate = IOLockAlloc(); p.st.gpu_mode = p.st.online = p.st.rule = p.st.evict = 1; p.st.warmup_swaps = NGS_WARMUP_SWAPS;
    agn_setup(); need(gAgnOn, "switch");
    nap(20000); OSObject *told = native_adreno_plugin_property("MetalPluginName"); need(told && told->s == "NativeMetal", "told NativeMetal");
    nap(5000); need(native_adreno_plugin_open("backboardd"), "opens the GPU");   // at 26.0 s, as g9a-color did
    nap(4000);                                                                    // the display thread sleeps 3 s and sets itself up
    const uint64_t opened = 26000; gFrom = c == "never" ? 0 : opened + 44800;     // noreset, the slowest real start
    if (c == "late") gCopyMs = 150;                                               // every copy ends after the display's deadline of 100 ms
    if (c == "broken") gCopyWorks = false;
    if (c == "other") gName = "SpringBoard";
    nm_v2_scanout::Server server; server.link_.call = kernel;
    bool serving = true;
    while (gMs < 700000) {if (serving) serving = server.serveOne(500); else nap(100);}
    const bool good = c == "good" || c == "late";
    char d[8] = ""; agn_screen(d);
    if (good) {
        need(server.frames_ > 100 && native_gop_gpu_last_done, "NativeMetal finished frames"); need(!gAgnSeen.trip && !strcmp(d, "NM"), "NativeMetal stays, NM on the screen");
        need(out.find("NativeMetal's FIRST FRAME is finished, 4") != std::string::npos && out.find("verdict 1: NativeMetal the whole time") != std::string::npos, "the rows");
        if (c == "late") need(!native_gop_gpu_completions, "played wrong: the old counter must see nothing here");
    } else {
        need(gAgnSeen.trip == NPC_NO_FRAME && gAgnSeen.trip_ms == opened + 90000 && !native_gop_gpu_last_done, "-886 after 90 s");
        const char *want = c == "broken" ? "presents given to NativeMetal, none finished without an error" : c == "never" ? "presents asked for, all before its display thread was there" : "";
        need(out.find(want) != std::string::npos, "the last step");
        if (c == "other") need(native_gop_handoff_refused && !server.frames_, "only backboardd may finish frames");
    }
    const size_t at = out.find("last step"); printf("ok%s%s\n", at == std::string::npos ? "" : ": ", at == std::string::npos ? "" : out.substr(at, out.find('\n', at) - at).c_str());
}
