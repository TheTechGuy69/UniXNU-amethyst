// g9a, check-plugin-choice.py part board: AmethystGpuPlugin.h over the real rules with a stand-in driver, clock and process table.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
static std::string out; static unsigned long long gArg; static bool gHave = true;
static void IOLog(const char *f, ...) {char b[600]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); out += b;}
static bool PE_parse_boot_argn(const char *n, void *v, int size) {if (strcmp(n, "amethyst-webkit-lc") || size != 8) return false; memcpy(v, &gArg, 8); return true;}
#include "AmethystGpuPlugin.h"
static NativeAdrenoPluginChoice gC; static uint64_t gNow; static uint32_t gHangs, gHangFence, gSent, gDone; static uint64_t gAsked; static std::string killed, alive1 = "backboardd", alive2 = "SpringBoard";
extern "C" {
volatile uint64_t native_gop_gpu_last_done, native_gop_gpu_offers, native_gop_wait_stats[7];
volatile uint32_t native_legacy_cpu_shown;
uint64_t amethyst_g8_offers(void) {return gAsked;}
bool native_adreno_fences(uint32_t *s, uint32_t *r) {if (gNow % 5000 == 0) return false; *s = gSent; *r = gDone; return true;}
bool native_adreno_plugin_setup(const char *b, const char *c, const volatile uint64_t *f) {
    if (strcmp(b, "NativeMetal") || strcmp(c, "NativeMetalDevice") || f != &native_gop_gpu_last_done || !gHave) return false; gC.on = true; return true;}
int native_adreno_plugin_tick(uint64_t faults, uint64_t hangs, NativeAdrenoPluginChoice *s, int pid[2], const char *name[2], unsigned *n) {
    const int w = npc_tick(&gC, gNow, native_gop_gpu_last_done, faults, hangs, gHangFence); *n = npc_victims(&gC, gNow, pid, name); *s = gC; return w;}
void native_adreno_health(uint32_t o[8]) {o[6] = gHangs;}
void proc_signal(int pid, int sig) {killed += std::to_string(pid) + ":" + std::to_string(sig) + " ";}
void proc_name(int pid, char *b, int size) {snprintf(b, size, "%s", (pid == 50 ? alive1 : alive2).c_str());}
}
static void need(bool ok, const char *w) {if (!ok) {printf("FAIL board: %s\n%s\n", w, out.c_str()); exit(1);}}
static bool has(const char *t) {return out.find(t) != std::string::npos;}
static void run(unsigned from, unsigned to, uint64_t faults = 0) {for (unsigned t = from; t <= to; ++t) {gNow = t * 1000ull; agn_second(t, faults);}}
static std::string screen() {char d[8] = "off"; return agn_screen(d) ? d : "off";}
int main(int argc, char **argv) {
    const std::string c = argc > 1 ? argv[1] : "";
    gArg = c == "off" ? 223331743735ull : 223331743735ull + (1ull << 38);
    if (c == "missing") gHave = false;
    agn_setup();
    if (c == "off" || c == "missing") {
        need(!gAgnOn && has("SpringBoard 0") && has("WANTED") == (c == "missing"), "switch row"); out.clear();
        run(1, 700, 5); need(out.empty() && killed.empty(), "no row, nobody ended"); need(screen() == "off", "no driver on the screen"); puts("ok"); return 0;}
    need(gAgnOn && has("SpringBoard 1\n"), "switch row");
    npc_ask(&gC, "backboardd", 50, 0); npc_ask(&gC, "SpringBoard", 60, 0); npc_open(&gC, "backboardd", 50, 0, 0);
    if (c == "good") {
        run(1, 2); need(screen() == "NO", "no frame yet"); native_gop_gpu_last_done = 9; run(3, 700); need(screen() == "NM", "NM on the screen");
        need(has("verdict 1: NativeMetal the whole time") && !has("code") && killed.empty(), "a good run");
        need(out.find("verdict") == out.rfind("verdict"), "one verdict");
    } else if (c == "noframe") {
        run(1, 89); need(screen() == "NO" && killed.empty(), "89 s are fine"); run(90, 91); need(screen() == "NO-886", "going back"); run(92, 100); native_gop_gpu_last_done = 3; need(screen() == "NO-886", "the ended process does not draw");
        npc_ask(&gC, "backboardd", 51, 100500); run(101, 101); need(screen() == "NO-886", "not opened yet"); npc_open(&gC, "backboardd", 51, 101500, 3); run(102, 102); need(screen() == "NO-886", "no Turnip frame yet");
        native_gop_gpu_last_done = 4; need(screen() == "TP-886", "TP and the reason"); run(103, 103); need(has("(code -886)") && killed == "50:9 60:9 ", "both ended, once"); run(104, 700); need(killed == "50:9 60:9 " && has("verdict -886"), "once, verdict");
        need(out.find("(code") == out.rfind("(code"), "the reason once");
    } else if (c == "reused") {alive2 = "maild"; run(1, 100); need(killed == "50:9 " && has("SpringBoard (60) is gone already"), "another process with that id lives on");
    } else if (c == "fault") {native_gop_gpu_last_done = 9; run(1, 5); run(6, 7, 1); need(screen() == "NM-888", "still NM"); run(8, 9, 1); need(screen() == "NO-888", "nobody draws after a fault"); need(has("(code -888)") && killed == "50:9 60:9 ", "a fault");
    } else if (c == "hangs") {native_gop_gpu_last_done = 9; run(1, 5); for (gHangs = 1; gHangs < 7; ++gHangs) run(5 + gHangs, 5 + gHangs); need(killed.empty(), "one stuck job, reported six times"); gHangs = 7; gHangFence = 90; run(12, 14); need(killed.empty(), "two"); gHangs = 8; gHangFence = 95; run(15, 18); need(has("(code -888)"), "three hangs");
    } else if (c == "steps") {   // where a start without a picture stopped, one phone second after the other
        const char *what[] = {"GPU opened, no job sent", "jobs sent, none finished", "jobs finished, no present asked for", "display thread never came for one", "all before its display thread was there", "given to NativeMetal, none finished without an error"};
        for (int stop = 0; stop < 6; ++stop) {
            gC = {}; gC.on = true; gAgnSeen = {}; gAgnSteps = {}; out.clear(); killed.clear(); native_gop_gpu_last_done = 0;
            gSent = gDone = 75; gAsked = 0; native_legacy_cpu_shown = 0; native_gop_gpu_offers = 0; native_gop_wait_stats[0] = 0;   // the self-test's jobs do not count
            run(1, 25); npc_ask(&gC, "backboardd", 52, 24000); npc_open(&gC, "backboardd", 52, 26000, 0); run(26, 26);
            if (stop >= 1) gSent += 22;
            if (stop >= 2) gDone += 22;
            if (stop >= 3) {gAsked += 5; native_legacy_cpu_shown += 5;}
            run(27, 30);
            if (stop >= 4) native_gop_wait_stats[0] += 100;
            if (stop >= 5) {gAsked += 9; native_gop_gpu_offers += 9; native_legacy_cpu_shown += 9;}
            run(31, 130);
            need(has(what[stop]) && has("s -886, last step: ") && out.find("last step") == out.rfind("last step"), what[stop]); need(!has("FIRST FRAME"), "no first frame");
            if (stop == 4) need(has("jobs sent 22 (last at +1 s), finished 22 (+1 s); presents asked for 5 (+1 s), given to NativeMetal 0; shown by the GPU: none, by the CPU 5; its display thread asked 100 times"), "g9a-color's numbers");
        }
        gC = {}; gC.on = true; gAgnSeen = {}; gAgnSteps = {}; out.clear(); run(1, 25); npc_ask(&gC, "backboardd", 52, 24000); npc_open(&gC, "backboardd", 52, 26000, native_gop_gpu_last_done); run(26, 69);
        native_gop_gpu_last_done = native_gop_gpu_last_done + 1; run(70, 700); need(has("FIRST FRAME is finished, 44 s after the GPU was opened") && out.find("FIRST FRAME") == out.rfind("FIRST FRAME") && !has("last step"), "the first frame, once");
    } else return 2;
    puts("ok");
}
