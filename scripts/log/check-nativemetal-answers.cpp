// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of NativeMetal's iPadOS 17 decisions (patches/nativemetal 0003, 0004): the hand-off thread's answers, the XR10 answer, the names.
// Built twice by check-nativemetal.py: with and without NM_V2_IPADOS17.
#include <initializer_list>
#include <stdio.h>
#include "NMV2IPadOS17.h"
#include "NMV2ScanoutAnswer.h"
using nm_v2_scanout::AnswerRule;
static int bad;
#define CHECK(x) do {if (!(x)) {printf("FAIL line %d: %s\n", __LINE__, #x); bad = 1;}} while (0)
int main() {
    const uint32_t notReady = 0xe00002d8u, noMemory = 0xe00002bdu, busy = 0xe00002d5u, badArgument = 0xe00002c2u, stale = 0xe00002f0u;
    uint32_t p = 7;
    {   // the default build: as before, the first refusal ends it, success does not
        AnswerRule r(false);
        CHECK(r.answered(AnswerRule::kOk, &p) && p == 0);
        for (uint32_t s : {notReady, noMemory, busy, badArgument, stale, 0xe00002d6u, AnswerRule::kUnsupported}) {AnswerRule q(false); CHECK(!q.answered(s, &p) && p == 0);}
    }
    for (uint32_t s : {notReady, noMemory, busy, badArgument, stale, 0xe00002bcu}) {   // one refused frame: goes on, short pause
        AnswerRule r(true);
        CHECK(r.answered(s, &p) && p == 2);
        CHECK(r.refused() == 1);
        CHECK(r.answered(AnswerRule::kOk, &p) && p == 0);
        CHECK(r.answered(s, &p) && p == 2);   // a good frame starts the pauses over
    }
    for (uint32_t s : {0xe00002c7u, 0xe00002e2u, 0xe00002cdu, 0x10000003u}) {AnswerRule r(true); CHECK(!r.answered(s, &p));}   // not for this process, or gone
    {   // only refusals: pauses grow to 500 ms, it ends after about two minutes
        AnswerRule r(true);
        uint64_t slept = 0, calls = 0; uint32_t last = 0;
        while (r.answered(notReady, &p) && calls < 100000) {CHECK(p >= last && p <= 500); last = p; slept += p; ++calls;}
        CHECK(last == 500 && slept >= 120000 && slept < 121000 && calls < 400);
    }
    {   // refusals between good frames never end it
        AnswerRule r(true);
        for (int i = 0; i < 200000; ++i) CHECK(r.answered(i & 1 ? AnswerRule::kOk : stale, &p));
    }
    using nm_v2_ipados17::answersXR10;
    CHECK(!answersXR10("backboardd", true) && answersXR10("SpringBoard", true) && answersXR10("backboardd", false) && answersXR10(nullptr, true));
#define STR2(x) #x
#define STR(x) STR2(x)
#ifdef NM_V2_IPADOS17
    CHECK(!strcmp(STR(NativeAdrenoMetalDevice), WANT_CLASS) && !strcmp(NM_V2_DEVICE_CLASS, WANT_CLASS));   // the kernel's names (AmethystGpuPlugin.h)
    CHECK(!strcmp(NM_V2_PUBLISH_MARKER, WANT_BUNDLE ".publish") && NM_V2_IOS27_HOOKS == 0);
#else
    CHECK(!strcmp(STR(NativeAdrenoMetalDevice), "NativeAdrenoMetalDevice") && !strcmp(NM_V2_DEVICE_CLASS, "NativeAdrenoMetalDevice"));
    CHECK(!strcmp(NM_V2_PUBLISH_MARKER, "NativeAdrenoMetal.publish") && NM_V2_IOS27_HOOKS == 1);
#endif
    if (!bad) puts("PASS nativemetal answers");
    return bad;
}
