// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8b-3b (PLAN-gpu-G8.md §13.12): host test of NativeLegacyRequest.h's validated-table pruning: native_legacy_queue_holds (the family's
// current request and its TAILQ from the head, bounded), native_legacy_prune_requests (drop what the family no longer holds; keep the GPU
// copy's request and the swap being validated), native_legacy_tracked. Built by build-gpu-g8b3b.py.
#include <stdio.h>
#include <string.h>
#include "NativeLegacyRequest.h"
static int fails;
#define CHECK(c) do {if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;}} while (0)
#define LINK 16u
typedef struct {unsigned char pad[LINK]; const void *next; const void *prev;} Req;   // next at +LINK as in the family (+2960 there)
static void link_queue(unsigned char *queue, Req *const *reqs, unsigned n, const void *current) {
    memset(queue, 0, 24);
    memcpy(queue, &current, 8);
    const void *head = n ? reqs[0] : 0;
    memcpy(queue + 8, &head, 8);
    for (unsigned i = 0; i < n; ++i) reqs[i]->next = i + 1 < n ? reqs[i + 1] : 0;
}
int main(void) {
    static Req a, b, c, d, e, f, g, h, x;
    unsigned char queue[24];
    // holds: current, every linked entry, nothing else
    {
        Req *q[] = {&b, &c, &d};
        link_queue(queue, q, 3, &a);
        CHECK(native_legacy_queue_holds(queue, &a, LINK));
        CHECK(native_legacy_queue_holds(queue, &b, LINK) && native_legacy_queue_holds(queue, &c, LINK) && native_legacy_queue_holds(queue, &d, LINK));
        CHECK(!native_legacy_queue_holds(queue, &e, LINK));
        CHECK(!native_legacy_queue_holds(queue, 0, LINK));
        link_queue(queue, q, 0, 0);
        CHECK(!native_legacy_queue_holds(queue, &b, LINK));
        // a cycle in a broken queue ends (64 steps)
        Req *loop[] = {&b, &c};
        link_queue(queue, loop, 2, 0);
        c.next = &b;
        CHECK(!native_legacy_queue_holds(queue, &e, LINK));
        CHECK(native_legacy_queue_holds(queue, &c, LINK));
    }
    // prune: the restart case (8 entries, 2 still queued, 1 GPU copy, 1 incoming)
    {
        Req *q[] = {&b, &c};
        link_queue(queue, q, 2, 0);
        const void *entries[8] = {&a, &b, &c, &d, &e, &f, &g, &h};
        CHECK(native_legacy_tracked(entries, 8) == 8);
        const unsigned dropped = native_legacy_prune_requests(entries, 8, queue, LINK, &d, &e);
        CHECK(dropped == 4);                                     // a f g h
        CHECK(!entries[0] && entries[1] == &b && entries[2] == &c && entries[3] == &d && entries[4] == &e && !entries[5] && !entries[6] && !entries[7]);
        CHECK(native_legacy_tracked(entries, 8) == 4);
        CHECK(native_legacy_prune_requests(entries, 8, queue, LINK, &d, &e) == 0);   // nothing more to drop
        // the current request is held
        link_queue(queue, q, 0, &x);
        const void *one[2] = {&x, &a};
        CHECK(native_legacy_prune_requests(one, 2, queue, LINK, 0, 0) == 1 && one[0] == &x && !one[1]);
        // an empty table: nothing
        const void *none[3] = {0, 0, 0};
        CHECK(native_legacy_prune_requests(none, 3, queue, LINK, 0, 0) == 0 && native_legacy_tracked(none, 3) == 0);
    }
    if (fails) return 1;
    printf("PASS check-g8b3b-queue\n");
    return 0;
}
