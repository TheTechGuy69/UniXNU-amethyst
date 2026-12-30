// SPDX-License-Identifier: BSD-2-Clause-Patent
// gr2f-log (PLAN-min-boots.md 24): the rows of a GPU memory fault's record (NativeAdrenoFault.h). Host-tested by check-fault.py.
#ifndef AMETHYST_GPU_FAULT_H
#define AMETHYST_GPU_FAULT_H
#include "NativeAdrenoFault.h"
#include "AmethystGpuCapture.h"
#define AGF_SEG_ROWS 64u    // rows of 16 words per part of the job
#define AGF_ALL_ROWS 800u   // and in all
// The record's steps in the log window's own blocks (BootLogFault.h); read-sheng-log.py fault_text() has the same order.
enum {AGF_S_REGS = 0, AGF_S_WHO = 1, AGF_S_HITS = 2, AGF_S_PARTS = 3, AGF_S_WORDS = 4, AGF_S_BUFFERS = 13, AGF_S_END = 14, AGF_ROOM = 1008};   // words per step
static uint32_t agf_put64(uint32_t *w, uint32_t n, uint64_t v) {w[n] = (uint32_t)v; w[n + 1] = (uint32_t)(v >> 32); return n + 2;}
static uint32_t agf_put_hits(uint32_t *w, uint32_t n, const struct NafHit *h, uint32_t count) {
    const uint32_t kept = count < NAF_HITS ? count : NAF_HITS;
    w[n++] = count; w[n++] = kept;
    for (uint32_t i = 0; i < kept; ++i) {
        n = agf_put64(w, n, h[i].at);
        const uint32_t more[] = {h[i].kind, h[i].seg, h[i].high, h[i].want, h[i].n, h[i].pos};
        for (uint32_t k = 0; k < 6; ++k) w[n++] = more[k];
        for (uint32_t k = 0; k < NAF_AROUND; ++k) w[n++] = h[i].word[k];
    }
    return n;
}
// Step 0: the registers alone, raw. again: FAR read a second time (low, high).
static uint32_t agf_step_regs(const struct NafRegs *r, const uint32_t again[2], unsigned t, uint32_t w[AGF_ROOM]) {
    const uint32_t v[] = {t, r->bad, r->fsr, r->far_lo, r->far_hi, r->fsynr0, r->fsynr1, r->ttbr_lo, r->ttbr_hi, r->contextidr, r->sid, r->client, again[0], again[1]};
    memcpy(w, v, sizeof v);
    return sizeof v / 4u;
}
// The other steps' words; 0: this step has nothing to say. rc: agf_end_row's.
static uint32_t agf_step(const struct NafRecord *o, uint32_t step, int rc, uint32_t w[AGF_ROOM]) {
    uint32_t n = 0;
    if (step == AGF_S_WHO) {
        const uint32_t v[] = {o->done, o->last, o->waiting, o->job, o->same_table, o->fence, o->context, o->pid};
        for (uint32_t i = 0; i < 8; ++i) w[n++] = v[i];
        n = agf_put64(w, n, o->age_ms); n = agf_put64(w, n, o->table); w[n++] = o->others;
        memcpy(w + n, o->name, sizeof o->name); n += sizeof o->name / 4u;
        for (uint32_t i = 0; i < NAF_HALVES; ++i) {
            const struct NafLook *l = &o->look[i];
            n = agf_put64(w, n, l->at); w[n++] = l->live; w[n++] = l->owner;
            n = agf_put64(w, n, l->handle); n = agf_put64(w, n, l->base); n = agf_put64(w, n, l->bytes);
            w[n++] = l->history; w[n++] = l->last.kind;
            n = agf_put64(w, n, l->last.handle); n = agf_put64(w, n, l->last.iova); n = agf_put64(w, n, l->last.bytes); n = agf_put64(w, n, l->last.ms);
            n = agf_put64(w, n, l->last.page); w[n++] = l->last.need; w[n++] = l->last.done;
        }
    } else if (step == AGF_S_HITS) {
        for (uint32_t i = 0; i < 32; ++i) w[n++] = o->stall_fault[i];
        n = agf_put_hits(w, n, o->zero, o->zeros); n = agf_put_hits(w, n, o->whole, o->wholes);
    } else if (step == AGF_S_PARTS) {
        w[n++] = o->segs; w[n++] = o->words; w[n++] = o->unread; w[n++] = o->segs_lost;
        for (uint32_t i = 0; i < o->segs && i < NAF_SEGS && n + 7u <= AGF_ROOM; ++i) {
            n = agf_put64(w, n, o->seg[i].at);
            w[n++] = o->seg[i].words; w[n++] = o->seg[i].first; w[n++] = o->seg[i].n; w[n++] = o->seg[i].kind; w[n++] = o->seg[i].parent;
        }
    } else if (step >= AGF_S_WORDS && step < AGF_S_BUFFERS) {
        const uint32_t from = (step - AGF_S_WORDS) * (AGF_ROOM - 1u);
        if (from >= o->words) return 0;
        const uint32_t some = o->words - from < AGF_ROOM - 1u ? o->words - from : AGF_ROOM - 1u;
        w[n++] = from; memcpy(w + n, o->cmd + from, 4u * some); n += some;
    } else if (step == AGF_S_BUFFERS) {
        w[n++] = o->buffers; w[n++] = o->buffers_big; w[n++] = o->buffers_late; w[n++] = o->buffers_unread;
        n = agf_put64(w, n, o->searched); w[n++] = o->us; w[n++] = o->gone;
        n = agf_put_hits(w, n, o->zero, o->zeros); n = agf_put_hits(w, n, o->whole, o->wholes);
    } else if (step == AGF_S_END) {
        const uint32_t m = rc ? 0 : naf_missing(o);
        w[n++] = rc || m ? (uint32_t)-885 : 1u; w[n++] = m; w[n++] = (uint32_t)rc;
    }
    return n;
}
static const char *agf_kind(uint32_t k) {return k == NAF_IB ? "job buffer" : k == NAF_NESTED ? "called buffer" : k == NAF_GROUP ? "state group" : "other buffer";}
static void agf_regs_row(const struct NafRegs *r, unsigned t) {
    AGC2_LOG("AMETHYST GPU-GR: [flt] t=%u s: %s at %08x%08x by %s; fsr %08x fsynr0 %08x fsynr1 %08x client %08x sid %u ttbr0 %08x%08x contextidr %08x%s\n", t, r->fsynr0 & 16u ? "WRITE" : "READ", r->far_hi,
             r->far_lo, naf_unit(r->fsynr1, r->client), r->fsr, r->fsynr0, r->fsynr1, r->client, r->sid, r->ttbr_hi, r->ttbr_lo, r->contextidr, r->bad ? " (A REGISTER WAS NOT READ)" : "");
}
static void agf_hit_row(const struct NafRecord *o, const struct NafHit *h, const char *what) {
    char row[80]; unsigned at = 0; row[0] = 0;
    for (uint32_t i = 0; i < h->n && i < NAF_AROUND; ++i) at += (unsigned)snprintf(row + at, sizeof row - at, i == h->pos ? " >%08x" : " %08x", h->word[i]);
    char want[12] = "?";
    if (h->want != ~0u) snprintf(want, sizeof want, "%x", h->want);
    AGC2_LOG("AMETHYST GPU-GR: [flt] %s: %llx in %s %u%s (upper half %08x, the buffer's is %s):%s\n", what, (agc2_u)h->at, agf_kind(h->kind), h->seg,
             h->kind != NAF_BUFFER && h->seg < NAF_SEGS && o->seg[h->seg].parent ? " (nested)" : "", h->high, want, row);
}
static void agf_rows(const struct NafRecord *o) {
    if (o->job)
        AGC2_LOG("AMETHYST GPU-GR: [flt] job: fence %u of %.19s (pid %u), context %u, %llu ms old; finished %u, newest %u, unfinished %u; %s\n", o->fence, o->name[0] ? o->name : "?", o->pid, o->context, (agc2_u)o->age_ms,
                 o->done, o->last, o->waiting, o->same_table ? "the GPU used this process's page table" : "NO UNFINISHED JOB HAS THE GPU'S PAGE TABLE, the oldest is taken");
    else AGC2_LOG("AMETHYST GPU-GR: [flt] job: none unfinished; finished %u, newest %u\n", o->done, o->last);
    for (uint32_t i = 0; i < NAF_HALVES; ++i) {
        const struct NafLook *l = &o->look[i];
        if (i > 1 && !l->live && !l->history) continue;
        if (l->live) AGC2_LOG("AMETHYST GPU-GR: [flt] address + %u * 100000000 = %llx: LIVE buffer %llx + %llx handle %llu, %llx inside\n", i, (agc2_u)l->at, (agc2_u)l->base, (agc2_u)l->bytes, (agc2_u)l->handle, (agc2_u)(l->at - l->base));
        else AGC2_LOG("AMETHYST GPU-GR: [flt] address + %u * 100000000 = %llx: no live buffer%s\n", i, (agc2_u)l->at, l->history ? "" : ", none in the list of the last 4096 events");
        if (l->history) agc2_life_row("[flt] last event there", &l->last, o->vm, l->last.ms);
    }
    for (uint32_t i = 0; i < o->others && i < NAF_OTHERS; ++i)
        AGC2_LOG("AMETHYST GPU-GR: [flt] another process there (+ %u * 100000000): %.19s, %s %llx + %llx handle %llu\n", o->other[i].half, o->other[i].name, o->other[i].e.kind == NAC_MAPPED ? "mapped" : "unmapped",
                 (agc2_u)o->other[i].e.iova, (agc2_u)o->other[i].e.bytes, (agc2_u)o->other[i].e.handle);
    AGC2_LOG("AMETHYST GPU-GR: [flt] searched %u words of the job in %u parts (%u unread, %u lost), %u other buffers %llu KiB (%u too big, %u no time left, %u unreadable), %u us\n", o->words, o->segs, o->unread, o->segs_lost,
             o->buffers, (agc2_u)(o->searched >> 10), o->buffers_big, o->buffers_late, o->buffers_unread, o->us);
    AGC2_LOG("AMETHYST GPU-GR: [flt] this address or its buffer's: with a ZERO upper half %u times, with the right one %u times\n", o->zeros, o->wholes);
    {
        char row[300]; unsigned n = 0;
        for (uint32_t i = 0; i < 32; ++i) n += (unsigned)snprintf(row + n, sizeof row - n, " %x", o->stall_fault[i]);
        AGC2_LOG("AMETHYST GPU-GR: [flt] native_adreno_stall_fault%s\n", row);
    }
    for (uint32_t i = 0; i < o->zeros && i < NAF_HITS; ++i) agf_hit_row(o, &o->zero[i], "ZERO UPPER HALF");
    for (uint32_t i = 0; i < o->wholes && i < NAF_HITS; ++i) agf_hit_row(o, &o->whole[i], "right");
}
// rc: 0 taken, 1 the driver has none, 2 the driver's lock was never free.
static int agf_end_row(const struct NafRecord *o, unsigned t, int rc) {
    const uint32_t m = rc ? 0 : naf_missing(o);
    const int code = rc || m ? -885 : 1;
    AGC2_LOG("AMETHYST GPU-GR: [flt] t=%u s record %s; verdict %d%s%s%s%s%s%s%s\n", t, code == 1 ? "complete" : "INCOMPLETE", code, rc == 1 ? " (the driver gave none)" : "", rc == 2 ? " (the driver's lock was never free)" : "",
             m & 1u ? " (a register)" : "", m & 2u ? " (no unfinished job)" : "", m & 4u ? " (words of the job)" : "", m & 8u ? " (not every other buffer searched)" : "", m & 16u ? " (the job was gone)" : "");
    return code;
}
// The job's words, up to `rows` rows a call; *at: where to go on (part << 8 | row), 0 to begin. False: the end.
static bool agf_word_rows(const struct NafRecord *o, uint32_t *at, uint32_t rows) {
    static uint32_t all;
    if (!*at) all = 0;
    uint32_t s = *at >> 8, k = *at & 255u;
    for (; s < o->segs && s < NAF_SEGS; ++s, k = 0) {
        const struct NafSeg *g = &o->seg[s];
        const uint32_t have = (g->n + 15u) / 16u, show = have < AGF_SEG_ROWS ? have : AGF_SEG_ROWS;
        if (!k) AGC2_LOG("AMETHYST GPU-GR: [flt] part %u: %s of part %u, %llx, %u words%s%s\n", s, agf_kind(g->kind), g->parent, (agc2_u)g->at, g->words, g->n < g->words ? " NOT ALL READ" : "", show < have ? ", the first 1024 shown" : "");
        for (; k < show; ++k) {
            if (!rows) {*at = s << 8 | k; return true;}
            if (all >= AGF_ALL_ROWS) {AGC2_LOG("AMETHYST GPU-GR: [flt] the words end here: %u rows, part %u of %u\n", all, s, o->segs); return false;}
            char row[150]; unsigned n = 0; row[0] = 0;
            for (uint32_t j = 16u * k; j < g->n && j < 16u * k + 16u; ++j) n += (unsigned)snprintf(row + n, sizeof row - n, " %08x", o->cmd[g->first + j]);
            AGC2_LOG("[flt] %u.%03x%s\n", s, 16u * k, row);
            ++all; --rows;
        }
    }
    AGC2_LOG("AMETHYST GPU-GR: [flt] all words shown: %u rows, %u parts\n", all, o->segs);
    return false;
}
#endif
