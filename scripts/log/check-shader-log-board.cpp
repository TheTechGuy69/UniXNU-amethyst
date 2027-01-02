// g9a, check-shader-log.py part board: AmethystGpuShaderLog.h over the real ring with a stand-in log and boot argument.
#include <cstdarg>
#include <cstdio>
#include <cmath>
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
void native_adreno_picture_setup(uint32_t s) {nsl_pictures(&gL, s);}
unsigned native_adreno_shader_log_read(NativeAdrenoShaderRow *o, unsigned m, NativeAdrenoShaderTotals *t) {return nsl_read(&gL, o, m, t);}}
#endif
static void need(bool ok, const char *w) {if (!ok) {printf("FAIL board: %s\n%s\n", w, out.c_str()); exit(1);}}
static bool has(const char *t) {return out.find(t) != std::string::npos;}
static unsigned lines(const char *t) {unsigned n = 0; for (size_t p = 0; (p = out.find(t, p)) != std::string::npos; ++p) ++n; return n;}
static uint32_t note(const char *who, uint32_t hash, uint32_t us, uint32_t bytes, uint32_t status = 0, uint32_t hits = 0) {const NativeAdrenoAbiShaderNote q = {NSL_MISS, hash, us, bytes, status, hits}; return nsl_note(&gL, who, &q, sizeof q);}
// g9a-nm-fix-2: the switches for video colours (bits 43 to 48) and their rows. "pictures N A": N the bits, A = 1 with the shader rows on too.
static uint32_t told(const char *who, uint32_t part, uint32_t n, uint32_t a, uint32_t b, uint32_t c) {const NativeAdrenoAbiShaderNote q = {NSL_TOLD, a, b, c, n << 8 | part, 0}; return nsl_note(&gL, who, &q, sizeof q);}
static bool asked(uint32_t i) {const NativeAdrenoAbiShaderNote q = {NSL_ASK, i, 0, 0, 0, 0}; return nsl_note(&gL, "backboardd", &q, sizeof q) == NSL_OK;}
static void numbers(const char *who, uint32_t n, const uint16_t *h) {uint32_t w[6]; memcpy(w, h, 24); told(who, 0x22, n, w[0], w[1], w[2]); told(who, 0x23, n, w[3], w[4], w[5]);}
static int pictures(unsigned bits, bool shaders) {
    gArg = 8186201110519ull - (shaders ? 0 : 1ull << 40) + ((unsigned long long)bits << 43) + (1ull << 50);   // and a bit that is none of ours
    asl_setup();
    const unsigned on = (bits & 6) == 6 ? bits - 4 : bits;
    char sw[160]; snprintf(sw, sizeof sw, "[nmp] switch: video colours: rows %d, A aligned copy %d, B fresh buffer %d, C built-in BT.709 %d (16 to 235: %d), D RGB copy of a one-texture video %d\n", bits & 1, on >> 1 & 1, on >> 2 & 1, on >> 3 & 1, on >> 4 & 1, on >> 5 & 1);
    need(has(sw) && !has("WANTED"), "video: switch row");
    for (unsigned i = 0; i < 40; ++i) need(asked(i) == (i < 6 && (on >> i & 1)), "video: the plugin hears each switch");
    const char *b = "backboardd"; out.clear();
    if (!on) {need(told(b, 0x20, 1, 1, 2, 3) == NSL_OFF, "video: off"); for (unsigned t = 1; t < 400; ++t) asl_second(t); need(out.empty(), "video: off, no row"); puts("ok"); return 0;}
    asl_second(1); asl_second(119); need(out.empty(), "video: nothing yet"); const auto keep = gAgp;
    asl_second(120); char v[40]; snprintf(v, sizeof v, "verdict %d\n", on & 32 ? -898 : on & 8 ? -896 : on & 4 ? -895 : on & 2 ? -894 : -893); need(has(v) && lines("\n") == 1, "video: nothing seen = the switch's own code");
    for (unsigned t = 121; t < 300; ++t) asl_second(t);
    need(lines("\n") == 1, "video: one verdict"); out.clear(); gAgp = keep;
    const uint16_t good[12] = {0x3c00, 0x3c00, 0x3c00, 0, 0xb1fe, 0x3f6c, 0x3e4c, 0xb77e, 0, 0xba53, 0x3543, 0xbb74}, none[12] = {0x3c00, 0, 0, 0, 0x3c00, 0, 0, 0, 0x3c00, 0, 0, 0}, odd[12] = {0x3c00, 0x7c00, 0xfc00, 1, 0x8001, 0x7bff}, ninth[12] = {0x3c00, 0, 0, 0, 0x3c00, 0, 0, 0, 0x3800, 0, 0, 0};
    told(b, 0x10, 0, 0x34323066, 2u << 24 | 1u << 16 | 30, 0); told(b, 0x10, 1, 0x34323076, 2u << 24 | 10, 1u | 7u << 8); told(b, 0x10, 2, 0x78343230, 2u << 24 | 10, 2);
    told(b, 0x10, 30000, 0x42475241, 80, 0); told(b, 0x11, 30000, 2712u << 16 | 1220, 0, 7); told(b, 0x10, 40, 0x34323076, 2u << 24 | 500, 1u | 1u << 8); told(b, 0x11, 40, 1080u << 16 | 1920, 1, 1); told(b, 0x10, 41, 0x26387630, 2u << 24 | 549, 0); told(b, 0x11, 41, 1, 2, 3); told(b, 0x10, 42, 0x26387630, 550, 0);
    told(b, 0x20, 3, 1 | 3u << 8 | 4u << 16, 30u << 16 | 10, 5); told(b, 0x21, 3, 0x20000430, 1, 1072); numbers(b, 3, good);
    if (shaders) note(b, 0x77, 1, 1);
    told(b, 0x22, 4, 0, 0, 0); told(b, 0x23, 44, 0, 0, 0); told(b, 0x22, 4, 0, 0, 0); told("SpringBoard", 0x23, 4, 0, 0, 0);
    numbers(b, 5, none); asl_second(2); asl_second(3);
    need(has("t=3 s backboardd #0 video surface '420f', plane 1 of 2 as pixel format 30, its matrix attribute is missing\n") && has("#1 video surface '420v', plane 0 of 2 as pixel format 10, its matrix attribute is 7\n") && has("#2 video surface 'x420', plane 0 of 2 as pixel format 10, its matrix attribute cannot be asked\n"), "video: surface");
    need(has("#30000 large surface, no video format, 'BGRA', plane 0 of 0 as pixel format 80, its matrix attribute is missing\n") && has("#30000 that surface: 1220 x 2712, range not said, asked for 7 times\n") && has("#42 large surface, no video format, '&8v0', plane 0 of 0 as pixel format 550,"), "video: a large picture");
    need(has("#40 ONE-TEXTURE VIDEO surface '420v', plane 0 of 2 as pixel format 500, its matrix attribute is 1\n") && has("#40 that surface: 1920 x 1080, range 16 to 235, asked for 1 times\n") && has("#41 ONE-TEXTURE VIDEO surface '&8v0', plane 0 of 2 as pixel format 549,") && has("#41 that surface: 1 x 0, range 0 to 255, asked for 3 times\n"), "video: one texture");
    need(has("#3 draw: two planes with the matrix, pixel formats 10 and 30, buffer 3, switches 3, drawn 5 times\n") && has("#3 numbers at 0x120000430 (48 after a multiple of 64), offset 1072\n"), "video: draw");
    need(has("#3 numbers (thousandths) Y 1000 1000 1000, Cb 0 -187 1855, Cr 1574 -468 0, plus -791 329 -932 = BT.709, 0 to 255\n") && has("#5 numbers (thousandths) Y 1000 0 0, Cb 0 1000 0, Cr 0 0 1000, plus 0 0 0 = CHANGES NOTHING: wrong colours\n"), "video: numbers");
    need(lines("the first half was lost") == 2 && lines("ALL ZERO") == 0, "video: halves of two draws are never put together");
    need(!shaders || has("backboardd: 00000077 1us 1B\n"), "video: a shader beside it"); out.clear();
    numbers(b, 6, odd); numbers(b, 11, ninth); told(b, 0x21, 7, 0, 0, 0); told(b, 0x20, 8, 2, 0, 1); told(b, 0x20, 9, 77, 0, 1); told(b, 0x55, 9, 1, 2, 3);
    asl_second(4); asl_second(5);
    need(has("Y 1000 99999999 -99999999, Cb 0 0 65504000, ") && lines("= none that we know\n") == 2 && has("offset 0: NOT READABLE\n") && has("#8 draw: ONE texture, ") && has("buffer -1, ") && has("#9 draw: ?, ") && has("#9 part 85: 1 2 3\n"), "video: odd values"); out.clear();
    const auto half = [](double d) {uint16_t h = 0; double best = 1e9; for (uint32_t i = 0; i < 0x7c00; ++i) {const double x = (i >> 10 ? (1024 + (i & 1023)) * (double)(1u << ((i >> 10) - 1)) : i) / 16777216.0, e = x > fabs(d) ? x - fabs(d) : fabs(d) - x; if (e < best) {best = e; h = (uint16_t)i;}} return (uint16_t)(h | (d < 0 ? 0x8000 : 0));};
    unsigned n = 10; for (const double kr : {0.2126, 0.299, 0.2627}) for (const bool lim : {false, true}) {
        const double kb = kr == 0.2126 ? 0.0722 : kr == 0.299 ? 0.114 : 0.0593, kg = 1 - kr - kb, y = lim ? 255 / 219.0 : 1, k = lim ? 255 / 224.0 : 1;
        const double m[12] = {y, y, y, 0, -2 * kb * (1 - kb) / kg * k, 2 * (1 - kb) * k, 2 * (1 - kr) * k, -2 * kr * (1 - kr) / kg * k, 0, 0, 0, 0}; uint16_t h[12]; for (int i = 0; i < 12; ++i) h[i] = half(m[i]);
        numbers(b, n++, h);}
    asl_second(6); asl_second(7);
    need(lines("= BT.709, 0 to 255\n") == 1 && lines("= BT.709, 16 to 235\n") == 1 && lines("= BT.601, 0 to 255\n") == 1 && lines("= BT.601, 16 to 235\n") == 1 && lines("= none that we know\n") == 2, "video: the standards, and BT.2020 is not one of them"); out.clear();
    if (on & 6) told(b, 0x24, 3, 0x20000030, 1, 0);
    if (on & 8) told(b, 0x30, 0, on, 0, 512);
    if (on & 32) {told(b, 0x31, 50, 0u | 0u << 8 | 1u << 16 | 1u << 17 | 6u << 24, 41234, 45u | 90u << 12 | 1u << 24); told(b, 0x31, 51, 2u << 8 | 9u << 24, 7, 46u | 91u << 12 | 200u << 24); told(b, 0x32, 50, 300, 8123, 1); told(b, 0x32, 51, 0, 0, 0);}
    asl_second(8); asl_second(9); const auto was = gAgp; if (on & 6) need(has("#3 read from a copy at 0x120000030 (48 after a multiple of 64)\n"), "video: copy"); if (on & 8) need(has("shader with BT.709's own numbers: built, status 0, 512 bytes\n"), "video: shader");
    if (on & 32) need(has("#50 RGB copy of a video surface made, BT.601, 0 to 255, its matrix attribute 6, 41234 us, copies hold 45 MB (most 90), 1 times\n") && has("#51 RGB copy of a video surface made, BT.2020, 16 to 235, its matrix attribute none, 7 us, copies hold 46 MB (most 91), 200 times\n") && has("#50 that RGB copy on the GPU: at most 8123 us from hand-over to finish, the hand-over itself 300 us\n") && has("#51 that RGB copy on the GPU: time not known\n"), "video: RGB copy");
    out.clear();
    asl_second(120); need(has("t=120 s video surfaces 3, one-texture video surfaces 2, large others 2, draws told 3 (1 with the matrix), ") && has("verdict 1\n"), "video: verdict"); out.clear(); gAgp = was;
    told(b, 0x24, 3, 0, 0, 0); told(b, 0x30, 0, on, 0xfffffff8u, 384); told(b, 0x31, 52, 4u | 1u << 8 | 1u << 17 | 1u << 24, 9, 0); told(b, 0x31, 53, 1, 0, 0); told(b, 0x31, 54, 2, 0, 0); told(b, 0x31, 55, 3, 0, 0); told(b, 0x31, 56, 5, 0, 0); asl_second(10); asl_second(11);
    need(has("#52 RGB copy of a video surface NOT made: the GPU job failed, BT.709, 16 to 235, its matrix attribute 1, 9 us") && has("#53 RGB copy of a video surface NOT made: no shader, ") && has("#54 RGB copy of a video surface NOT made: no memory, ") && has("#55 RGB copy of a video surface NOT made: over the limit, ") && has("#56 RGB copy of a video surface NOT made: the app draws into it, "), "video: no RGB copy");
    need(has("the copy FAILED, drawn as before") && has("NOT built, drawn as before, status -8, 384 bytes\n"), "video: failures"); out.clear();
    asl_second(120); snprintf(v, sizeof v, "verdict %d\n", on & 32 ? -898 : on & 8 ? -896 : on & 4 ? -895 : on & 2 ? -894 : 1); need(has(v), "video: a failure is the verdict"); out.clear();
    for (unsigned i = 0; i < 20; ++i) told(b, 0x20, i, 1, 2, 3);
    asl_second(200); asl_second(201); need(lines("drawn 3 times") == 20 && longest < 300, "video: many"); out.clear(); asl_second(600); need(has("last minute") == shaders, "video: the shaders' minute only with their switch"); puts("ok"); return 0;
}
int main(int argc, char **argv) {
    const std::string c = argc > 1 ? argv[1] : "";
    if (c == "pictures") return pictures((unsigned)atoi(argv[2]), atoi(argv[3]) != 0);
    if (c == "picmissing") {gArg = 8186201110519ull + (1ull << 43); asl_setup(); need(has("rows 0, ") && has("[nmp] switch") && lines("WANTED, BUT NOT IN THIS DRIVER") == 2, "video: an old driver"); out.clear(); for (unsigned t = 1; t < 300; ++t) asl_second(t); need(lines("\n") == 1 && has("verdict -893\n"), "video: an old driver, its code"); puts("ok"); return 0;}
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
