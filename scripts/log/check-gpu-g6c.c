// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of G6c's guard, ring framing, blit geometry, pixel check and verdict (AmethystGpuG6c.h). The words are also derived from the register
// database by derive-g6-ring.py; here each blit is decoded and drawn into a host band, which must then equal the expected picture exactly.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG6c.h"
#include "AdrenoPM4.h"
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "check-gpu-g6c.c:%d: %s\n", __LINE__, #x); exit(1);}} while (0)
static uint32_t ring[AG5F_RING_BYTES / 4], band[AG6C_MAP_BYTES / 4], regs[0x10000];
static void build(void) {
    memset(ring, 0, sizeof ring);
    for (uint32_t i = 0; i < AG6C_RING_USED; ++i) ring[i] = ag6c_ring_word(i);
}
static struct ag6a_guard fresh(void) {
    struct ag6a_guard g = {0};
    g.enabled = 1; g.mapped = 1; g.ring = ring;
    return g;
}
static struct ag6c_result good(void) {
    struct ag6c_result r = {0};
    r.ran = r.fence7 = r.state_read = r.idle = r.drawn = 1;
    r.fsr = 0x400;
    return r;
}
int main(void) {
    build();
    CHECK(AG6B_RING_USED + AG6C_WORDS + 7 == AG6C_RING_USED && AG6C_WORDS == 206);
    // framing, and every blit drawn into the host band from the registers the ring set
    unsigned at = AG6B_RING_USED, blits = 0;
    while (at < AG6B_RING_USED + AG6C_WORDS) {
        const uint32_t h = ring[at];
        uint32_t built = 0;
        if (h >> 28 == 7) {
            const unsigned op = (h >> 16) & 0x7f, n = h & 0x3fff;
            if (n) CHECK(AdrenoPM4Type7(op, n, &built) == AdrenoPM4Success && built == h);
            if (op == 0x2c) {
                const uint32_t base = regs[0x8c18], pitch = regs[0x8c1a] << 6, tl = regs[0x8505], br = regs[0x8506];
                uint32_t pixel = 0;
                for (unsigned c = 0; c < 4; ++c) pixel |= (regs[0x8c2c + c] & 0xff) << (8 * c);
                CHECK(!(base & 63) && pitch == 4 * AG6C_ROW_BYTES);
                for (uint32_t y = tl >> 16; y <= br >> 16; ++y)
                    for (uint32_t x = tl & 0x3fff; x <= (br & 0x3fff); ++x) {
                        const uint64_t a = (uint64_t)base + (uint64_t)y * pitch + x * 4ull;
                        CHECK(a >= AG6C_IOVA && a + 4 <= AG6C_IOVA + AG6C_MAP_BYTES);
                        band[(a - AG6C_IOVA) / 4] = pixel;
                    }
                ++blits;
            }
            at += 1 + n;
        } else {
            const unsigned reg = (h >> 8) & 0x3ffff, n = h & 0x7f;
            CHECK(h >> 28 == 4 && AdrenoPM4Type4(reg, n, &built) == AdrenoPM4Success && built == h && reg + n <= 0x10000);
            for (unsigned k = 0; k < n; ++k) regs[reg + k] = ring[at + 1 + k];
            at += 1 + n;
        }
    }
    CHECK(at == AG6B_RING_USED + AG6C_WORDS && blits == 16 && ring[AG6C_RING_USED - 1] == 7);
    struct ag6c_result r = good();
    CHECK(ag6c_check(band, &r, 1) == 0);                       // the 16 interleaved blits give exactly the four rectangles
    ag6c_samples(band, &r);
    CHECK(r.sample[0] == 0xffffffffu && r.sample[1] == 0xffff0000u && r.sample[2] == 0xff00ff00u && r.sample[3] == 0xff0000ffu);
    const uint32_t k = (1000 * AG6C_ROW_BYTES - AG6C_MAP_OFFSET) / 4 + 610;
    band[k] = 0; CHECK(ag6c_check(band, &r, 1) == 1 && r.first_bad_x == 610 && r.first_bad_y == 1000);
    CHECK(ag6c_console_ok(0xe3940000u, 1220, 2712, 4880, 32) && !ag6c_console_ok(0xe3940100u, 1220, 2712, 4880, 32) &&
          !ag6c_console_ok(0xe3940000u, 1220, 2712, 4896, 32) && !ag6c_console_ok(0xe3940000u, 1080, 2712, 4880, 32) &&
          !ag6c_console_ok(0xe3940000u, 1220, 2712, 4880, 16) && !ag6c_console_ok(0, 1220, 2712, 4880, 32));
    CHECK(AG6C_MAP_OFFSET <= AG6C_FIRST_ROW * AG6C_ROW_BYTES && (AG6C_LAST_ROW + 1) * AG6C_ROW_BYTES <= AG6C_MAP_OFFSET + AG6C_MAP_BYTES);
    CHECK(AG6C_IOVA + AG6C_MAP_BYTES <= 0x1000000u && AG6C_IOVA >= 0x440000u);   // below the GMEM window, above the render target
    unsigned refusals = 0;
    {struct ag6a_guard g = fresh(); CHECK(ag6c_wptr_allowed(&g, AG5F_WPTR, 330) == 2 && !ag6c_wptr_allowed(&g, AG5F_WPTR, 330));}
    {struct ag6a_guard g = fresh(); CHECK(ag6c_wptr_allowed(&g, AG5F_WPTR, 330) == 2); g.dropped = 1;
     for (unsigned i = 0; i < AG5F_MAX_RETRIES; ++i) CHECK(ag6c_wptr_allowed(&g, AG5F_WPTR, 330) == 1);
     CHECK(!ag6c_wptr_allowed(&g, AG5F_WPTR, 330));}
    for (unsigned c = 0; c < 6; ++c) {
        struct ag6a_guard g = fresh();
        uint32_t off = AG5F_WPTR, value = 330;
        if (c == 0) g.enabled = 0; if (c == 1) g.mapped = 0; if (c == 2) off += 4; if (c == 3) value = 117; if (c == 4) value = 331; if (c == 5) g.ring = 0;
        CHECK(!ag6c_wptr_allowed(&g, off, value) && g.refused == 1 && !g.wptr_stored);
        ++refusals;
    }
    for (uint32_t i = 0; i < AG6C_RING_USED + 4; ++i) {
        struct ag6a_guard g = fresh();
        ring[i] ^= 1;
        CHECK(!ag6c_wptr_allowed(&g, AG5F_WPTR, 330));
        ring[i] ^= 1;
        ++refusals;
    }
    struct ag6a_guard g = fresh();
    CHECK(ag6c_wptr_allowed(&g, AG5F_WPTR, 330) == 2);
    r = good(); CHECK(ag6c_verdict(&g, &r) == 1);
#define V(field, value, want) do {struct ag6c_result x = good(); x.field = value; CHECK(ag6c_verdict(&g, &x) == want);} while (0)
    V(ran, 0, -140); V(stop, 1, -99); V(console_bad, 1, -142); V(adopt_status, 1, -142); V(map_status, 1, -142); V(smmu_attempts, 1, -142);
    V(mapping_bad, 1, -142); V(precondition, 1, -142); V(submit_status, 1, -143); V(wptr_dropped, 1, -143); V(cp_global, 1, -145); V(fsr, 2, -145);
    V(fence7, 0, -143); V(bad_pixels, 1, -144); V(idle, 0, -145); V(state_read, 0, -140); V(drawn, 0, -140); V(changed_after_hold, 9, 1);
    {struct ag6a_guard x = g; x.refused = 1; r = good(); CHECK(ag6c_verdict(&x, &r) == -141);}
    printf("PASS check-gpu-g6c: 213 ring words (framing, 16 blits draw exactly the four rectangles inside the mapping), %u refusals, console, verdicts\n", refusals);
    return 0;
}
