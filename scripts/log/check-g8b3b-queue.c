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
    // W5 boot 2: the "123" probe's brightness map. A 64 x 40 frame (stride 72 px), black except a white 16 x 8 key at x 0..15, y 32..39
    // and a mid-grey band (luma 128) at x 32..63, y 32..39. Bottom 8 rows as 4 x 2: cell 0 white '@', cell 1 black ' ', cells 2-3 grey '+' (128 * 10 / 256 = 5).
    {static unsigned char px[40 * 72 * 4]; memset(px, 0, sizeof px);
     for (unsigned y = 32; y < 40; ++y) for (unsigned x = 0; x < 64; ++x) {
         unsigned char *q = px + (y * 72 + x) * 4; const unsigned char v = x < 16 ? 255 : x >= 32 ? 128 : 0; q[0] = q[1] = q[2] = v; q[3] = 255; }
     char out[2 * 5]; memset(out, 'x', sizeof out);   // no NUL unless the map writes it
     CHECK(native_legacy_luma_map(px, sizeof px, 72 * 4, 64, 40, 32, 8, 4, 2, out) == 1);
     CHECK(!strcmp(out, "@ ++") && !strcmp(out + 5, "@ ++"));
     char whole[5 * 9]; memset(whole, 'x', sizeof whole);
     CHECK(native_legacy_luma_map(px, sizeof px, 72 * 4, 64, 40, 0, 40, 8, 5, whole) == 1 && !strcmp(whole, "        ") && !strcmp(whole + 36, "@@  ++++"));
     CHECK(native_legacy_luma_map(px, sizeof px, 72 * 4, 64, 40, 33, 8, 4, 2, out) == 0);      // rows past the frame
     CHECK(native_legacy_luma_map(px, sizeof px, 72 * 4, 64, 41, 0, 8, 4, 2, out) == 0);       // frame bigger than the bytes
     CHECK(native_legacy_luma_map(px, sizeof px, 60 * 4, 64, 40, 0, 8, 4, 2, out) == 0);       // stride shorter than a row
     CHECK(native_legacy_luma_map(px, sizeof px, 72 * 4, 64, 40, 0, 1, 4, 2, out) == 0);}      // fewer rows than lines
    if (fails) return 1;
    printf("PASS check-g8b3b-queue\n");
    return 0;
}
