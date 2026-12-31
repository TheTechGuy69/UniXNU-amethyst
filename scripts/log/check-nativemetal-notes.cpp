// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of NativeMetal's shader notes and refusal notes (patches/nativemetal 0006, 0007). Built by check-nativemetal.py against the driver's own header too.
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "NMV2RefusalNote.h"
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
    {   // 0007: what was refused, why, once each
        using namespace nm_v2_refusal;
        Pipeline p{}; p.samples = 1; p.shader[0] = p.shader[1] = true; p.error = -5;
        const auto is = [&](uint32_t w, uint32_t value, uint32_t where) {const Refusal r = why(p); return r.why == w && r.value == value && r.where == where;};
        CHECK(is(kOther, 0xfffffffbu, 0));
        p.samples = 8; CHECK(is(kSamples, 8, 0)); p.samples = 4; CHECK(is(kOther, 0xfffffffbu, 0)); p.samples = 1;
        p.colour[0] = 80; p.colourKnown[0] = true; p.colour[7] = 550; CHECK(is(kColour, 550, 7)); p.colour[7] = 5ull << 32 | 550; CHECK(is(kColour, UINT32_MAX, 7));
        p.vertex[0] = 31; p.vertexKnown[0] = true; p.vertex[30] = 54; CHECK(is(kVertex, 54, 30));
        p.shader[1] = false; CHECK(is(kShader, 0xfffffffbu, 1)); p.shader[0] = false; CHECK(is(kShader, 0xfffffffbu, 0));
        Teller t; const Refusal a = {kColour, 550, 0};
        CHECK(t.tell(kPipeline, a, &n) && n.kind == kPipeline && n.hash == 550 && n.us == kColour && n.bytes == 0 && n.status == 0 && n.hits == 0);
        CHECK(nsl_note(&log, "backboardd", &n, sizeof n) == NSL_OK && log.refused == 1 && log.misses == 1);
        CHECK(!t.tell(kPipeline, a, &n) && t.tell(kPipeline, {kColour, 550, 1}, &n) && t.tell(kPipeline, {kColour, 551, 0}, &n) && t.tell(kTexture, {kSurface, 550, 0}, &n) && !t.tell(kTexture, {kSurface, 550, 0}, &n));
        CHECK(n.kind == kTexture && nsl_note(&log, "backboardd", &n, sizeof n) == NSL_OK && log.refused == 2);
        unsigned more = 0; for (uint32_t i = 0; i < 100; ++i) more += t.tell(kTexture, {kPlain, 1000 + i, 0}, &n);
        CHECK(more == Teller::kMost - 4);
        Teller off; CHECK(off.tell(kPipeline, a, &n)); off.answered(0); CHECK(off.tell(kPipeline, {kColour, 1, 0}, &n)); off.answered(-5); CHECK(!off.tell(kPipeline, {kColour, 2, 0}, &n));
        CHECK(kPipeline == NSL_PIPELINE && kTexture == NSL_TEXTURE && kColour == 1 && kVertex == 2 && kSamples == 3 && kShader == 4 && kOther == 5 && kPlain == 6 && kBuffer == 7 && kSurface == 8);
    }
    puts(bad ? "bad" : "ok");
    return bad;
}
