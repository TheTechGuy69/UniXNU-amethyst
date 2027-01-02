// SPDX-License-Identifier: BSD-2-Clause-Patent
// g9a-nm-fix-2 to -6 (PLAN-gpu-G9.md 22): the switches for video colours in NativeMetal (the wallpaper is a video) and its rows about them. amethyst-webkit-lc
// bits 43 to 48, so an image chooses them in its command line: bit 43 rows, 44 fix A, 45 fix B, 46 proof C, 47 C's numbers for 16 to 235, 48 fix D: a video that
// is asked for as ONE texture (the wallpaper, log of g9a-nm-fix-2) becomes an RGB copy, made by the GPU before anybody reads it. The plugin asks the
// driver (NMV2Picture.h there, NativeAdrenoShaderLog.h kinds 5 and 6); without a bit it draws as before. All of this is for every video that QuartzCore draws
// from two planes, not for the wallpaper alone. The rows also tell Apple's one-texture video formats (500 to 549) and every other picture of a million pixels
// and more, for a wallpaper that arrives in another way. Rows hold formats, sizes, addresses and the 12 numbers that turn Y, Cb, Cr into RGB: no picture, no names.
// Included by AmethystGpuShaderLog.h, which reads the ring and hands the rows over. check-picture.py runs this file.
#ifndef AMETHYST_GPU_PICTURE_H
#define AMETHYST_GPU_PICTURE_H
#include "AmethystSwitches.h"
#include "NativeAdrenoShaderLog.h"
#define AGP_VERDICT_S 120u
extern "C" void native_adreno_picture_setup(uint32_t switches) __attribute__((weak));
enum : uint32_t {AGP_LOG = 1, AGP_ALIGN = 2, AGP_FRESH = 4, AGP_BUILT = 8, AGP_VIDEO = 16, AGP_CONVERT = 32};
enum : uint32_t {AGP_SURFACE = 0x10, AGP_SIZE = 0x11, AGP_DRAW = 0x20, AGP_WHERE = 0x21, AGP_FIRST = 0x22, AGP_SECOND = 0x23, AGP_COPY = 0x24, AGP_SHADER = 0x30, AGP_CONVERTED = 0x31, AGP_COPY_TIME = 0x32};
static uint32_t gAgpWant, gAgpOn;
static struct {
    uint32_t surfaces, single, large, draws, matrix, copies, failed, built, unbuilt, made, unmade;
    char name[16]; uint32_t number; int32_t first[6]; bool half;   // the first six numbers wait for the other six of the same draw
} gAgp;
static inline void agp_setup() {
    uint64_t wide = 0;
    gAgpWant = PE_parse_boot_argn("amethyst-webkit-lc", &wide, sizeof wide) ? static_cast<uint32_t>(wide >> AMS_PICTURE_SHIFT) & 63u : 0u;
    if ((gAgpWant & AGP_ALIGN) && (gAgpWant & AGP_FRESH)) gAgpWant &= ~AGP_FRESH;   // one change per start; the plugin does the same
    gAgpOn = native_adreno_picture_setup ? gAgpWant : 0u;
    if (gAgpOn) native_adreno_picture_setup(gAgpOn);
    IOLog("AMETHYST GPU-GR: [nmp] switch: video colours: rows %d, A aligned copy %d, B fresh buffer %d, C built-in BT.709 %d (16 to 235: %d), D RGB copy of a one-texture video %d%s\n", !!(gAgpOn & AGP_LOG), !!(gAgpOn & AGP_ALIGN),
          !!(gAgpOn & AGP_FRESH), !!(gAgpOn & AGP_BUILT), !!(gAgpOn & AGP_VIDEO), !!(gAgpOn & AGP_CONVERT), gAgpWant && !gAgpOn ? " (WANTED, BUT NOT IN THIS DRIVER)" : "");
}
// A half float in thousandths, rounded; the kernel has no floating point.
static inline int32_t agp_thousandths(uint32_t h) {
    const uint32_t e = h >> 10 & 31u, m = h & 1023u;
    if (e == 31u) return h & 0x8000u ? -99999999 : 99999999;
    if (!e) return 0;   // below 0.0001
    const uint64_t scaled = static_cast<uint64_t>(m | 1024u) * 1000u << (e - 1u);   // times 2^24
    const int32_t v = static_cast<int32_t>((scaled + (1u << 23)) >> 24);
    return h & 0x8000u ? -v : v;
}
// What the nine factors mean: Y, Cb, Cr, each for red, green, blue. From ITU-R BT.601 and BT.709; 12 thousandths of room for other roundings (-812 is 812.97).
static inline const char *agp_meaning(const int32_t *v) {
    static const struct {const char *name; int32_t v[9];} known[] = {
        {"BT.709, 0 to 255", {1000, 1000, 1000, 0, -187, 1856, 1575, -468, 0}}, {"BT.709, 16 to 235", {1164, 1164, 1164, 0, -213, 2112, 1793, -533, 0}},
        {"BT.601, 0 to 255", {1000, 1000, 1000, 0, -344, 1772, 1402, -714, 0}}, {"BT.601, 16 to 235", {1164, 1164, 1164, 0, -392, 2017, 1596, -812, 0}},
        {"CHANGES NOTHING: wrong colours", {1000, 0, 0, 0, 1000, 0, 0, 0, 1000}}, {"ALL ZERO: a black picture", {0, 0, 0, 0, 0, 0, 0, 0, 0}}};
    for (const auto &k : known) {
        bool same = true;
        for (unsigned i = 0; i < 9; ++i) same = same && static_cast<uint32_t>(v[i]) - static_cast<uint32_t>(k.v[i]) + 12u <= 24u;   // unsigned: the kernel has no overflow helper for -
        if (same) return k.name;
    }
    return "none that we know";
}
static inline void agp_row(unsigned t, const NativeAdrenoShaderRow &r) {
    const uint32_t part = r.status & 255u, n = r.status >> 8 & 0xffffu;
    const unsigned long long at = static_cast<unsigned long long>(r.us) << 32 | r.hash;
    char text[200];
    switch (part) {
        case AGP_SURFACE: {
            char f[5]; for (unsigned i = 0; i < 4; ++i) {const char c = static_cast<char>(r.hash >> (24 - 8 * i)); f[i] = c > 32 && c < 127 ? c : '?';} f[4] = 0;
            char a[40];
            if ((r.bytes & 255u) == 1) snprintf(a, sizeof a, "is %u", r.bytes >> 8); else snprintf(a, sizeof a, "%s", r.bytes ? "cannot be asked" : "is missing");
            const uint32_t format = r.us & 0xffffu, planes = r.us >> 24; const bool single = format >= 500 && format <= 549, video = single || planes == 2 || planes == 3;
            if (single) ++gAgp.single; else if (video) ++gAgp.surfaces; else ++gAgp.large;
            snprintf(text, sizeof text, "%s '%s', plane %u of %u as pixel format %u, its matrix attribute %s", single ? "ONE-TEXTURE VIDEO surface" : video ? "video surface" : "large surface, no video format,", f, r.us >> 16 & 255u, planes, format, a);
            break;
        }
        case AGP_SIZE:
            snprintf(text, sizeof text, "that surface: %u x %u, range %s, asked for %u times", r.hash & 0xffffu, r.hash >> 16, r.us == 1 ? "16 to 235" : r.us == 2 ? "0 to 255" : "not said", r.bytes); break;
        case AGP_DRAW: {
            static const char *const route[] = {"?", "two planes with the matrix", "ONE texture", "two planes, NO matrix", "one texture with the matrix", "the matrix, planes not seen"};
            const uint32_t way = r.hash & 255u;
            ++gAgp.draws; if (r.hash >> 16) ++gAgp.matrix;
            snprintf(text, sizeof text, "draw: %s, pixel formats %u and %u, buffer %d, switches %u, drawn %u times", way < 6 ? route[way] : "?", r.us & 0xffffu, r.us >> 16, static_cast<int>(r.hash >> 16) - 1, r.hash >> 8 & 255u, r.bytes);
            break;
        }
        case AGP_WHERE: snprintf(text, sizeof text, "numbers at 0x%llx (%u after a multiple of 64), offset %u%s", at, r.hash & 63u, r.bytes, at ? "" : ": NOT READABLE"); break;
        case AGP_COPY:
            if (at) ++gAgp.copies; else ++gAgp.failed;
            snprintf(text, sizeof text, at ? "read from a copy at 0x%llx (%u after a multiple of 64)" : "the copy FAILED, drawn as before (%llx, %u)", at, r.hash & 63u); break;
        case AGP_SHADER:
            if (r.us) ++gAgp.unbuilt; else ++gAgp.built;
            snprintf(text, sizeof text, "shader with BT.709's own numbers: %s, status %d, %u bytes", r.us ? "NOT built, drawn as before" : "built", static_cast<int>(r.us), r.bytes); break;
        case AGP_CONVERTED: {   // NMV2VideoCopy.h: result, matrix, range, whether the surface names a matrix, its number; us; MB now and at most, how often
            static const char *const why[] = {"made", "NOT made: no shader", "NOT made: no memory", "NOT made: over the limit", "NOT made: the GPU job failed", "NOT made: the app draws into it"};
            static const char *const matrix[] = {"BT.601", "BT.709", "BT.2020", "SMPTE 240M"};
            const uint32_t how = r.hash & 255u, m = r.hash >> 8 & 255u;
            if (how) ++gAgp.unmade; else ++gAgp.made;
            char a[24]; if (r.hash >> 17 & 1u) snprintf(a, sizeof a, "%u", r.hash >> 24); else snprintf(a, sizeof a, "none");
            snprintf(text, sizeof text, "RGB copy of a video surface %s, %s, %s, its matrix attribute %s, %u us, copies hold %u MB (most %u), %u times", how < 6 ? why[how] : "?", m < 4 ? matrix[m] : "?", r.hash >> 16 & 1u ? "0 to 255" : "16 to 235", a, r.us,
                     r.bytes & 0xfffu, r.bytes >> 12 & 0xfffu, r.bytes >> 24);
            break;
        }
        case AGP_COPY_TIME:   // from the driver, NativeAdrenoShaderLog.h: between that thread's hand-over of the job and its answer
            if (r.bytes) snprintf(text, sizeof text, "that RGB copy on the GPU: at most %u us from hand-over to finish, the hand-over itself %u us", r.us, r.hash);
            else snprintf(text, sizeof text, "that RGB copy on the GPU: time not known");
            break;
        case AGP_FIRST: case AGP_SECOND: {
            const uint32_t w[3] = {r.hash, r.us, r.bytes}; int32_t v[12];
            for (unsigned i = 0; i < 6; ++i) v[i] = agp_thousandths(w[i / 2] >> (i % 2 * 16) & 0xffffu);
            if (part == AGP_FIRST) {memcpy(gAgp.first, v, sizeof gAgp.first); memcpy(gAgp.name, r.name, sizeof gAgp.name); gAgp.number = n; gAgp.half = true; return;}
            const bool whole = gAgp.half && gAgp.number == n && !strncmp(gAgp.name, r.name, sizeof gAgp.name);
            gAgp.half = false;
            if (!whole) {snprintf(text, sizeof text, "numbers: the first half was lost"); break;}
            memcpy(v + 6, v, 6 * sizeof v[0]); memcpy(v, gAgp.first, sizeof gAgp.first);
            snprintf(text, sizeof text, "numbers (thousandths) Y %d %d %d, Cb %d %d %d, Cr %d %d %d, plus %d %d %d = %s", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11], agp_meaning(v));
            break;
        }
        default: snprintf(text, sizeof text, "part %u: %x %x %x", part, r.hash, r.us, r.bytes); break;
    }
    IOLog("AMETHYST GPU-GR: [nmp] t=%u s %.15s #%u %s\n", t, r.name, n, text);
}
// Did the switch do its work? 1: yes. It does not say that the colours are right: that is for the person in front of the screen.
static inline int agp_verdict() {
    if (gAgpWant & AGP_CONVERT) return gAgp.made && !gAgp.unmade ? 1 : -898;
    if (gAgpWant & AGP_BUILT) return gAgp.built && !gAgp.unbuilt ? 1 : -896;
    if (gAgpWant & AGP_FRESH) return gAgp.copies && !gAgp.failed ? 1 : -895;
    if (gAgpWant & AGP_ALIGN) return gAgp.copies && !gAgp.failed ? 1 : -894;
    return gAgp.draws ? 1 : -893;
}
static inline void agp_second(unsigned t) {
    if (!gAgpWant || t != AGP_VERDICT_S) return;
    IOLog("AMETHYST GPU-GR: [nmp] t=%u s video surfaces %u, one-texture video surfaces %u, large others %u, draws told %u (%u with the matrix), copies %u (failed %u), shaders with own numbers %u (not built %u), RGB copies %u (not made %u), verdict %d\n", t,
          gAgp.surfaces, gAgp.single, gAgp.large, gAgp.draws, gAgp.matrix, gAgp.copies, gAgp.failed, gAgp.built, gAgp.unbuilt, gAgp.made, gAgp.unmade, agp_verdict());
}
#endif
