// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8d (PLAN-gpu-G8.md §13.27) host test of the plugin's changed-area helper (drivers/AdrenoMetal/GpuScanoutDamage.h of the overlaid plugin
// sources, patches/plugin/g8d-plugin.patch): band alignment on this panel's strides and the audit's sampling. Built by build-gpu-g8d.py with
// -I <overlay>/drivers/AdrenoMetal, and once per mutant.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "GpuScanoutDamage.h"
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1);}} while (0)
using namespace gpudamage;

int main() {
    const uint32_t W = 1220, H = 2712;
    const size_t frame = 4928, scan = 4880;   // a surface row padded to 64 bytes; the scanout's rows packed (1220 x 4)
    uint32_t y0 = 99, y1 = 99;
    CHECK(kOffsetAlign == 256 && kSampleStep == 16);   // the decided values: >= any offset alignment Turnip asks; 1/256 of the pixels audited
    // 1. alignment: the start moves up to a row whose offsets in both buffers are multiples of 256; the end is kept (clamped to the frame)
    CHECK(alignBand(100, 200, H, frame, scan, &y0, &y1));
    CHECK(y0 <= 100 && y1 == 200 && (uint64_t)y0 * frame % kOffsetAlign == 0 && (uint64_t)y0 * scan % kOffsetAlign == 0);
    for (uint32_t y = y0 + 1; y <= 100; ++y) CHECK((uint64_t)y * frame % kOffsetAlign || (uint64_t)y * scan % kOffsetAlign);   // the nearest one
    CHECK(alignBand(0, 5, H, frame, scan, &y0, &y1) && y0 == 0 && y1 == 5);
    CHECK(alignBand(2700, 9999, H, frame, scan, &y0, &y1) && y1 == H && y0 <= 2700);
    CHECK(!alignBand(50, 50, H, frame, scan, &y0, &y1));                  // empty
    CHECK(!alignBand(3000, 3100, H, frame, scan, &y0, &y1));              // past the frame
    CHECK(!alignBand(10, 20, H, 0, scan, &y0, &y1));                      // no stride
    CHECK(!alignBand(10, 20, H, frame, 0, &y0, &y1));
    CHECK(alignBand(37, 38, H, 1024, 1024, &y0, &y1) && y0 == 37);        // 1024-byte rows: every row aligned
    CHECK(alignBand(7, 9, H, 4100, 4100, &y0, &y1) && y0 == 0);           // an odd stride: only row 0 is aligned
    for (uint32_t s = 1; s < 4000; s += 97) {                             // whatever the band, the aligned start is aligned and not below row 0
        CHECK(alignBand(s % H, s % H + 3, H, frame, scan, &y0, &y1));
        CHECK(y0 <= s % H && (uint64_t)y0 * frame % kOffsetAlign == 0 && (uint64_t)y0 * scan % kOffsetAlign == 0);
    }
    // 2. the audit: equal buffers have no miss; it samples every 16th row and column, never inside the band; alpha is ignored
    std::vector<uint32_t> a(H * (scan / 4)), b(H * (frame / 4));
    for (uint32_t y = 0; y < H; ++y)
        for (uint32_t x = 0; x < W; ++x) {const uint32_t v = (y * 2654435761u) ^ (x * 40503u); a[y * (scan / 4) + x] = v | 0xff000000u; b[y * (frame / 4) + x] = v & 0x00ffffffu;}
    Audit r = audit(a.data(), scan, b.data(), frame, W, H, 0, 0, 0);
    CHECK(r.audited == ((H + 15) / 16) * ((W - 3 + 15) / 16) && r.misses == 0);    // phase 0: rows 0,16,..; columns 3,19,..
    const uint32_t inside = audit(a.data(), scan, b.data(), frame, W, H, 0, H, 0).audited;
    CHECK(inside == 0);                                                              // the whole frame is the band: nothing to audit
    b[160 * (frame / 4) + 3] ^= 0x10u;                                               // one changed pixel on the grid, outside the band
    CHECK(audit(a.data(), scan, b.data(), frame, W, H, 500, 600, 0).misses == 1);
    CHECK(audit(a.data(), scan, b.data(), frame, W, H, 150, 170, 0).misses == 0);    // inside the band: not audited
    b[160 * (frame / 4) + 4] ^= 0x10u;                                               // off the grid of phase 0
    CHECK(audit(a.data(), scan, b.data(), frame, W, H, 500, 600, 0).misses == 1);
    uint32_t seen = 0;                                                               // 256 phases see each changed pixel exactly once
    for (uint32_t p = 0; p < 256; ++p) seen += audit(a.data(), scan, b.data(), frame, W, H, 500, 600, p).misses;
    CHECK(seen == 2);
    {   // and every position of a 16 x 16 cell is some phase's
        bool cell[16][16] = {};
        for (uint32_t p = 0; p < 256; ++p) cell[p % kSampleStep][(p / kSampleStep + p * 7u + 3u) % kSampleStep] = true;
        for (unsigned y = 0; y < 16; ++y) for (unsigned x = 0; x < 16; ++x) CHECK(cell[y][x]);
    }
    b[160 * (frame / 4) + 3] ^= 0x10u; b[160 * (frame / 4) + 4] ^= 0x10u;
    a[320 * (scan / 4) + 3] ^= 0x01000000u;                                          // alpha only
    CHECK(audit(a.data(), scan, b.data(), frame, W, H, 500, 600, 0).misses == 0);
    // 3. refusals: no buffer, or a stride narrower than the row
    CHECK(audit(nullptr, scan, b.data(), frame, W, H, 0, 0, 0).audited == 0);
    CHECK(audit(a.data(), W * 4 - 4, b.data(), frame, W, H, 0, 0, 0).audited == 0);
    CHECK(audit(a.data(), scan, b.data(), W * 4 - 4, W, H, 0, 0, 0).audited == 0);
    printf("PASS check-g8d-plugin: band start aligned to 256 in both buffers (1220x2712, strides 4928/4880), empty/outside/no-stride refused, audit "
           "grid 1/256 outside the band only, 256 phases cover every pixel once, alpha ignored, narrow strides refused\n");
    return 0;
}
