// SPDX-License-Identifier: BSD-2-Clause-Patent
// gr2 (PLAN-min-boots.md, boot 1), the board's part: which registers the driver's capture (NativeAdrenoCapture.h) may read and write, its log rows and
// one verdict per switch. No register access here; the probe supplies it. Host test: check-gpu-gr2.cpp.
#ifndef AMETHYST_GPU_CAPTURE_H
#define AMETHYST_GPU_CAPTURE_H
#include "AmethystSwitches.h"
#include "NativeAdrenoCapture.h"
#ifndef AGC2_LOG
#define AGC2_LOG IOLog
#endif
// Register numbers in words. The aperture is read back once; everything else is the driver's own two lists, the debug data word and INT_0.
static inline bool agc2_read_ok(uint32_t reg) {
    if (reg == NAC_APERTURE || reg == NAC_DBG_ADDR || reg == NAC_DBG_DATA || reg == nac_status_reg[0] || reg == nac_status_reg[1]) return true;
    for (unsigned i = 0; i < NAC_GLOBALS; ++i) if (reg == nac_global_regs[i]) return true;
    for (unsigned i = 0; i < NAC_PIPES; ++i) if (reg == nac_pipe_regs[i]) return true;
    return false;
}
// The only writes: which pipe the next reads mean, which debug word, and each one's old value (as last read before our first write). A look may be
// open only between the board's two rows (agc2_look).
struct agc2_guard {uint32_t open, aperture_old, aperture_have, dbg_old, dbg_have, writes;};
static inline void agc2_note_read(struct agc2_guard *g, uint32_t reg, uint32_t v) {   // the first read of a selector in a look is its old value
    if (reg == NAC_APERTURE && !g->aperture_have) {g->aperture_old = v; g->aperture_have = 1;}
    if (reg == NAC_DBG_ADDR && !g->dbg_have) {g->dbg_old = v; g->dbg_have = 1;}
}
static inline bool agc2_write_ok(struct agc2_guard *g, uint32_t reg, uint32_t v) {
    if (!g->open) return false;
    if (reg == NAC_APERTURE) {
        if (!g->aperture_have || !(v == g->aperture_old || v == nac_aperture_of[0] || v == nac_aperture_of[1])) return false;
        g->dbg_have = 0;   // another pipe: its debug choice is its own
        return true;
    }
    return reg == NAC_DBG_ADDR && g->dbg_have && (v == g->dbg_old || (v >= NAC_DBG_FIRST && v <= NAC_DBG_LAST));
}
// When: the healthy sample once, from this second of the hold (owner script minute 12: the pictures page is scrolled); only after it a slow job, every
// 400 ms while the driver wants looks. So before this second only a hang the old rule already found makes us write (its capture).
#define AGC2_SAMPLE_AT 780u
#define AGC2_SAMPLE_TRIES 100u   // calls of up to 50 ms until a job has just begun; no write before that
#define AGC2_LOOK_MS 400u
#define AGC2_LOOKS_BOOT 240u     // looks at slow jobs in one boot
static inline bool agc2_sample_over(uint32_t lc, uint32_t t, uint32_t tries, uint32_t done) {
    return t >= AGC2_SAMPLE_AT && (!(lc & AMS_CAPTURE) || done || tries >= AGC2_SAMPLE_TRIES);
}
static inline bool agc2_look_due(uint32_t lc, bool sample_over, uint32_t look_fence, uint64_t now_ms, uint64_t last_ms, uint32_t looks) {
    return (lc & AMS_SHADOW) && sample_over && look_fence && looks < AGC2_LOOKS_BOOT && (!last_ms || now_ms - last_ms >= AGC2_LOOK_MS);
}
static inline bool agc2_sample_due(uint32_t lc, uint32_t t, uint32_t tries, uint32_t done) {return (lc & AMS_CAPTURE) && !done && t >= AGC2_SAMPLE_AT && tries < AGC2_SAMPLE_TRIES;}
// Where the GPU's power is checked again: before each batch of reads (its first register), the lone INT_0 read, and never before a write that puts a value back.
static inline bool agc2_gate_at(bool write, uint32_t reg, uint32_t v) {(void)v; return !write && (reg == nac_global_regs[0] || reg == NAC_INT0);}
static inline uint32_t agc2_watch(uint32_t lc) {return (lc & AMS_CAPTURE ? NAC_WATCH_CAPTURE : 0u) | (lc & AMS_SHADOW ? NAC_WATCH_SHADOW : 0u);}

// Verdicts: 1 good, 0 not judged (switch off, or nothing happened that could show it), else the code. hangs: recovered ones; captures: those with rows.
static inline int agc2_capture_verdict(uint32_t lc, uint32_t hangs, uint32_t captures, uint32_t aperture_bad, uint32_t unread, const struct NacSample *s) {
    if (!(lc & AMS_CAPTURE)) return 0;
    if (aperture_bad || s->left) return -876;
    if (unread) return -880;
    if (hangs > captures) return -874;
    if (s->done == 2) return -875;
    return s->done == 1 || captures ? 1 : 0;
}
// gr2b: windows whose buffer was mapped but could not be read (the capture's own fault, never the job's).
static inline uint32_t agc2_unread(const struct NacCapture *c) {uint32_t n = 0; for (uint32_t i = 0; i < c->windows; ++i) n += c->window[i].unread != 0; return n;}
static inline int agc2_killed_verdict(uint32_t lc, const uint32_t c[4]) {   // submissions, completed, killed, outstanding: one moment, under the driver's lock
    if (!(lc & AMS_KILLED)) return 0;
    if (c[0] != c[1] + c[2] + c[3]) return -879;
    return c[2] ? 1 : 0;
}
static inline int agc2_shadow_verdict(uint32_t lc, const struct NacWatch *w) {return !(lc & AMS_SHADOW) ? 0 : w->wrong ? -878 : w->slow_count ? 1 : 0;}
static inline uint32_t agc2_ended(uint32_t lc, uint32_t completed, uint32_t killed) {return lc & AMS_KILLED ? completed + killed : completed;}

struct agc2_board {uint32_t t, khz; int temp[2]; uint32_t free_mib;};
static inline void agc2_tag(uint64_t tag, char out[9]) {
    for (unsigned i = 0; i < 8; ++i) {const char c = (char)(tag >> (8 * i)); out[i] = c >= 32 && c < 127 ? c : 0;}
    out[8] = 0;
    if (!out[0]) {out[0] = '?'; out[1] = 0;}
}
static const char *const agc2_pipe[2] = {"BR", "BV"};
typedef unsigned long long agc2_u;
static void agc2_regs_row(const struct NacRegs *r, unsigned n) {
    if (!r->ok) {AGC2_LOG("AMETHYST GPU-GR: [gr2] regs %u NOT READ: register %04x refused\n", n, r->refused); return;}
    AGC2_LOG("AMETHYST GPU-GR: [gr2] regs %u status %08x %08x gfx %08x %08x misc %08x int0 %08x%s cpint %08x\n", n, r->global[0], r->global[1], r->global[2], r->global[3],
             r->global[4], r->global[5], r->global[5] & NAC_INT0_HANG ? " (HANG DETECTOR)" : "", r->global[6]);
    for (unsigned p = 0; p < 2; ++p) {
        const struct NacPipe *q = &r->pipe[p];
        const uint32_t *g = q->reg, *d = q->dbg;
        AGC2_LOG("AMETHYST GPU-GR: [gr2] regs %u %s status %08x rptr %x wptr %x bv-rptr %x fault %08x int %08x protect %08x sqe %08x roq left %08x %08x %08x %08x status %08x %08x %08x\n", n,
                 agc2_pipe[p], q->status, g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[19], g[20], g[21], g[22], g[23], g[24], g[25]);
        for (unsigned l = 0; l < 3; ++l)
            AGC2_LOG("AMETHYST GPU-GR: [gr2] regs %u %s ib%u %08x%08x left %x size %x; debug %08x%08x size %x offset %x\n", n, agc2_pipe[p], l + 1, g[8 + 4 * l], g[7 + 4 * l], g[9 + 4 * l],
                     g[10 + 4 * l], d[4 * l + 1], d[4 * l], d[4 * l + 2], d[4 * l + 3]);
    }
    AGC2_LOG("AMETHYST GPU-GR: [gr2] regs %u pipe choice before %08x, after %08x%s\n", n, r->aperture_old, r->aperture_back, r->left ? ": NOT PUT BACK, code -876" : "");
}
static void agc2_window_rows(const struct NacCapture *c, unsigned i) {
    const struct NacWindow *w = &c->window[i];
    char where[24];
    if (w->level) snprintf(where, sizeof where, "%s ib%u by %s", agc2_pipe[w->pipe], w->level, w->source ? "debug" : "regs");
    else snprintf(where, sizeof where, "%s ring", agc2_pipe[w->pipe]);
    if (!w->ok) {
        if (w->pos.base) AGC2_LOG("AMETHYST GPU-GR: [gr2] at %s %llx + %x of %x words: %s\n", where, (agc2_u)w->pos.base, w->pos.reached, w->pos.size,
                                  w->unread ? "a buffer is there, READING IT FAILED, code -880" : "NO BUFFER of this process there");
        return;
    }
    for (unsigned k = 0; k < i; ++k)
        if (c->window[k].ok && c->window[k].first == w->first && c->window[k].stop == w->stop && !c->window[k].level == !w->level) {
            AGC2_LOG("AMETHYST GPU-GR: [gr2] at %s: the same place as window %u\n", where, k); return;
        }
    struct NacPacket now = {}, was = {};
    if (w->at >= 0) (void)nac_packet(w->word[w->at], &now);
    if (w->before >= 0) (void)nac_packet(w->word[w->before], &was);
    AGC2_LOG("AMETHYST GPU-GR: [gr2] at %s %llx + %x of %x words (window %u): packet %s %x (%u words, %u in), before it %s %x\n", where, (agc2_u)w->pos.base, w->pos.reached, w->pos.size, i,
             w->at < 0 ? "UNKNOWN" : nac_name(now.type, now.id), now.id, now.count, w->at < 0 ? 0u : w->stop - (unsigned)w->at, w->before < 0 ? "UNKNOWN" : nac_name(was.type, was.id), was.id);
    for (unsigned k = 0; k < w->n; k += 8) {
        char row[100]; unsigned at = 0;
        for (unsigned j = k; j < w->n && j < k + 8; ++j) at += (unsigned)snprintf(row + at, sizeof row - at, "%c%08x", j == w->stop ? '>' : ' ', w->word[j]);   // 9 characters each: fits
        AGC2_LOG("AMETHYST GPU-GR: [gr2] words %u.%02u%s\n", i, k, row);
    }
}
static void agc2_life_row(const char *what, const struct NacLife *e, const void *vm, uint64_t sent) {
    const long long ms = (long long)(e->ms - sent);   // unsigned first: negative = before the job
    AGC2_LOG("AMETHYST GPU-GR: [gr2] %s: %s %s%s %llx + %llx handle %llu, %lld ms from the job's start, page %llx, needed until fence %u, finished then %u\n", what,
             e->kind == NAC_MAPPED ? "mapped" : e->kind == NAC_FREE_ASKED ? "free asked" : "unmapped", e->imported ? "surface/app memory" : "buffer", e->vm == vm ? "" : " of ANOTHER process",
             (agc2_u)e->iova, (agc2_u)e->bytes, (agc2_u)e->handle, ms, (agc2_u)e->page, e->need, e->done);
}
// gr2c: how BV got to its place, and the state groups set there (group, words, the passes it counts for: b binning, g tile memory, s normal memory).
static void agc2_words(const char *what, unsigned id, const uint32_t *w, uint32_t n) {
    for (uint32_t k = 0; k < n; k += 8) {
        char row[100]; unsigned at = 0;
        for (uint32_t j = k; j < n && j < k + 8; ++j) at += (unsigned)snprintf(row + at, sizeof row - at, " %08x", w[j]);
        AGC2_LOG("AMETHYST GPU-GR: [gr2c] %s %u.%03u%s\n", what, id, k, row);
    }
}
static void agc2_lead_rows(const struct NacCapture *c) {
    if (!c->lead_at) {AGC2_LOG("AMETHYST GPU-GR: [gr2c] BV stands in no buffer of this process: no way there, no state\n"); return;}
    if (c->lead_unread) {AGC2_LOG("AMETHYST GPU-GR: [gr2c] BV's buffer %llx: READING IT FAILED\n", (agc2_u)c->lead_base); return;}
    AGC2_LOG("AMETHYST GPU-GR: [gr2c] BV's buffer %llx: %u words from word %llu to its place%s; the state groups they set %s\n", (agc2_u)c->lead_base, c->lead_n, (agc2_u)((c->lead_at - c->lead_base) / 4), c->lead_at == c->lead_base ? "" : " (not from its start)",
             c->groups_known ? "follow" : "UNKNOWN (the commands do not chain)");
    agc2_words("lead", 0, c->lead, c->lead_n);
    for (unsigned i = 0; i < NAC_GROUPS; ++i) {
        const struct NacGroup *g = &c->group[i];
        if (!g->set) continue;
        AGC2_LOG("AMETHYST GPU-GR: [gr2c] group %u at %llx: %u words, passes %s%s%s%s\n", i, (agc2_u)g->at, g->header & 0xffffu, g->header >> 20 & 1 ? "b" : "", g->header >> 21 & 1 ? "g" : "",
                 g->header >> 22 & 1 ? "s" : "", g->unread ? ", COULD NOT BE READ" : "");
        agc2_words("group", i, g->word, g->n);
    }
}
static void agc2_capture_rows(const struct NacCapture *c, const struct agc2_board *b, const void *vm, uint64_t sent) {
    char tag[9];
    agc2_tag(c->before_tag, tag);
    AGC2_LOG("AMETHYST GPU-GR: [gr2] capture t=%u s: fence %u of %.19s (pid %u), %u ms old; finished %u, newest %u; before it %u of %s; %s\n", b->t, c->fence, c->name[0] ? c->name : "?", c->pid, c->age_ms,
             c->done, c->last, c->before_fence, tag, c->ok ? "complete" : "NOT COMPLETE");
    AGC2_LOG("AMETHYST GPU-GR: [gr2] board: gpu %u kHz, %d.%d C %d.%d C, free memory %u MiB; page fault %s %08x %08x %08x %08x\n", b->khz, b->temp[0] / 10, b->temp[0] % 10, b->temp[1] / 10, b->temp[1] % 10,
             b->free_mib, c->fault_ok ? "record" : "NOT READ", c->fault[0], c->fault[1], c->fault[2], c->fault[3]);
    for (unsigned i = 0; i < c->jobs; ++i) {
        agc2_tag(c->job[i].tag, tag);
        AGC2_LOG("AMETHYST GPU-GR: [gr2] unfinished: fence %u of %s, %u ms old, %u ring packets\n", c->job[i].fence, tag, c->job[i].age_ms, c->job[i].ibs);
    }
    for (unsigned i = 0; i < c->ib_count && i < NAC_IBS; ++i)
        AGC2_LOG("AMETHYST GPU-GR: [gr2] job buffer %u of %u: %llx, %u words%s\n", i + 1, c->ib_count, (agc2_u)c->ib[i].iova, c->ib[i].words, c->ib[i].live ? "" : " NOT MAPPED");
    agc2_regs_row(&c->regs[0], 1);
    agc2_regs_row(&c->regs[1], 2);
    if (c->regs[0].ok && c->regs[1].ok) AGC2_LOG("AMETHYST GPU-GR: [gr2] 1 ms later: %s\n", nac_position(&c->regs[0]) == nac_position(&c->regs[1]) ? "same place" : "IT MOVED");
    for (unsigned i = 0; i < c->windows; ++i) agc2_window_rows(c, i);
    for (unsigned i = 0; i < c->waits; ++i) {
        static const char *const fn[8] = {"always", "<", "<=", "==", "!=", ">=", ">", "?"};
        const struct NacWaitFact *w = &c->wait[i];
        AGC2_LOG("AMETHYST GPU-GR: [gr2] wait (window %u): %s %llx & %08x %s %08x; CPU sees %08x (%s), RAM %08x (%s)\n", w->window, w->w.kind == 2 ? "register" : "memory", (agc2_u)w->w.at, w->w.mask,
                 fn[w->w.function & 7], w->w.want, w->cpu, w->over & 1 ? "over" : "not over", w->ram, w->live != 1 ? "not read" : w->over & 2 ? "over" : "not over");
        if (w->w.kind != 2)
            AGC2_LOG("AMETHYST GPU-GR: [gr2] wait's memory: %s %llx + %llx handle %llu%s\n", w->live == 2 ? "the driver's own fence page" : w->live ? "buffer" : "NOTHING MAPPED THERE", (agc2_u)w->base,
                     (agc2_u)w->bytes, (agc2_u)w->handle, w->late ? ", mapped AFTER the job was sent" : "");
        if (w->history) agc2_life_row("wait's memory, last event", &w->last, vm, sent);
    }
    if (!c->waits) AGC2_LOG("AMETHYST GPU-GR: [gr2] no wait at the place it stopped\n");
    agc2_lead_rows(c);
    const struct NacLifeView *l = &c->life;
    AGC2_LOG("AMETHYST GPU-GR: [gr2] buffers and surfaces: unmapped too early %u, memory given away %u, address used again %u, freed just before %u, free kept back %u, new %u; list %s%s\n", l->total[1],
             l->total[2], l->total[3], l->total[4], l->total[5], l->total[6], l->complete ? "complete" : "TOO SHORT for this job",
             l->cut ? ", the newest NOT ALL COMPARED (limit)" : "");
    for (unsigned i = 0; i < l->n; ++i) agc2_life_row(nac_life_text(l->cls[i]), &l->row[i], vm, sent);
    AGC2_LOG("AMETHYST GPU-GR: [gr2] not visible here: new content drawn into the same surface, re-use inside one buffer, which other buffers the job reads\n");
}
static void agc2_slow_row(const struct NacSlowRow *r) {
    static const char *const why[4] = {"-", "hang detector", "not moving", "10 s limit"};
    char tag[9], old_[24], new_[48];
    agc2_tag(r->tag, tag);
    if (r->old_ms) snprintf(old_, sizeof old_, "HANG at %u ms", r->old_ms); else snprintf(old_, sizeof old_, "slow");
    if (r->new_ms) snprintf(new_, sizeof new_, "HANG at %u ms (%s)", r->new_ms, why[r->why & 3]); else snprintf(new_, sizeof new_, "slow");
    AGC2_LOG("AMETHYST GPU-GR: [gr2s] slow job fence %u of %s: %u ms, %s; old rule: %s; new rule: %s; moved %u of %u looks, %u not read%s\n", r->fence, tag, r->ms,
             r->end == 2 ? "KILLED by the recovery" : "finished by itself", old_, new_, r->moved, r->reads, r->unread, r->end == 1 && r->new_ms ? ", code -878" : "");
}
// Rows not yet printed; *shown counts them. Older ones than the list holds are said to be lost.
static void agc2_slow_rows(const struct NacWatch *w, uint32_t *shown) {
    const uint32_t n = w->slow_count;
    if (n - *shown > NAC_SLOW_ROWS) {AGC2_LOG("AMETHYST GPU-GR: [gr2s] %u slow jobs not shown\n", n - *shown - NAC_SLOW_ROWS); *shown = n - NAC_SLOW_ROWS;}
    for (; *shown != n; ++*shown) agc2_slow_row(&w->slow[*shown % NAC_SLOW_ROWS]);
}
static void agc2_sample_row(const struct NacSample *s, unsigned t) {
    AGC2_LOG("AMETHYST GPU-GR: [gr2] healthy sample t=%u s: %s; fence %u of %.19s (pid %u) base %llx found by%s%s%s\n", t,
             s->done == 1 ? "RIGHT" : s->done == 2 ? "WRONG REGISTERS, code -875" : s->done ? "NOT JUDGED (the job ended first, or a register was refused)" : "none", s->fence, s->name[0] ? s->name : "?", s->pid, (agc2_u)s->base, s->by & 1 ? " registers" : "",
             s->by & 2 ? " debug" : "", s->by & 4 ? " registers, a buffer outside the job" : "");
    if (s->done) agc2_regs_row(&s->regs, 0);
}
#endif
