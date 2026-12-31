// g9a, check-shader-log.py part board: AmethystGpuShaderLog.h over the real ring with a stand-in log and boot argument.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
static std::string out; static unsigned long long gArg; static unsigned long longest;
static void IOLog(const char *f, ...) {char b[600]; va_list a; va_start(a, f); const int n = vsnprintf(b, sizeof b, f, a); va_end(a); if (n > 0 && (unsigned long)n > longest) longest = (unsigned long)n; out += b;}
static bool PE_parse_boot_argn(const char *n, void *v, int size) {if (strcmp(n, "amethyst-webkit-lc") || size != 8) return false; memcpy(v, &gArg, 8); return true;}
#include "AmethystGpuShaderLog.h"
static NativeAdrenoShaderLog gL;
#ifndef MISSING
extern "C" {void native_adreno_shader_log_setup(void) {nsl_setup(&gL);}
unsigned native_adreno_shader_log_read(NativeAdrenoShaderRow *o, unsigned m, NativeAdrenoShaderTotals *t) {return nsl_read(&gL, o, m, t);}}
#endif
static void need(bool ok, const char *w) {if (!ok) {printf("FAIL board: %s\n%s\n", w, out.c_str()); exit(1);}}
static bool has(const char *t) {return out.find(t) != std::string::npos;}
static unsigned lines(const char *t) {unsigned n = 0; for (size_t p = 0; (p = out.find(t, p)) != std::string::npos; ++p) ++n; return n;}
static uint32_t note(const char *who, uint32_t hash, uint32_t us, uint32_t bytes, uint32_t status = 0, uint32_t hits = 0) {const NativeAdrenoAbiShaderNote q = {NSL_MISS, hash, us, bytes, status, hits}; return nsl_note(&gL, who, &q, sizeof q);}
int main(int argc, char **argv) {
    const std::string c = argc > 1 ? argv[1] : "";
    gArg = c == "off" ? 489619716087ull : 1589131343863ull;
    asl_setup();
    if (c == "off" || c == "missing") {
        need(!gAslOn && has("are logged 0") && has("WANTED") == (c == "missing"), "switch row"); out.clear();
        need(note("backboardd", 1, 2, 3) == NSL_OFF, "refused"); for (unsigned t = 1; t < 700; ++t) asl_second(t); need(out.empty(), "no row"); puts("ok"); return 0;}
    need(gAslOn && has("are logged 1\n"), "switch row"); out.clear();
    note("backboardd", 0x1a2b3c4d, 12345, 2048); note("backboardd", 5, 6, 0, 4, 30); note("SpringBoard", 0xffffffffu, 7, 8);
    asl_second(1); need(out.empty(), "one second later"); asl_second(2);
    need(has("[g9s] t=2 s backboardd: 1a2b3c4d 12345us 2048B 00000005 6us 0B !4\n") && has("[g9s] t=2 s SpringBoard: ffffffff 7us 8B\n") && lines("\n") == 2, "rows, one process each"); out.clear();
    for (unsigned t = 3; t < 60; ++t) asl_second(t);
    need(out.empty(), "nothing new, no row"); asl_second(60);
    need(has("t=60 s last minute: compiled 3 in 12 ms, from a cache 30, rows lost 0; since the start: 3 in 12 ms, 30, 0, refused 0\n"), "the minute"); out.clear();
    asl_second(120); need(out.empty(), "a quiet minute");
    const auto refuse = [](const char *who, uint32_t kind, uint32_t value, uint32_t why, uint32_t where) {const NativeAdrenoAbiShaderNote q = {kind, value, why, where, 0, 0}; return nsl_note(&gL, who, &q, sizeof q);};
    note("backboardd", 1, 1, 1); refuse("backboardd", NSL_PIPELINE, 550, 1, 0); note("backboardd", 2, 1, 1); refuse("SpringBoard", NSL_TEXTURE, 551, 8, 0); refuse("x", NSL_PIPELINE, 54, 2, 3);
    refuse("x", NSL_PIPELINE, 0xfffffffbu, 4, 1); refuse("x", NSL_PIPELINE, 8, 3, 0); refuse("x", NSL_PIPELINE, 0xfffffffeu, 5, 0); refuse("x", NSL_TEXTURE, 166, 6, 0); refuse("x", NSL_TEXTURE, 550, 7, 0); refuse("x", NSL_TEXTURE, 7, 77, 5);
    asl_second(121); asl_second(122);
    need(has("t=122 s backboardd: NativeMetal REFUSED a pipeline, code -890: colour 0 has pixel format 550, not known\n") && has("SpringBoard: NativeMetal refused a texture: pixel format 551 on a surface\n"), "refused: the two that matter");
    need(has("backboardd: 00000001 1us 1B\n") && has("backboardd: 00000002 1us 1B\n") && lines("\n") == 11 && lines("-890") == 5, "refused: a row of its own");
    need(has(": vertex attribute 3 has vertex format 54, not known\n") && has(": its fragment shader was not compiled, error -5\n") && has(": 8 samples per pixel\n") && has(": another reason, error -2\n") && has("texture: pixel format 166, not known\n")
        && has(": pixel format 550 on a buffer\n") && has(": reason 77, number 7, place 5\n"), "refused: every reason"); out.clear();
    asl_second(180); need(has("since the start: 5 in 12 ms, 30, 0, refused 9\n"), "refused: the minute"); out.clear();
    refuse("x", NSL_PIPELINE, 1, 1, 1); asl_second(181); asl_second(182); out.clear(); asl_second(240); need(has("compiled 0 in 0 ms") && has("refused 10\n"), "refused alone: the minute"); out.clear();
    for (unsigned i = 0; i < 7; ++i) note("backboardd", i, 1, 1);
    asl_second(241); asl_second(242); need(lines("\n") == 2 && lines("uB") == 0 && lines("us 1B") == 7, "six in a row, the seventh in the next"); out.clear(); asl_second(300); out.clear();
    for (unsigned i = 0; i < 2000; ++i) note("SpringBoard", 0xfffffff0u, 0xffffffffu, 0xffffffffu, 0xffffffffu);
    for (unsigned t = 301; t < 360; ++t) {const unsigned n = lines(" fffffff0 "); asl_second(t); need(lines(" fffffff0 ") - n <= ASL_MOST, "at most so many a second");}
    need(lines(" fffffff0 4294967295us 4294967295B !2147483647") == NSL_ROWS && longest < 300, "a storm: the ring's rows, whole, no longer line than the log takes"); asl_second(360);
    need(has("compiled 2000 in ") && has("rows lost 1488; since the start: 2012 in "), "a storm: the rest is counted");
    puts("ok");
}
