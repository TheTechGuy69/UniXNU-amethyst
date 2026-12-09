// SPDX-License-Identifier: BSD-2-Clause-Patent
// Wi-Fi W0b (PLAN-wifi.md section 24): the firmware survey shared by the kernel (AmethystWifiW0.cpp) and the host test (check-wifi-fat.c).
// One directory walk of image/qca6750 into a caller-supplied entry table; then, for every pin: present, size equal (a larger file is
// never read), SHA-256 of the streamed contents equal; then the wpss.mdt program headers against the wpss.bNN entries. Read-only.
#ifndef AMETHYST_WIFI_FW_SURVEY_H
#define AMETHYST_WIFI_FW_SURVEY_H
#include "AmethystWifiFat.h"
#include "AmethystWifiFwPins.h"

#define AWF_MAX_ENTRIES 128u
#define AWF_MDT_MAX 8192u

typedef struct {
    void *ctx;
    void (*init)(void *ctx);
    void (*update)(void *ctx, const void *data, size_t len);
    void (*final)(void *ctx, uint8_t out[32]);
} AwfHash;
typedef void (*awf_note_fn)(void *ctx, const char *name, const char *what, int rc);
typedef struct {
    int dir_rc, mdt_rc;
    unsigned entries, pinned, ok, missing, size_bad, hash_bad, read_bad, extras;
    AwfMdt mdt;
} AwfReport;

typedef struct {AwfEnt *table; unsigned count, cap; int overflow;} AwfCollect;
static inline int awf_collect_cb(void *c, const AwfEnt *e) {
    AwfCollect *k = (AwfCollect *)c;
    if (k->count >= k->cap) {k->overflow = 1; return 1;}
    k->table[k->count++] = *e;
    return 0;
}
static inline const AwfEnt *awf_entry(const AwfEnt *t, unsigned n, const char *name) {
    for (unsigned i = 0; i < n; ++i) if (!(t[i].attr & 0x10) && awf_ieq(t[i].name, name)) return &t[i];
    return 0;
}
typedef struct {AwfHash *h;} AwfHashCb;
static inline int awf_hash_cb(void *c, const uint8_t *d, uint32_t len) {AwfHash *h = ((AwfHashCb *)c)->h; h->update(h->ctx, d, len); return 0;}
typedef struct {uint8_t *buf; uint32_t at, cap;} AwfCopy;
static inline int awf_copy_cb(void *c, const uint8_t *d, uint32_t len) {
    AwfCopy *k = (AwfCopy *)c;
    if (len > k->cap - k->at) return 1;
    memcpy(k->buf + k->at, d, len); k->at += len; return 0;
}
typedef struct {const AwfEnt *t; unsigned n;} AwfSizes;
static inline int64_t awf_seg_size(void *c, unsigned index) {
    const AwfSizes *s = (const AwfSizes *)c;
    char name[16] = "wpss.b";
    name[6] = (char)('0' + index / 10); name[7] = (char)('0' + index % 10); name[8] = 0;
    const AwfEnt *e = awf_entry(s->t, s->n, name);
    return e ? (int64_t)e->size : -1;
}

// 1 = every pin present with its size and hash and the mdt consistent; 0 otherwise (details in *r and through note()).
// table: AWF_MAX_ENTRIES entries; buf: v->cluster bytes; mdt: AWF_MDT_MAX bytes.
static inline int awf_fw_survey(const AwfVol *v, const char *dir, const AwfPin *pins, unsigned npins, AwfHash *h, AwfEnt *table,
                                uint8_t *buf, uint8_t *mdt, awf_note_fn note, void *nctx, AwfReport *r) {
    memset(r, 0, sizeof *r);
    r->pinned = npins; r->mdt_rc = AWF_EMDT;
    uint32_t cl = 0;
    r->dir_rc = awf_open_dir(v, dir, &cl);
    if (r->dir_rc) {note(nctx, dir, "directory", r->dir_rc); return 0;}
    AwfCollect k = {table, 0, AWF_MAX_ENTRIES, 0};
    const int wrc = awf_dir_walk(v, cl, awf_collect_cb, &k);
    if (k.overflow) {r->dir_rc = AWF_EDIR; note(nctx, dir, "more than 128 entries", AWF_EDIR); return 0;}
    if (wrc) {r->dir_rc = wrc; note(nctx, dir, "directory walk", wrc); return 0;}
    r->entries = k.count;
    for (unsigned i = 0; i < k.count; ++i) {
        if (table[i].attr & 0x10) continue;
        int pinned = 0;
        for (unsigned p = 0; p < npins && !pinned; ++p) pinned = awf_ieq(table[i].name, pins[p].name);
        if (!pinned) {++r->extras; note(nctx, table[i].name, "not pinned (extra)", 0);}
    }
    for (unsigned p = 0; p < npins; ++p) {
        const AwfEnt *e = awf_entry(table, k.count, pins[p].name);
        if (!e) {++r->missing; note(nctx, pins[p].name, "missing", AWF_ENOENT); continue;}
        if (e->size != pins[p].size) {++r->size_bad; note(nctx, pins[p].name, "size differs", (int)e->size); continue;}
        AwfHashCb hc = {h};
        uint8_t got[32];
        h->init(h->ctx);
        const int rc = awf_read_file(v, e, pins[p].size, buf, awf_hash_cb, &hc);
        h->final(h->ctx, got);
        if (rc) {++r->read_bad; note(nctx, pins[p].name, "read", rc); continue;}
        if (memcmp(got, pins[p].sha256, 32)) {++r->hash_bad; note(nctx, pins[p].name, "sha256 differs", 0); continue;}
        ++r->ok;
    }
    const AwfEnt *m = awf_entry(table, k.count, "wpss.mdt");
    if (m && m->size <= AWF_MDT_MAX) {
        AwfCopy c = {mdt, 0, AWF_MDT_MAX};
        r->mdt_rc = awf_read_file(v, m, AWF_MDT_MAX, buf, awf_copy_cb, &c);
        if (!r->mdt_rc) {
            AwfSizes s = {table, k.count};
            r->mdt_rc = awf_mdt_check(mdt, c.at, awf_seg_size, &s, &r->mdt);
        }
    }
    if (r->mdt_rc) note(nctx, "wpss.mdt", "program headers vs wpss.bNN", r->mdt_rc);
    return r->ok == npins && !r->mdt_rc;
}
#endif
