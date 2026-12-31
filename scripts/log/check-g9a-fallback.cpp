// g9a, check-g9a-fallback.py: the ways NativeMetal can fail to start, each played to its end. Real: the driver's plugin choice as it stands in
// NativeAdrenoPublish.cpp (driver.inc, cut out by the script), its rules and the board's side (AmethystGpuPlugin.h). Played: launchd (10 s between two starts
// of a job), backboardd and SpringBoard, Metal's loading of the named plugin, Turnip's frames. No GPU, no pixels: "picture" = the display server runs with
// Turnip, has the GPU and finishes frames.
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
static std::string out; static uint64_t gMs; static int gPid; static const char *gName = "";
static void IOLog(const char *f, ...) {char b[600]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); out += b;}
static bool PE_parse_boot_argn(const char *n, void *v, int size) {const uint64_t arg = 1589131343863ull; if (strcmp(n, "amethyst-webkit-lc") || size != 8) return false; memcpy(v, &arg, 8); return true;}
#include "AmethystGpuPlugin.h"
struct OSObject {std::string s; void retain() {} void release() {}};
struct OSString : OSObject {static OSString *withCString(const char *c) {static OSString pool[2]; static int n; OSString *o = &pool[n++ % 2]; o->s = c; return o;}};
struct IOLock {int held;};
static IOLock gOneLock;
static IOLock *IOLockAlloc() {return &gOneLock;}
static void IOLockLock(IOLock *l) {if (l->held++) {puts("FAIL lock taken twice"); exit(1);}}
static void IOLockUnlock(IOLock *l) {if (--l->held) {puts("FAIL lock given back twice"); exit(1);}}
static uint64_t mach_absolute_time() {return gMs * 1000000u;}
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) {*ns = t;}
extern "C" {
volatile uint64_t native_gop_gpu_last_done;
volatile uint32_t native_adreno_hang_fence;
int proc_selfpid(void) {return gPid;}
void proc_selfname(char *b, int size) {snprintf(b, size, "%s", gName);}
void native_adreno_health(uint32_t o[8]) {o[6] = 0;}
}
#include "driver.inc"
// ---- the played phone
enum What {STAYS, DIES, NO_FRAME, RUNS};   // a process with NativeMetal: no device and lives on; ends dies_ms after its start; opens the GPU but finishes nothing; works
struct Job {const char *name; What what; uint64_t dies_ms; int pid; uint64_t start, next; bool turnip, open;} job[2];
static int gNext = 50; static unsigned gRestarts;
static void end(Job &j) {if (!j.pid) return; j.pid = 0; ++gRestarts; j.next = gMs + 100 > j.start + 10000 ? gMs + 100 : j.start + 10000; if (&j == job) end(job[1]);}   // without the display server SpringBoard ends too
extern "C" void proc_signal(int pid, int sig) {for (Job &j : job) if (j.pid == pid && sig == 9) end(j);}
extern "C" void proc_name(int pid, char *b, int size) {b[0] = 0; for (Job &j : job) if (j.pid == pid) snprintf(b, size, "%s", j.name);}
static void need(bool ok, const char *w) {if (!ok) {printf("FAIL %s at %.1f s\n%s", w, gMs / 1000.0, out.c_str()); exit(1);}}
static bool told(const char *key, const char *want) {OSString *s = static_cast<OSString *>(native_adreno_plugin_property(key)); if (s) need(s->s == want, "wrong name"); return s != nullptr;}
static void step(Job &j) {
    if (!j.pid) {
        if (gMs < j.next || (&j != job && !job[0].pid)) return;
        j.pid = gNext++; j.start = gMs; j.open = false;
        gPid = j.pid; gName = j.name;
        const bool name = told("MetalPluginName", "NativeMetal"), cls = told("MetalPluginClassName", "NativeMetalDevice");
        need(name == cls, "name and class of two plugins");
        j.turnip = !name; return;
    }
    const uint64_t age = gMs - j.start; const What w = j.turnip ? RUNS : j.what;
    if (w == DIES && age >= j.dies_ms) {end(j); return;}
    if (!j.open && age >= 3000 && w != STAYS) {gPid = j.pid; gName = j.name; j.open = native_adreno_plugin_open(j.name); need(j.open, "a listed process gets the GPU");}
    if (j.open && w != NO_FRAME && &j == job && !(gMs % 1000)) native_gop_gpu_last_done = native_gop_gpu_last_done + 1;
}
int main(int argc, char **argv) {   // <backboardd> <ms> <SpringBoard> <ms> <code, 0 = NativeMetal stays>
    if (argc != 6) return 2;
    auto what = [](const char *s) {return !strcmp(s, "stays") ? STAYS : !strcmp(s, "dies") ? DIES : !strcmp(s, "noframe") ? NO_FRAME : RUNS;};
    job[0] = {"backboardd", what(argv[1]), strtoull(argv[2], nullptr, 10), 0, 0, 20000, false, false};
    job[1] = {"SpringBoard", what(argv[3]), strtoull(argv[4], nullptr, 10), 0, 0, 22000, false, false};
    const int code = atoi(argv[5]); uint64_t tripped = 0, picture = 0;
    gMs = 1000; agn_setup(); need(gAgnOn, "switch");
    for (; gMs <= 900000; gMs += 100) {
        for (Job &j : job) step(j);
        if (!(gMs % 1000)) agn_second(unsigned(gMs / 1000), 0);
        if (gAgnSeen.trip && !tripped) tripped = gMs;
        char d[8] = ""; agn_screen(d);
        if (tripped && !picture && !strncmp(d, "TP-", 3)) {need(job[0].pid && job[0].turnip && job[0].open, "TP on the screen, but Turnip does not draw"); picture = gMs;}
        if (picture) need(!strncmp(d, "TP-", 3) && job[0].pid, "the picture went away again");
    }
    char d[8] = ""; agn_screen(d); need(gAgnSeen.trip == code, "code");
    char want[8]; ags_driver(want, 0, 1, code);
    if (!code) {need(!strcmp(d, "NM"), "NativeMetal stays"); puts("NM"); return 0;}
    need(picture && !strcmp(d, want), "ends with Turnip's picture and the code on the screen");
    need(job[1].pid && job[1].turnip && job[1].open, "SpringBoard with Turnip and the GPU");
    const uint64_t n = native_gop_gpu_last_done; need(n > 100, "frames go on");
    gPid = 999; gName = "maild"; need(!told("MetalPluginName", "NativeMetal") && native_adreno_plugin_open("maild"), "after the way back everybody gets the GPU");
    const std::string row = "(code " + std::to_string(code) + ")", verdict = "verdict " + std::to_string(code) + ":";
    need(out.find(row) != std::string::npos && out.find(row) == out.rfind(row) && out.find(verdict) != std::string::npos, "reason once, verdict");
    printf("%s, back to Turnip %.0f s after the first start, Turnip's first frame at %.0f s, restarts %u\n", d, (tripped - 20000) / 1000.0, (picture - 20000) / 1000.0, gRestarts);
}
