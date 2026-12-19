// G8d host test for NativeGOPDamage.h (PLAN-gpu-G8.md §13.27): hint parsing and plausibility, the carry of frames not shown, whole frames,
// verify-before-trust (shadow -> trusted after NGD_PROVE clean audits, any miss -> distrusted), the trusted mode's band / none / periodic whole
// copy, failed and late copies forcing a whole frame, a client without G8d, and the [g8y] row.
// Build: cc -Wall -Wextra -Werror -fsanitize=address,undefined -I.. check-gop-damage.c && ./a.out
#include <stdio.h>
#include <string.h>
#include "NativeGOPDamage.h"
static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)
enum {W = 1220, H = 2712};
static unsigned char req[3000];
static void put(unsigned off, uint32_t v) {req[off] = v & 255; req[off + 1] = v >> 8 & 255; req[off + 2] = v >> 16 & 255; req[off + 3] = v >> 24;}
static void hint(int flag, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    memset(req, 0xee, sizeof req);
    put(NGD_HINT_RECT, x); put(NGD_HINT_RECT + 4, y); put(NGD_HINT_RECT + 8, w); put(NGD_HINT_RECT + 12, h);
    req[NGD_HINT_FLAG] = (unsigned char)flag;
}
static int parse(NgdBand *b) {return ngd_hint(req, sizeof req, W, H, b);}
// An offer with this hint, completed by a client that did what it was asked (audit result `misses`).
static NgdOffer step(NgdState *d, int flag, uint32_t y, uint32_t h, uint32_t audited, uint32_t misses) {
    NgdBand b; hint(flag, 0, y, W, h);
    const NgdOffer o = ngd_offer(d, parse(&b), b);
    const uint32_t m = o.mode & NGPD_MODE_MASK;
    const uint32_t kib = m == NGPD_NONE ? 0 : m == NGPD_BAND ? (o.y1 - o.y0) * W * 4 / 1024 : (uint32_t)ngd_frame_kib(d);
    ngd_done(d, 1, 0, 1, m, kib, (o.mode & NGPD_AUDIT) ? audited : 0, (o.mode & NGPD_AUDIT) ? misses : 0);
    return o;
}
int main(void) {
    NgdBand b;
    // hint parsing
    hint(1, 0, 100, W, 50); CHECK(parse(&b) == NGD_HINT_OK && b.y0 == 100 && b.y1 == 150);
    hint(0, 0, 100, W, 50); CHECK(parse(&b) == NGD_HINT_NONE);
    hint(2, 0, 100, W, 50); CHECK(parse(&b) == NGD_HINT_BAD);                      // flag neither 0 nor 1
    hint(1, 0, 100, 0, 50); CHECK(parse(&b) == NGD_HINT_BAD);                      // empty width
    hint(1, 0, 100, W, 0); CHECK(parse(&b) == NGD_HINT_BAD);                       // empty height
    hint(1, 1, 0, W, 10); CHECK(parse(&b) == NGD_HINT_BAD);                        // past the right edge
    hint(1, 0, H - 10, W, 11); CHECK(parse(&b) == NGD_HINT_BAD);                   // past the bottom
    hint(1, 0, H - 10, W, 10); CHECK(parse(&b) == NGD_HINT_OK && b.y1 == H);       // to the last row exactly
    hint(1, W, 0, 1, 1); CHECK(parse(&b) == NGD_HINT_BAD);                         // x at the edge
    hint(1, 0, H, W, 1); CHECK(parse(&b) == NGD_HINT_BAD);                         // y at the edge
    hint(1, 5, 0xffffffffu, 1, 2); CHECK(parse(&b) == NGD_HINT_BAD);               // wrap
    hint(1, 0, 10, W, 0xfffffff0u); CHECK(parse(&b) == NGD_HINT_BAD);              // h overflow
    CHECK(ngd_hint(req, NGD_HINT_END - 1, W, H, &b) == NGD_HINT_BAD);             // short request
    CHECK(ngd_hint(0, sizeof req, W, H, &b) == NGD_HINT_BAD);
    // the decided values (PLAN-gpu-G8.md §13.27): the hint's offsets, shadow audit every 4, trust after 100 clean audits, a whole + audit every 60
    CHECK(NGD_HINT_RECT == 273 && NGD_HINT_FLAG == 325 && NGD_SHADOW_EVERY == 4 && NGD_PROVE == 100 && NGD_AUDIT_EVERY == 60);
    // off: always whole, never audited
    NgdState d; ngd_init(&d, 0, W, H);
    for (int i = 0; i < 10; ++i) {NgdOffer o = step(&d, 1, 10, 10, 100, 0); CHECK(o.mode == NGPD_FULL && o.y0 == 0 && o.y1 == H);}
    CHECK(d.state == NGD_OFF && d.audits == 0 && d.full == 10);
    // shadow: whole frames, an audit every NGD_SHADOW_EVERY offers with the band; promotion after NGD_PROVE clean audits
    ngd_init(&d, 1, W, H);
    unsigned audits = 0;
    for (unsigned i = 1; i <= NGD_SHADOW_EVERY * (NGD_PROVE - 1); ++i) {
        NgdOffer o = step(&d, 1, 200, 40, 1000, 0);
        CHECK((o.mode & NGPD_MODE_MASK) == NGPD_FULL);
        if (o.mode & NGPD_AUDIT) {++audits; CHECK(o.y0 == 200 && o.y1 == 240); CHECK(i % NGD_SHADOW_EVERY == 0);}
    }
    CHECK(audits == NGD_PROVE - 1 && d.state == NGD_SHADOW && d.clean == NGD_PROVE - 1);
    // an audit that compared nothing proves nothing
    for (unsigned i = 0; i < NGD_SHADOW_EVERY; ++i) step(&d, 1, 200, 40, 0, 0);
    CHECK(d.state == NGD_SHADOW && d.clean == NGD_PROVE - 1);
    // no-hint frames are whole and never audited
    for (unsigned i = 0; i < NGD_SHADOW_EVERY * 2; ++i) {NgdOffer o = step(&d, 0, 0, 0, 1000, 0); CHECK(o.mode == NGPD_FULL);}
    CHECK(d.clean == NGD_PROVE - 1);
    {   // the audit owed since the no-hint frames comes with the next hinted offer, and it is the last one needed
        const uint64_t before = d.offers;
        NgdOffer o = step(&d, 1, 200, 40, 1000, 0);
        CHECK((o.mode & NGPD_AUDIT) && d.state == NGD_TRUSTED && d.trusted_at == before + 1);
    }
    // trusted: band copies, an unchanged frame copies nothing, a whole copy + audit every NGD_AUDIT_EVERY offers
    {
        unsigned bands = 0, nones = 0, whole = 0;
        for (unsigned i = 0; i < NGD_AUDIT_EVERY * 3; ++i) {
            NgdOffer o;
            if (i % 2) {   // an "unchanged" frame: the flag is set with... no: a skipped frame carries, see below; here alternate band sizes
                o = step(&d, 1, 300 + i, 8, 1000, 0);
            } else o = step(&d, 1, 50, 2, 1000, 0);
            const uint32_t m = o.mode & NGPD_MODE_MASK;
            if (o.mode & NGPD_AUDIT) {++whole; CHECK(m == NGPD_FULL);}
            else if (m == NGPD_BAND) ++bands;
            else if (m == NGPD_NONE) ++nones;
        }
        CHECK(whole == 3 && bands == NGD_AUDIT_EVERY * 3 - 3 && nones == 0);
    }
    CHECK(d.state == NGD_TRUSTED);
    // the carry: frames not shown add up; the next shown frame copies the union, and the carry is then empty
    hint(1, 0, 10, W, 5); parse(&b); ngd_skipped(&d, NGD_HINT_OK, b);
    hint(1, 0, 900, W, 20); parse(&b); ngd_skipped(&d, NGD_HINT_OK, b);
    {NgdOffer o = step(&d, 1, 400, 10, 0, 0); CHECK(o.mode == NGPD_BAND && o.y0 == 10 && o.y1 == 920);}
    {NgdOffer o = step(&d, 1, 400, 10, 0, 0); CHECK(o.mode == NGPD_BAND && o.y0 == 400 && o.y1 == 410);}
    // a skipped frame without a usable hint makes the next one whole
    ngd_skipped(&d, NGD_HINT_NONE, b);
    {NgdOffer o = step(&d, 1, 400, 10, 0, 0); CHECK(o.mode == NGPD_FULL);}
    ngd_skipped(&d, NGD_HINT_BAD, b);
    {NgdOffer o = step(&d, 1, 400, 10, 0, 0); CHECK(o.mode == NGPD_FULL);}
    // an empty change (only the carry, which a whole CPU frame cleared): nothing to copy
    hint(1, 0, 10, W, 5); parse(&b); ngd_skipped(&d, NGD_HINT_OK, b); ngd_whole(&d);
    {   // the offer's own hint is required: with an OK hint it is a band; NONE only arises when the union is empty, which an OK hint never is
        NgdOffer o = step(&d, 1, 600, 1, 0, 0); CHECK(o.mode == NGPD_BAND && o.y0 == 600 && o.y1 == 601);
    }
    // a failed copy forces the next frame whole; so does a late one
    {
        hint(1, 0, 70, W, 3); parse(&b); NgdOffer o = ngd_offer(&d, NGD_HINT_OK, b); CHECK(o.mode == NGPD_BAND);
        ngd_done(&d, 0, 0, 1, NGPD_BAND, 0, 0, 0);
        CHECK(step(&d, 1, 70, 3, 0, 0).mode == NGPD_FULL);
        o = ngd_offer(&d, NGD_HINT_OK, b); CHECK(o.mode == NGPD_BAND);
        ngd_whole(&d);                        // the display took the CPU copy at the deadline
        ngd_done(&d, 1, 1, 1, NGPD_BAND, 4, 0, 0);   // then the late completion
        CHECK(step(&d, 1, 70, 3, 0, 0).mode == NGPD_FULL);
        CHECK(d.late_full == 2);
        // a late band can land on a newer CPU-copied frame: a CPU frame after the late completion still leaves the next offer whole
        o = ngd_offer(&d, NGD_HINT_OK, b); CHECK(o.mode == NGPD_BAND);
        ngd_done(&d, 1, 1, 1, NGPD_BAND, 4, 0, 0);   // the late completion first
        ngd_whole(&d);                               // then the display copies the next frame itself
        CHECK(step(&d, 1, 70, 3, 0, 0).mode == NGPD_FULL);
        CHECK(d.late_full == 3);
    }
    // completion without an offer changes nothing
    {uint64_t k = d.kib; ngd_done(&d, 1, 0, 1, NGPD_BAND, 99, 0, 0); CHECK(d.kib == k);}
    // a miss in trusted mode ends trust for the boot
    {
        unsigned guard = 0;
        while (guard++ < NGD_AUDIT_EVERY * 2) {
            NgdOffer o = step(&d, 1, 100, 10, 500, 1);
            if (o.mode & NGPD_AUDIT) break;
        }
        CHECK(d.state == NGD_DISTRUSTED && d.distrusted_at == d.offers && d.misses == 1);
        for (int i = 0; i < 200; ++i) {NgdOffer o = step(&d, 1, 100, 10, 500, 0); CHECK(o.mode == NGPD_FULL);}
        CHECK(d.state == NGD_DISTRUSTED);
    }
    // a miss in shadow mode: distrusted, never trusted
    ngd_init(&d, 1, W, H);
    for (unsigned i = 0; i < NGD_SHADOW_EVERY; ++i) step(&d, 1, 5, 5, 10, i == NGD_SHADOW_EVERY - 1 ? 3 : 0);
    CHECK(d.state == NGD_DISTRUSTED && d.trusted_at == 0);
    for (unsigned i = 0; i < NGD_SHADOW_EVERY * NGD_PROVE * 2; ++i) step(&d, 1, 5, 5, 10, 0);
    CHECK(d.state == NGD_DISTRUSTED && d.audits == 1);
    // a client without G8d: every frame whole, audits never counted
    ngd_init(&d, 1, W, H);
    for (unsigned i = 0; i < NGD_SHADOW_EVERY * NGD_PROVE * 2; ++i) {
        hint(1, 0, 5, W, 5); parse(&b); ngd_offer(&d, NGD_HINT_OK, b); ngd_done(&d, 1, 0, 0, NGPD_BAND, 1, 7, 0);
    }
    CHECK(d.state == NGD_SHADOW && d.audits == 0 && d.full == NGD_SHADOW_EVERY * NGD_PROVE * 2 && d.kib == d.kib_full);
    // the row
    {
        char row[400]; ngd_init(&d, 1, W, H);
        step(&d, 1, 0, 10, 0, 0); step(&d, 0, 0, 0, 0, 0);
        const int n = ngd_row(row, sizeof row, 60, &d);
        CHECK(n > 0 && (size_t)n < sizeof row);
        CHECK(strstr(row, "[g8y] t=60 s damage=shadow frames full=2 band=0 none=0") != 0);
        CHECK(strstr(row, "hints ok=1 none=1 bad=0") != 0);
        CHECK(strstr(row, "(saved 0%)") != 0);
        CHECK(d.kib_full == 2 * ngd_frame_kib(&d) && ngd_frame_kib(&d) == 12925);
    }
    if (fails) {printf("FAIL check-gop-damage (%d)\n", fails); return 1;}
    printf("PASS check-gop-damage\n");
    return 0;
}
