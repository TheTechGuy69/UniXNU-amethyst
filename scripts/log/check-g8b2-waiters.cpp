// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-2: host test of the plugin's waiter registry and freeze rule (UniXNU drivers/AdrenoMetal NativeBridgeWaiters.h, carried by
// patches/plugin/g8b2-plugin.patch). Built by build-gpu-g8b2.py against the patched copy (or a mutant of it), with threads.
#include <stdio.h>
#include <string.h>
#include <thread>
#include <vector>
#include "NativeBridgeWaiters.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
int main() {
    static nbwait::Table t;
    nbwait::Entry e[nbwait::kSlots];
    CHECK(nbwait::snapshot(t, e, nbwait::kSlots) == 0);
    {
        nbwait::Scope a(t, nbwait::kHandlers, 7, 42, 0, 300);
        nbwait::Scope b(t, nbwait::kDrain, 8, 5, 4, 100);
        nbwait::Scope c(t, nbwait::kInFlight, 9, 0, 3, 0);   // time 0 stored as 1
        const unsigned n = nbwait::snapshot(t, e, nbwait::kSlots);
        CHECK(n == 3 && e[0].since == 1 && e[0].kind == nbwait::kInFlight && e[1].since == 100 && e[1].kind == nbwait::kDrain && e[1].value == 4);
        CHECK(e[2].kind == nbwait::kHandlers && e[2].thread == 7 && e[2].object == 42);
        CHECK(nbwait::snapshot(t, e, 2) == 2);   // max respected
    }
    CHECK(nbwait::snapshot(t, e, nbwait::kSlots) == 0);   // scopes left
    // all slots taken: the next one counted, nothing written; a freed slot is reused
    std::vector<int> slots;
    for (unsigned i = 0; i < nbwait::kSlots; ++i) slots.push_back(nbwait::enter(t, nbwait::kEvent, i, i, i, 10 + i));
    CHECK(nbwait::enter(t, nbwait::kEvent, 99, 0, 0, 5) == -1 && t.overflow.load() == 1);
    CHECK(nbwait::snapshot(t, e, nbwait::kSlots) == nbwait::kSlots && e[0].since == 10 && e[nbwait::kSlots - 1].since == 10 + nbwait::kSlots - 1);
    nbwait::leave(t, slots[3]);
    nbwait::leave(t, -1);   // a failed enter's slot: nothing
    CHECK(nbwait::enter(t, nbwait::kEvent, 98, 0, 0, 1000) == 3);
    for (unsigned i = 0; i < nbwait::kSlots; ++i) nbwait::leave(t, (int)i);
    CHECK(nbwait::snapshot(t, e, nbwait::kSlots) == 0);
    // threads entering and leaving while a reader snapshots: every entry read is whole (kind = thread % 9 + 1, object = thread, value = since)
    {
        std::atomic<bool> stop{false};
        std::vector<std::thread> workers;
        for (uint32_t w = 0; w < 8; ++w) workers.emplace_back([&, w] {
            for (uint64_t k = 1; !stop.load(); ++k) {nbwait::Scope s(t, w % 9 + 1, w, w, k * 8 + w, k * 8 + w);}
        });
        unsigned bad = 0, seen = 0;
        for (unsigned r = 0; r < 20000; ++r) {
            const unsigned n = nbwait::snapshot(t, e, nbwait::kSlots);
            for (unsigned i = 0; i < n; ++i) {
                ++seen;
                if (e[i].kind != e[i].thread % 9 + 1 || e[i].object != e[i].thread || e[i].value != e[i].since) ++bad;
                if (i && e[i - 1].since > e[i].since) ++bad;
            }
        }
        stop = true;
        for (auto &w : workers) w.join();
        CHECK(bad == 0);
        printf("  (%u entries read under contention)\n", seen);
    }
    // the freeze rule
    nbwait::Watch w;
    CHECK(nbwait::frozen(w, 1000000, 10, 0, 5, 5) == 0);              // arms
    CHECK(nbwait::frozen(w, 3900000, 10, 0, 5, 5) == 0);              // 2.9 s still
    CHECK(nbwait::frozen(w, 4100000, 10, 0, 5, 5) == 0);              // still 3.1 s but nothing waits, nothing queued: idle, not frozen
    CHECK(nbwait::frozen(w, 4100000, 10, 2500000, 5, 5) == 0);        // a wait 1.6 s old
    CHECK(nbwait::frozen(w, 4100000, 10, 2000000, 5, 5) == 1);        // a wait 2.1 s old
    CHECK(nbwait::frozen(w, 4100000, 10, 0, 6, 5) == 1);              // encoding queued, not done
    CHECK(nbwait::frozen(w, 4200000, 11, 2000000, 6, 5) == 0);        // a commit: not frozen, restarts
    CHECK(nbwait::frozen(w, 7100000, 11, 2000000, 6, 5) == 0 && nbwait::frozen(w, 7300000, 11, 2000000, 6, 5) == 1);
    if (fails) {printf("check-g8b2-waiters: %d FAIL\n", fails); return 1;}
    printf("PASS check-g8b2-waiters: waits registered oldest first, scopes leave, full table counted, slots reused, whole entries under "
           "8 threads; frozen = 3 s without a commit and a wait >= 2 s or encoding queued\n");
    return 0;
}
