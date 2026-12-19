// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8d (PLAN-gpu-G8.md §13.27): the changed area of each frame, pure C so Test/check-gop-damage.c drives the same code the presenter runs.
// The presenter holds its lock around every call.
//
// The hint: QuartzCore tells IOMobileFramebuffer each frame's dirty rectangle (swap_dirty_region) next to the active regions the display
// driver already checks at request bytes +17 / +81. The dirty rectangle's place in the request (+273: x, y, w, h as 32-bit words; flag byte
// +325) is INFERRED from the user library's layout, not proven: so nothing is trusted until the phone proves it.
//
// Verify before trust (owner, §13.27): mode NGD_SHADOW copies every frame whole and, every NGD_SHADOW_EVERY offers, asks the client to compare
// sampled pixels OUTSIDE the changed band with the scanout first (they must already match: the scanout holds the previous whole frame).
// NGD_PROVE clean audits with a hint promote it to NGD_TRUSTED: band copies (rows y0..y1-1 only), nothing for an unchanged frame, and still a
// whole copy + audit every NGD_AUDIT_EVERY offers (self-heal within about a second). Any miss, in either mode, ends it for the boot:
// NGD_DISTRUSTED copies whole frames only. A frame that reaches the scanout by any other way (the CPU copy, the blank fill) is whole; a frame
// retired without being shown (skipped, late) leaves its change in the carry for the next one; a failed or late GPU copy forces the next
// offer whole (the late copy may have landed over a newer frame).
#ifndef NATIVE_GOP_DAMAGE_H
#define NATIVE_GOP_DAMAGE_H
#include <stdint.h>
#include <stddef.h>
#include "NativeGOPWire.h"
#ifdef KERNEL
#include <libkern/libkern.h>   // snprintf
#else
#include <stdio.h>
#endif
#define NGD_HINT_RECT 273u       // x, y, w, h (32-bit little-endian words) in the original swap request
#define NGD_HINT_FLAG 325u       // byte: 1 = the rectangle was set for this swap
#define NGD_HINT_END 326u        // bytes of the request the hint needs
#define NGD_SHADOW_EVERY 4u      // shadow: one audit per 4 offers
#define NGD_PROVE 100u           // shadow: clean audits with a hint before band copies
#define NGD_AUDIT_EVERY 60u      // trusted: one whole copy + audit per 60 offers
enum {NGD_OFF = 0, NGD_SHADOW = 1, NGD_TRUSTED = 2, NGD_DISTRUSTED = 3};
enum {NGD_HINT_NONE = 0, NGD_HINT_OK = 1, NGD_HINT_BAD = -1};
typedef struct {uint32_t y0, y1;} NgdBand;    // rows y0..y1-1; empty when y0 >= y1
typedef struct {uint32_t mode, y0, y1, phase;} NgdOffer;   // NGPSwap2's damage fields
typedef struct {
    int state;
    uint32_t width, height;
    int carry_full; NgdBand carry;   // change since the scanout last held a whole frame, from frames not shown
    int force_full;                  // the next offer is whole (after a failed / late copy)
    uint64_t offers, audit_due;      // offers since start; offers since the last audit
    uint64_t clean;                  // clean audits with a hint (shadow)
    uint32_t phase;                  // the audit's sample phase, rotated every audit
    int pending; NgdOffer last;      // the offer in flight
    // [g8y]
    uint64_t hint_ok, hint_none, hint_bad, full, band, none, audits, audited, misses, kib, kib_full, late_full;
    uint64_t trusted_at, distrusted_at;   // offer counts (0: never)
} NgdState;
static inline void ngd_init(NgdState *d, int on, uint32_t width, uint32_t height) {
    __builtin_memset(d, 0, sizeof *d);
    d->state = on ? NGD_SHADOW : NGD_OFF; d->width = width; d->height = height;
}
static inline uint32_t ngd_word(const unsigned char *p) {return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;}
// The swap's hint as a row band (the copy is row-granular). NGD_HINT_NONE: the flag is 0 (no rectangle this swap).
static inline int ngd_hint(const unsigned char *request, size_t size, uint32_t width, uint32_t height, NgdBand *out) {
    out->y0 = out->y1 = 0;
    if (!request || size < NGD_HINT_END || !width || !height) return NGD_HINT_BAD;
    const unsigned flag = request[NGD_HINT_FLAG];
    if (flag == 0) return NGD_HINT_NONE;
    if (flag != 1) return NGD_HINT_BAD;
    const uint32_t x = ngd_word(request + NGD_HINT_RECT), y = ngd_word(request + NGD_HINT_RECT + 4),
                   w = ngd_word(request + NGD_HINT_RECT + 8), h = ngd_word(request + NGD_HINT_RECT + 12);
    if (!w || !h || x >= width || y >= height || w > width - x || h > height - y) return NGD_HINT_BAD;
    out->y0 = y; out->y1 = y + h;
    return NGD_HINT_OK;
}
static inline void ngd_count(NgdState *d, int hint) {
    if (hint == NGD_HINT_OK) ++d->hint_ok; else if (hint == NGD_HINT_NONE) ++d->hint_none; else ++d->hint_bad;
}
static inline void ngd_union(NgdBand *a, NgdBand b) {
    if (b.y0 >= b.y1) return;
    if (a->y0 >= a->y1) {*a = b; return;}
    if (b.y0 < a->y0) a->y0 = b.y0;
    if (b.y1 > a->y1) a->y1 = b.y1;
}
// A frame retired without reaching the scanout: its change waits for the next frame. No usable hint = the next frame is whole.
static inline void ngd_skipped(NgdState *d, int hint, NgdBand band) {
    ngd_count(d, hint);
    if (hint != NGD_HINT_OK) d->carry_full = 1; else ngd_union(&d->carry, band);
}
// The scanout received a whole frame some other way (CPU copy, blank fill): nothing is owed.
static inline void ngd_whole(NgdState *d) {d->carry_full = 0; d->carry.y0 = d->carry.y1 = 0;}
// An offer: what the client is asked to do. The carry moves into this offer.
static inline NgdOffer ngd_offer(NgdState *d, int hint, NgdBand band) {
    ngd_count(d, hint);
    NgdOffer o = {NGPD_FULL, 0, d->height, 0};
    NgdBand u = d->carry;
    int whole = d->carry_full || d->force_full || hint != NGD_HINT_OK;
    if (hint == NGD_HINT_OK) ngd_union(&u, band);
    ngd_whole(d); d->force_full = 0;
    ++d->offers; ++d->audit_due;
    if (d->state == NGD_SHADOW) {
        // Whole copies; an audit when due and the band is known (whole frames have nothing outside to compare).
        if (!whole && d->audit_due >= NGD_SHADOW_EVERY) {
            d->audit_due = 0; o.mode = NGPD_FULL | NGPD_AUDIT; o.y0 = u.y0; o.y1 = u.y1; o.phase = d->phase++;
        }
    } else if (d->state == NGD_TRUSTED && !whole) {
        if (d->audit_due >= NGD_AUDIT_EVERY) {
            d->audit_due = 0; o.mode = NGPD_FULL | NGPD_AUDIT; o.y0 = u.y0; o.y1 = u.y1; o.phase = d->phase++;
        } else if (u.y0 >= u.y1) {o.mode = NGPD_NONE; o.y0 = o.y1 = 0;}
        else {o.mode = NGPD_BAND; o.y0 = u.y0; o.y1 = u.y1;}
    }
    d->pending = 1; d->last = o;
    return o;
}
static inline uint64_t ngd_frame_kib(const NgdState *d) {return ((uint64_t)d->width * d->height * 4u + 1023u) / 1024u;}
// The client's report. ok = the copy succeeded on time; late = it completed after the display had taken the CPU copy (or with an error).
// A client without G8d reports nothing (have = 0): the frame counts as whole.
static inline void ngd_done(NgdState *d, int ok, int late, int have, uint32_t mode, uint32_t kib, uint32_t audited, uint32_t misses) {
    if (!d->pending) return;
    d->pending = 0;
    d->kib_full += ngd_frame_kib(d);
    if (!ok || late) {d->force_full = 1; d->carry_full = 1; ++d->late_full; return;}
    if (!have) {mode = NGPD_FULL; kib = (uint32_t)ngd_frame_kib(d); audited = misses = 0;}
    d->kib += kib;
    mode &= NGPD_MODE_MASK;
    if (mode == NGPD_BAND) ++d->band; else if (mode == NGPD_NONE) ++d->none; else ++d->full;
    if (!(d->last.mode & NGPD_AUDIT) || !have) return;
    ++d->audits; d->audited += audited; d->misses += misses;
    if (misses) {
        if (d->state == NGD_SHADOW || d->state == NGD_TRUSTED) {d->state = NGD_DISTRUSTED; d->distrusted_at = d->offers;}
        return;
    }
    if (!audited) return;   // nothing compared (the band covered every sampled row): proves nothing
    if (d->state == NGD_SHADOW && ++d->clean >= NGD_PROVE) {d->state = NGD_TRUSTED; d->trusted_at = d->offers;}
}
static inline const char *ngd_state_name(int s) {
    return s == NGD_SHADOW ? "shadow" : s == NGD_TRUSTED ? "trusted" : s == NGD_DISTRUSTED ? "distrusted" : "off";
}
// [g8y] every 60 s (cumulative since boot).
static inline int ngd_row(char *out, size_t size, unsigned seconds, const NgdState *d) {
    const uint64_t saved = d->kib_full > d->kib ? (d->kib_full - d->kib) * 100u / d->kib_full : 0;
    return snprintf(out, size,
        "[g8y] t=%u s damage=%s frames full=%llu band=%llu none=%llu late=%llu copied=%llu MiB of %llu MiB whole (saved %llu%%) "
        "hints ok=%llu none=%llu bad=%llu audits=%llu px=%llu misses=%llu clean=%llu trusted-at=%llu distrusted-at=%llu",
        seconds, ngd_state_name(d->state), (unsigned long long)d->full, (unsigned long long)d->band, (unsigned long long)d->none,
        (unsigned long long)d->late_full, (unsigned long long)(d->kib >> 10), (unsigned long long)(d->kib_full >> 10), (unsigned long long)saved,
        (unsigned long long)d->hint_ok, (unsigned long long)d->hint_none, (unsigned long long)d->hint_bad, (unsigned long long)d->audits,
        (unsigned long long)d->audited, (unsigned long long)d->misses, (unsigned long long)d->clean, (unsigned long long)d->trusted_at,
        (unsigned long long)d->distrusted_at);
}
#endif
