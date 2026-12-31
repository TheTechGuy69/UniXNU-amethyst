// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of NativeMetal's shader notes (patches/nativemetal 0006). Built by check-nativemetal.py against the driver's own header too.
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "NMV2ShaderNote.h"
#include "NativeAdrenoShaderLog.h"
using namespace nm_v2_shader_note;
static int bad;
#define CHECK(x) do {if (!(x)) {printf("FAIL line %d: %s\n", __LINE__, #x); bad = 1;}} while (0)
int main() {
    static NativeAdrenoShaderLog log; nsl_setup(&log);
    const uint8_t key[32] = {0x1a, 0x2b, 0x3c, 0x4d, 0x5e};
    const uint64_t s = 1000000000ull, t0 = 1000 * s;
    Note n = {};
    CHECK(shortHash(key) == 0x1a2b3c4du && shortHash(nullptr) == 0);
    {
        Counter c;
        CHECK(c.hit(t0, &n) && n.kind == kHits && n.hits == 1 && n.hash == 0 && n.us == 0);             // the first one asks whether the driver takes them
        for (int i = 1; i < 60; ++i) CHECK(!c.hit(t0 + i * s, &n));
        CHECK(c.hit(t0 + 60 * s, &n) && n.hits == 60);
        for (int i = 0; i < 5; ++i) CHECK(!c.hit(t0 + 61 * s, &n));
        CHECK(c.miss(t0 + 62 * s, key, 12345678, 2048, 0, &n) && n.kind == kMiss && n.hash == 0x1a2b3c4du && n.us == 12345 && n.bytes == 2048 && n.status == 0 && n.hits == 5);
        CHECK(!c.hit(t0 + 121 * s, &n) && c.hit(t0 + 122 * s, &n) && n.hits == 2);                          // the minute starts at the last note
        CHECK(c.miss(t0, nullptr, ~0ull, ~0ull, 7, &n) && n.hash == 0 && n.us == UINT32_MAX && n.bytes == UINT32_MAX && n.status == 7);
        c.answered(0); CHECK(c.miss(t0, key, 1000, 1, 0, &n));
        CHECK(nsl_note(&log, "backboardd", &n, sizeof n) == NSL_OK && log.misses == 1 && log.us == 1);      // the driver reads the same record
        c.answered(-5); CHECK(!c.miss(t0, key, 1, 1, 0, &n) && !c.hit(t0 + 900 * s, &n));                  // refused once: never again
    }
    CHECK(kMiss == NSL_MISS && kHits == NSL_HITS && offsetof(Note, status) == offsetof(NativeAdrenoAbiShaderNote, status) && offsetof(Note, hits) == offsetof(NativeAdrenoAbiShaderNote, hits));
    puts(bad ? "bad" : "ok");
    return bad;
}
