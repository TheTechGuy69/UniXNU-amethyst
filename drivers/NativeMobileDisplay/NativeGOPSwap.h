// SPDX-License-Identifier: BSD-2-Clause-Patent
// G8a (PLAN-gpu-G8.md sections 3.3, 4, 10.3): the GPU hand-off swap state machine, pure C so check-gop-swap.c drives the same code the
// presenter runs. The caller holds the presenter's lock around every call; resources (memory descriptor, task mapping) are opaque here and
// released by the caller from the record a transition hands back.
//
// One frame at a time: offer (display) -> deliver (client WAIT_SWAP) -> complete (client COMPLETE_SWAP) or abandon (client died) or expire
// (no completion within the deadline). Owner decisions: a failed or aborted completion, or an expiry, is one presenter failure; the display
// takes the CPU copy for that frame; after NGS_FAILURE_LIMIT (3) failures in a boot the presenter is off for the rest of the boot (every
// offer refused, so every frame is CPU-copied). An expired swap keeps its resources until the late completion or the abandon arrives (the GPU
// may still be reading the frame through the client's mapping), and no new offer is accepted meanwhile; the display was already told.
#ifndef NATIVE_GOP_SWAP_H
#define NATIVE_GOP_SWAP_H
#include <stdint.h>

#define NGS_FAILURE_LIMIT 3u
#define NGS_DEADLINE_MS 100u
// G8a boot 2 (boot 1: -802 after 3 expiries of the first 4 swaps): the plugin (GpuScanoutClient.h serveOne) reads the uncached scanout back
// and compares it with the surface for its first 4 frames BEFORE it completes them, which takes about the whole deadline. An expiry among
// the first NGS_WARMUP_SWAPS offered swaps is counted as warm (the display still takes the CPU copy at the deadline) and not as a failure.
// A GPU error or a client death counts from the first swap.
#define NGS_WARMUP_SWAPS 4u
// Owner 2026-12-11: per warm-up frame the presenter logs a [g8w] row: offer->deliver (the plugin's wait) and deliver->complete (the plugin's GPU
// copy + its scanout readback; the GPU copy alone is the few ms of the [g8] lat rows), and whether it expired. Only the kernel's two timestamps
// exist: the plugin does not report its readback time (moving the readback after the completion is a G8b item: CI + a new add-on).
// G8a boot 4 (owner 2026-12-12, PLAN-gpu-G8.md §13.6; boot 3 = -802: 3 expiries in 3207 swaps under a swipe, GPU queueing behind the render
// backlog): an expiry is no longer a failure. The display takes the CPU copy at the deadline as before; the swap then either completes late
// (status 0: counted late, no failure; it is one of the CPU-copied frames the judge's 2% rule limits), or completes with an error (late_bad:
// a GPU error, a failure), or its client dies (dead: a failure), or nothing arrives by NGS_OVERDUE_MS after the offer (overdue: a failure, once;
// the expired swap still blocks every later offer until it is released). A failure is therefore a GPU error, a client death or no completion
// within 1000 ms. Warm-up swaps (1..NGS_WARMUP_SWAPS) keep their excuse for the expiry and for the overdue mark (boot 3: swap 1 took 809 ms);
// a GPU error or a client death counts from the first swap. Each post-warm-up expiry is reported once it resolves ([g8x] row, first
// NGS_X_ROWS): the kernel's timestamps and the render backlog the display driver measured for that frame.
#define NGS_OVERDUE_MS 1000u
#define NGS_X_ROWS 32u
// kb13 (PLAN-min-boots.md 16; NgsState.evict, off: the code before): a frame nobody can finish any more is let go, so later frames go to the GPU
// again. gr2c's 12705 was not picked up within the deadline (nobody may pick up an expired frame); gr2d's 4296 was picked up by a backboardd that
// died, and the plugin's connection (the GPU driver's) tells the presenter nothing. A frame the living client holds is NEVER let go: the GPU may
// still read it; its late completion frees it, as before.
enum {NGS_EV_UNSEEN = 1, NGS_EV_NOMAP = 2, NGS_EV_DEAD = 3, NGS_EV_KINDS = 4};
// Why the CPU copies, for the log only (kept with the switch off too).
enum {NGS_WHY_NONE = 0, NGS_WHY_CLIENT = 1, NGS_WHY_BUSY = 2, NGS_WHY_OFF = 3};
#define NGS_FALL_SAY 3u        // a fallback is said from its third frame on: one or two frames beside a late one are ordinary
#define NGS_FALL_ROWS 40u      // rows a boot, starts and ends together
typedef struct {
    int on, said, why, say;    // say: 1 start, 2 end: a row is due (the presenter takes it under the gate)
    uint64_t frames, since_ms, frame, count, longest_ms, last_ms, last_frames, rows;   // frame: the one that holds the place (BUSY)
} NgsFall;
enum {NGS_X_LATE = 1, NGS_X_BAD = 2, NGS_X_OVERDUE = 3, NGS_X_DEAD = 4};
typedef struct {
    uint64_t sequence, offered_ms, delivered_ms, done_ms;
    int delivered, outcome, status;
    int32_t depth;                       // render backlog at this frame's first fence poll (submitted - retired), -1 unknown
} NgsXFrame;

typedef struct {
    uint64_t offered_ms, delivered_ms, completed_ms;
    int delivered, completed, expired, status;
} NgsWarmFrame;

typedef struct {
    int offered, delivered, expired;
    int overdue;                         // G8a boot 4: no completion by NGS_OVERDUE_MS (counted once)
    uint64_t owner;                      // kb13: the client (process) that picked it up
    int switched_off;                    // gr2b: this swap's overdue mark was the failure that switched the presenter off
    int32_t depth;                       // set by the presenter after an accepted offer (NgsXFrame.depth)
    uint64_t delivered_at_ms;
    uint64_t sequence, offered_at_ms;
    void *display, *memory, *map;
    uint64_t stride;
    uint32_t width, height;
} NgsSwap;

typedef struct {
    int gpu_mode, online, gpu_client, disabled;
    NgsSwap swap;
    uint64_t next_sequence;
    unsigned failures;
    uint64_t offers, completions, failed, abandoned, expired, refused, refused_off, stale;
    uint64_t warm;                       // expiries among the warm-up swaps (not failures)
    uint64_t late, late_bad, overdue, dead;   // G8a boot 4: what became of the post-warm-up expiries (late_bad/dead: any expired swap)
    uint64_t x_rows;                     // [g8x] rows handed out (at most NGS_X_ROWS)
    uint64_t warmup_swaps;               // swaps 1..warmup_swaps are warm-up (the presenter sets NGS_WARMUP_SWAPS at start)
    uint64_t done_offered_ms;            // the last successful swap's offer time (the [g8] latency)
    NgsWarmFrame warm_frame[NGS_WARMUP_SWAPS];   // swap 1..NGS_WARMUP_SWAPS timing ([g8w] rows)
    // GR-1b: while the GPU probe recovers a hang (window), failures and overdue swaps are kept apart: forgiven when the recovery worked,
    // counted when it did not. last_done: the newest swap that finished without an error, late ones too (sequence = the offer's number).
    int window;
    unsigned window_failures;
    uint64_t window_overdue, forgiven, last_done;   // window_overdue: s->overdue when the window opened
    // gr2b (rule 0: all of it off, the code before). A frame is overdue after 1 s, a hang is called after 2-3 s: so the frame that waits behind the
    // hung job counted before the window opened (gr2: frame 9067). With the rule the window takes that one frame back (held) and drops it only
    // when the recovery worked AND the hung job was another app's. And a presenter that switched itself off tries again after NGS_CALM_MS without
    // trouble, then after twice and four times that, NGS_RETRIES times in a boot; one failure after a retry switches it off again. No retry
    // after a failed recovery. off_seen_ms: the first frame refused in this calm time (0: none yet).
    int rule, held, no_retry;
    unsigned retries;
    uint64_t off_seen_ms, offs, ons;
    uint64_t overdue_ms;                 // gr2c: when the newest overdue mark was made (0 none), for the screen
    int evict;                           // kb13's switch
    uint64_t client, evicted[NGS_EV_KINDS];   // client: the process of the newest WAIT
    NgsFall fall;
    int hold;                            // g9a-nm-fix-1 (the flicker lock): off stays off until the restart, the display holds its picture
} NgsState;
#define NGS_CALM_MS 60000u
#define NGS_RETRIES 3u
#define NGS_WINDOW_OTHER 2               // ngs_window's failed: the recovery worked and the hung job was another app's

// The warm-up record of swap `sequence`, or 0 when it is not a warm-up swap (sequences count per boot from 1 and never restart).
static inline NgsWarmFrame *ngs_warm_frame(NgsState *s, uint64_t sequence) {
    return sequence >= 1 && sequence <= s->warmup_swaps && sequence <= NGS_WARMUP_SWAPS ? &s->warm_frame[sequence - 1] : 0;
}

// What a transition hands back to the caller (outside the lock): resources to release, and whether/how to tell the display.
typedef struct {
    int release;          // release memory/map
    void *memory, *map;
    int notify;           // call native_legacy_gpu_complete(display, status)
    void *display;
    int status;
    int switched_off;     // this transition reached the failure limit
    int evicted;          // kb13: NGS_EV_*, this transition let frame evicted_frame go
    uint64_t evicted_frame;
    int repaint;          // kb13: the GPU may have written this old frame over a newer one: the display shows its newest again
    int x_row;            // G8a boot 4: log x as a [g8x] row
    NgsXFrame x;
} NgsAction;
static inline void ngs_action_clear(NgsAction *a) {__builtin_memset(a, 0, sizeof *a);}
static inline void ngs_swap_clear(NgsSwap *w) {__builtin_memset(w, 0, sizeof *w);}

enum {NGS_OK = 0, NGS_BAD = -1, NGS_NONE = -2};
#define NGS_STATUS_ABORTED ((int)0xe00002eb)   /* kIOReturnAborted */
#define NGS_STATUS_TIMEOUT ((int)0xe00002d6)   /* kIOReturnTimeout */

static inline void ngs_fail(NgsState *s, NgsAction *a) {
    if (s->window) {++s->window_failures; return;}
    if (++s->failures >= NGS_FAILURE_LIMIT && !s->disabled) {s->disabled = 1; a->switched_off = 1; ++s->offs; s->off_seen_ms = 0;}
}
// GR-1b: open = 1 starts the window; 0 ends it, failed: the recovery did not work, so what happened in it counts.
static inline void ngs_window(NgsState *s, int open, int failed, NgsAction *a) {
    ngs_action_clear(a);
    if (open) {
        if (!s->window) s->window_overdue = s->overdue;
        if (!s->window && s->rule && s->swap.offered && s->swap.overdue && s->swap.sequence > s->warmup_swaps && s->failures && s->overdue) {
            s->held = 1; --s->failures; --s->window_overdue;
            if (s->swap.switched_off && !s->hold) {s->swap.switched_off = 0; s->disabled = 0; ++s->ons;}
        }
        s->window = 1; s->off_seen_ms = 0;
        return;
    }
    if (!s->window) return;
    const int other = failed == NGS_WINDOW_OTHER, held = s->held;
    if (other) failed = 0;
    s->held = 0;
    if (held && other) ++s->forgiven;
    else if (held) {++s->window_overdue; s->window = 0; ngs_fail(s, a); s->window = 1;}   // not another app's: it counts after all
    if (failed && s->rule) s->no_retry = 1;
    const unsigned failures = s->window_failures;
    s->window = 0; s->window_failures = 0;
    if (!failed) {s->forgiven += failures; s->overdue = s->window_overdue; return;}
    for (unsigned i = 0; i < failures; ++i) ngs_fail(s, a);
}
static inline int ngs_warmup(const NgsState *s, uint64_t sequence) {return sequence <= s->warmup_swaps;}
// The [g8x] row of an expired post-warm-up swap that resolves now (at most NGS_X_ROWS per boot).
static inline void ngs_x(NgsState *s, const NgsSwap *w, int outcome, int status, uint64_t now_ms, NgsAction *a) {
    if (ngs_warmup(s, w->sequence) || s->x_rows >= NGS_X_ROWS) return;
    ++s->x_rows;
    a->x_row = 1;
    a->x.sequence = w->sequence; a->x.offered_ms = w->offered_at_ms; a->x.delivered_ms = w->delivered_at_ms; a->x.done_ms = now_ms;
    a->x.delivered = w->delivered; a->x.outcome = outcome; a->x.status = status; a->x.depth = w->depth;
}

// gr2b: may a switched-off presenter take this frame? Every condition of an ordinary offer first; the calm time runs from the first refused frame.
static inline int ngs_retry(NgsState *s, uint64_t now_ms) {
    if (s->hold) return 0;   // g9a-nm-fix-1
    if (!s->rule || s->no_retry || s->retries >= NGS_RETRIES) return 0;
    if (s->window || !s->online || !s->gpu_client || s->swap.offered) {s->off_seen_ms = 0; return 0;}
    if (!s->off_seen_ms) {s->off_seen_ms = now_ms ? now_ms : 1; return 0;}
    if (now_ms - s->off_seen_ms < ((uint64_t)NGS_CALM_MS << s->retries)) return 0;
    ++s->retries; ++s->ons;
    s->disabled = 0; s->failures = NGS_FAILURE_LIMIT - 1u; s->off_seen_ms = 0;
    return 1;
}
// gr2b: the late frame on the way now may still turn out to be another app's hang (called after 2-3 s): the minute row waits with its verdict.
#define NGS_UNDECIDED_MS 6000u
static inline int ngs_undecided(const NgsState *s, uint64_t now_ms) {
    return s->rule && !s->window && s->swap.offered && s->swap.overdue && s->swap.sequence > s->warmup_swaps && s->overdue && now_ms - s->swap.offered_at_ms < NGS_UNDECIDED_MS;
}
// kb13, log only: a frame the GPU did not take, and the first one it finished again.
static inline void ngs_fall_refused(NgsState *s, int why, uint64_t now_ms) {
    NgsFall *f = &s->fall;
    if (!f->on) {f->on = 1; f->said = 0; f->frames = 0; f->since_ms = now_ms; f->why = why; f->frame = why == NGS_WHY_BUSY ? s->swap.sequence : 0;}
    if (++f->frames == NGS_FALL_SAY) {f->said = 1; ++f->count; if (f->rows < NGS_FALL_ROWS) {++f->rows; f->say = 1;}}
}
static inline void ngs_fall_over(NgsState *s, uint64_t now_ms) {
    NgsFall *f = &s->fall;
    if (!f->on) return;
    f->on = 0;
    if (!f->said) return;
    f->last_ms = now_ms - f->since_ms; f->last_frames = f->frames;
    if (f->last_ms > f->longest_ms) f->longest_ms = f->last_ms;
    if (f->rows < NGS_FALL_ROWS) {++f->rows; f->say = 2;}
}
// gr2e: frames that reached the screen, by the GPU (finished in time) and by the CPU, since the last row and since boot. Counted, whatever the
// presenter says about itself. A late GPU frame counts for the CPU, which showed it at the deadline.
typedef struct {uint64_t ms, gpu, cpu; uint64_t d_ms, d_gpu, d_cpu;} NgsShown;
static inline void ngs_shown(NgsShown *n, uint64_t now_ms, uint64_t gpu, uint64_t cpu) {
    n->d_ms = n->ms ? now_ms - n->ms : 0; n->d_gpu = gpu - n->gpu; n->d_cpu = (uint32_t)(cpu - n->cpu);
    n->ms = now_ms; n->gpu = gpu; n->cpu = cpu;
}
// kb13: let the held frame go: its resources back to the caller, the place free. The caller has made sure that no GPU work can read it.
static inline void ngs_evict(NgsState *s, int kind, NgsAction *a) {
    a->release = 1; a->memory = s->swap.memory; a->map = s->swap.map;
    a->evicted = kind; a->evicted_frame = s->swap.sequence;
    ++s->evicted[kind];
    ngs_swap_clear(&s->swap);
}
// Display: offer a finished frame. 1 accepted (the caller retained memory), 0 refused (CPU copy).
static inline int ngs_offer(NgsState *s, void *display, void *memory, uint64_t stride, uint32_t width, uint32_t height, uint64_t now_ms) {
    if (!s->gpu_mode || !display || !memory) return 0;
    if (s->disabled && !ngs_retry(s, now_ms)) {++s->refused_off; ngs_fall_refused(s, NGS_WHY_OFF, now_ms); return 0;}
    if (!s->online || !s->gpu_client || s->swap.offered) {
        ++s->refused; ngs_fall_refused(s, s->swap.offered ? NGS_WHY_BUSY : NGS_WHY_CLIENT, now_ms); return 0;
    }
    NgsSwap n; ngs_swap_clear(&n);
    n.offered = 1; n.depth = -1; n.sequence = ++s->next_sequence; n.offered_at_ms = now_ms; n.display = display; n.memory = memory;
    n.stride = stride; n.width = width; n.height = height;
    s->swap = n;
    ++s->offers;
    {NgsWarmFrame *w = ngs_warm_frame(s, n.sequence); if (w) w->offered_ms = now_ms;}
    return 1;
}

// Client WAIT_SWAP: 1 when a frame is waiting to be delivered (the client marks itself waiting either way).
static inline int ngs_ready(NgsState *s) {s->gpu_client = 1; return s->swap.offered && !s->swap.delivered && !s->swap.expired;}
// Client: take the waiting frame (caller maps it after dropping the lock). NGS_NONE when nothing is waiting. ngs_deliver_at also keeps the time.
static inline int ngs_deliver(NgsState *s, uint64_t *sequence) {
    if (!ngs_ready(s)) return NGS_NONE;
    s->swap.delivered = 1; s->swap.owner = s->client;
    *sequence = s->swap.sequence;
    return NGS_OK;
}
static inline int ngs_deliver_at(NgsState *s, uint64_t *sequence, uint64_t now_ms) {
    const int rc = ngs_deliver(s, sequence);
    if (rc == NGS_OK) s->swap.delivered_at_ms = now_ms;
    return rc;
}
// Client: the mapping is made; still the same live swap? NGS_OK stores the map; else the caller drops its map (NGS_BAD).
static inline int ngs_attach_map(NgsState *s, uint64_t sequence, void *map) {
    if (!map || !s->swap.offered || s->swap.expired || s->swap.sequence != sequence) {++s->stale; return NGS_BAD;}
    s->swap.map = map;
    return NGS_OK;
}
// kb13: the frame was picked up but could not be handed over (the mapping failed, or came after the deadline). The client never got an address, so
// nothing can read it: it goes. In time: the display is told and copies it itself (one failure, as the overdue mark would have counted).
static inline int ngs_unmapped(NgsState *s, uint64_t sequence, NgsAction *a) {
    ngs_action_clear(a);
    if (!s->evict || !s->swap.offered || !s->swap.delivered || s->swap.map || s->swap.sequence != sequence) return NGS_NONE;
    const int expired = s->swap.expired;
    void *display = s->swap.display;
    ngs_evict(s, NGS_EV_NOMAP, a);
    if (!expired) {a->notify = 1; a->display = display; a->status = NGS_STATUS_ABORTED; ++s->failed; ngs_fail(s, a);}
    return NGS_OK;
}

// Client COMPLETE_SWAP. NGS_BAD for a sequence that is not the delivered swap (nothing changes).
// G8a boot 4: the completion of an expired swap (the display took the CPU copy at the deadline): late, or late_bad (a GPU error, a failure
// unless the overdue mark already counted one). Takes the clock for the [g8x] row: ngs_complete_at; ngs_complete uses the offer time.
static inline int ngs_complete_at(NgsState *s, uint64_t sequence, int status, uint64_t now_ms, NgsAction *a) {
    ngs_action_clear(a);
    if (!s->swap.offered || !s->swap.delivered || s->swap.sequence != sequence) {++s->stale; return NGS_BAD;}
    const NgsSwap done = s->swap;
    ngs_swap_clear(&s->swap);
    if (!status) s->last_done = done.sequence;
    a->release = 1; a->memory = done.memory; a->map = done.map;
    if (done.expired) {
        if (status) {++s->late_bad; if (!done.overdue) ngs_fail(s, a);}
        else if (!ngs_warmup(s, done.sequence) && !done.overdue) ++s->late;
        if (!done.overdue) ngs_x(s, &done, status ? NGS_X_BAD : NGS_X_LATE, status, now_ms, a);
        if (s->evict) {a->repaint = 1; a->display = done.display;}
        return NGS_OK;
    }
    a->notify = 1; a->display = done.display; a->status = status;
    if (status) {++s->failed; ngs_fail(s, a);} else {ngs_fall_over(s, now_ms); ++s->completions; s->done_offered_ms = done.offered_at_ms;}   // failures are counted per boot, a success does not reset them
    return NGS_OK;
}
static inline int ngs_complete(NgsState *s, uint64_t sequence, int status, NgsAction *a) {
    return ngs_complete_at(s, sequence, status, s->swap.offered ? s->swap.offered_at_ms : 0, a);
}

// The client went away: any swap is returned (display told Aborted unless already expired); counts as a failure when a live swap was held.
// G8a boot 4: an expired swap's client dying is a failure too (dead), unless the overdue mark already counted one; the display is not told again.
static inline int ngs_abandon_at(NgsState *s, uint64_t now_ms, NgsAction *a) {
    ngs_action_clear(a);
    s->gpu_client = 0;
    if (!s->swap.offered) return NGS_NONE;
    const NgsSwap done = s->swap;
    ngs_swap_clear(&s->swap);
    a->release = 1; a->memory = done.memory; a->map = done.map;
    if (done.expired) {
        ++s->dead;
        if (!done.overdue) {ngs_fail(s, a); ngs_x(s, &done, NGS_X_DEAD, NGS_STATUS_ABORTED, now_ms, a);}
        return NGS_OK;
    }
    ++s->abandoned;
    a->notify = 1; a->display = done.display; a->status = NGS_STATUS_ABORTED;
    ngs_fail(s, a);
    return NGS_OK;
}
// kb13: a WAIT from process `client`. A frame another process picked up can never be finished: only backboardd may wait and there is one of it, so
// the earlier one is dead. closing: connections of dead processes whose GPU work the driver has not ended yet; until 0 the frame stays (the GPU
// may still read it) and the next WAIT, at most 0.5 s later, asks again. gpu_client is set again by the ngs_ready that follows.
static inline int ngs_client(NgsState *s, uint64_t client, unsigned closing, uint64_t now_ms, NgsAction *a) {
    ngs_action_clear(a);
    if (!s->evict) return NGS_NONE;
    s->client = client;
    if (!s->swap.offered || !s->swap.delivered || s->swap.owner == client || closing) return NGS_NONE;
    void *display = s->swap.display;
    const uint64_t frame = s->swap.sequence;
    ngs_abandon_at(s, now_ms, a);
    ++s->evicted[NGS_EV_DEAD];
    a->evicted = NGS_EV_DEAD; a->evicted_frame = frame; a->repaint = 1; a->display = display;
    return NGS_OK;
}
static inline int ngs_abandon(NgsState *s, NgsAction *a) {return ngs_abandon_at(s, s->swap.offered ? s->swap.offered_at_ms : 0, a);}

// Deadline check (a timer, at offer + NGS_DEADLINE_MS): an offered swap not completed in time is expired: the display is told Timeout and
// takes the CPU copy; the resources stay with the swap until the late completion or the abandon.
static inline int ngs_expire(NgsState *s, uint64_t sequence, uint64_t now_ms, NgsAction *a) {
    ngs_action_clear(a);
    if (!s->swap.offered || s->swap.expired || s->swap.sequence != sequence || now_ms - s->swap.offered_at_ms < NGS_DEADLINE_MS) return NGS_NONE;
    s->swap.expired = 1;
    ++s->expired;
    a->notify = 1; a->display = s->swap.display; a->status = NGS_STATUS_TIMEOUT;
    {NgsWarmFrame *w = ngs_warm_frame(s, s->swap.sequence); if (w) w->expired = 1;}
    if (ngs_warmup(s, s->swap.sequence)) ++s->warm;   // G8a boot 4: after the warm-up an expiry alone is not a failure (late, overdue or dead decides)
    // kb13: nobody picked it up, so nobody reads it. No client counts as waiting until the next WAIT: without that every frame of a stuck
    // client would cost the display the whole deadline.
    if (s->evict && !s->swap.delivered) {ngs_evict(s, NGS_EV_UNSEEN, a); s->gpu_client = 0;}
    return NGS_OK;
}
// G8a boot 4: the second timer (offer + NGS_OVERDUE_MS): an expired swap still not completed is overdue, one failure (not for warm-up swaps).
// NGS_NONE when the swap is gone, not expired, already marked, or the time has not come.
static inline int ngs_overdue(NgsState *s, uint64_t sequence, uint64_t now_ms, NgsAction *a) {
    ngs_action_clear(a);
    if (!s->swap.offered || !s->swap.expired || s->swap.overdue || s->swap.sequence != sequence || now_ms - s->swap.offered_at_ms < NGS_OVERDUE_MS) return NGS_NONE;
    s->swap.overdue = 1;
    if (ngs_warmup(s, sequence)) return NGS_OK;
    s->overdue_ms = now_ms;
    ++s->overdue;
    ngs_fail(s, a);
    s->swap.switched_off = a->switched_off;
    ngs_x(s, &s->swap, NGS_X_OVERDUE, 0, now_ms, a);
    return NGS_OK;
}

// The presenter's timestamps for a warm-up swap: after a successful ngs_deliver, and after an NGS_OK ngs_complete (late completions too).
// ngs_warm_completed returns 1 exactly once per warm-up swap: the caller logs its [g8w] row from a copy of the record.
static inline void ngs_warm_delivered(NgsState *s, uint64_t sequence, uint64_t now_ms) {
    NgsWarmFrame *w = ngs_warm_frame(s, sequence);
    if (w && !w->delivered) {w->delivered = 1; w->delivered_ms = now_ms;}
}
static inline int ngs_warm_completed(NgsState *s, uint64_t sequence, int status, uint64_t now_ms, NgsWarmFrame *copy) {
    NgsWarmFrame *w = ngs_warm_frame(s, sequence);
    if (!w || w->completed) return 0;
    w->completed = 1; w->completed_ms = now_ms; w->status = status;
    *copy = *w;
    return 1;
}
#endif
