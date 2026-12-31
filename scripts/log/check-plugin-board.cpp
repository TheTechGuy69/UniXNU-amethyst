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
static NativeAdrenoPluginChoice gC; static uint64_t gNow; static uint32_t gHangs; static std::string killed, alive1 = "backboardd", alive2 = "SpringBoard";
extern "C" {
volatile uint64_t native_gop_gpu_completions;
bool native_adreno_plugin_setup(const char *b, const char *c, const volatile uint64_t *f) {
    if (strcmp(b, "NativeMetal") || strcmp(c, "NativeMetalDevice") || f != &native_gop_gpu_completions || !gHave) return false; gC.on = true; return true;}
int native_adreno_plugin_tick(uint64_t faults, uint64_t hangs, NativeAdrenoPluginChoice *s, int pid[2], const char *name[2], unsigned *n) {
    const int w = npc_tick(&gC, gNow, native_gop_gpu_completions, faults, hangs); *n = npc_victims(&gC, gNow, pid, name); *s = gC; return w;}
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
        run(1, 2); need(screen() == "NO", "no frame yet"); native_gop_gpu_completions = 9; run(3, 700); need(screen() == "NM", "NM on the screen");
        need(has("verdict 1: NativeMetal the whole time") && !has("code") && killed.empty(), "a good run");
        need(out.find("verdict") == out.rfind("verdict"), "one verdict");
    } else if (c == "noframe") {
        run(1, 31); need(screen() == "NO-886", "going back"); run(32, 40); native_gop_gpu_completions = 3; need(screen() == "NO-886", "the ended process does not draw");
        npc_ask(&gC, "backboardd", 51, 40500); run(41, 41); need(screen() == "NO-886", "not opened yet"); npc_open(&gC, "backboardd", 51, 41500, 3); run(42, 42); need(screen() == "NO-886", "no Turnip frame yet");
        native_gop_gpu_completions = 4; need(screen() == "TP-886", "TP and the reason"); run(43, 43); need(has("(code -886)") && killed == "50:9 60:9 ", "both ended, once"); run(44, 700); need(killed == "50:9 60:9 " && has("verdict -886"), "once, verdict");
        need(out.find("(code") == out.rfind("(code"), "the reason once");
    } else if (c == "reused") {alive2 = "maild"; run(1, 40); need(killed == "50:9 " && has("SpringBoard (60) is gone already"), "another process with that id lives on");
    } else if (c == "fault") {native_gop_gpu_completions = 9; run(1, 5); run(6, 7, 1); need(screen() == "NM-888", "still NM"); run(8, 9, 1); need(screen() == "NO-888", "nobody draws after a fault"); need(has("(code -888)") && killed == "50:9 60:9 ", "a fault");
    } else if (c == "hangs") {native_gop_gpu_completions = 9; run(1, 5); gHangs = 2; run(6, 9); need(killed.empty(), "two hangs"); gHangs = 3; run(10, 13); need(has("(code -888)"), "three hangs");
    } else return 2;
    puts("ok");
}
