// SPDX-License-Identifier: BSD-2-Clause-Patent
// Wi-Fi W0b (PLAN-wifi.md section 24): a read-only, bounded FAT12/16/32 reader (8.3 + long names, ASCII), a GPT entry lookup and the
// qcom .mdt program-header check, over a byte-range read callback. Shared by AmethystWifiW0.cpp (UFS LUN reads) and check-wifi-fat.c
// (a FAT image in memory). Nothing here writes: the callback is a read, every walk has a fixed bound, every offset is range-checked, and a
// malformed volume returns an error code (never loops, never reads past the partition).
#ifndef AMETHYST_WIFI_FAT_H
#define AMETHYST_WIFI_FAT_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define AWF_MAX_DIR_CLUSTERS 64u     // a directory spans at most 64 clusters
#define AWF_MAX_DIR_ENTRIES 16384u   // and at most 16384 32-byte entries
#define AWF_MAX_CLUSTER 65536u       // bytes per cluster
#define AWF_NAME 64u

// 0 ok, else a negative code (see awf_text)
enum {
    AWF_OK = 0, AWF_EIO = -1, AWF_EBPB = -2, AWF_ERANGE = -3, AWF_ECHAIN = -4, AWF_ENOENT = -5, AWF_ENOTDIR = -6, AWF_ESIZE = -7,
    AWF_EDIR = -8, AWF_EGPT = -9, AWF_EMDT = -10, AWF_ECB = -11,
};
static inline const char *awf_text(int rc) {
    switch (rc) {
    case AWF_OK: return "ok"; case AWF_EIO: return "read error"; case AWF_EBPB: return "bad boot sector"; case AWF_ERANGE: return "out of range";
    case AWF_ECHAIN: return "bad cluster chain"; case AWF_ENOENT: return "not found"; case AWF_ENOTDIR: return "not a directory";
    case AWF_ESIZE: return "size mismatch"; case AWF_EDIR: return "bad directory"; case AWF_EGPT: return "bad GPT"; case AWF_EMDT: return "bad mdt";
    case AWF_ECB: return "stopped by callback"; default: return "?";
    }
}

typedef int (*awf_read_fn)(void *ctx, uint64_t offset, uint32_t len, void *dst);   // 0 ok
static inline uint16_t awf_le16(const uint8_t *p) {return (uint16_t)(p[0] | p[1] << 8);}
static inline uint32_t awf_le32(const uint8_t *p) {return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;}
static inline uint64_t awf_le64(const uint8_t *p) {return awf_le32(p) | (uint64_t)awf_le32(p + 4) << 32;}

// ---- GPT: entry `index` (0-based) of a disk with 4096-byte blocks; first/last LBA and the ASCII name
typedef struct {uint64_t first, last; char name[37];} AwfGptPart;
static inline int awf_gpt_entry(void *c, awf_read_fn rd, uint32_t block, uint32_t index, AwfGptPart *out) {
    uint8_t h[92], e[128];
    if (rd(c, block, sizeof h, h)) return AWF_EIO;
    if (memcmp(h, "EFI PART", 8)) return AWF_EGPT;
    const uint64_t entries = awf_le64(h + 72);
    const uint32_t count = awf_le32(h + 80), size = awf_le32(h + 84);
    if (size < 128 || size > 1024 || (size & 7) || count > 1024 || index >= count || entries < 2 || entries > (1ull << 32)) return AWF_EGPT;
    if (rd(c, entries * block + (uint64_t)index * size, sizeof e, e)) return AWF_EIO;
    static const uint8_t zero[16] = {0};
    if (!memcmp(e, zero, 16)) return AWF_ENOENT;
    out->first = awf_le64(e + 32); out->last = awf_le64(e + 40);
    if (out->last < out->first) return AWF_EGPT;
    for (unsigned i = 0; i < 36; ++i) {const uint16_t ch = awf_le16(e + 56 + 2 * i); out->name[i] = ch && ch < 0x7f ? (char)ch : (ch ? '?' : 0); if (!ch) break;}
    out->name[36] = 0;
    return AWF_OK;
}

// ---- FAT volume
typedef struct {
    void *ctx; awf_read_fn rd; uint64_t bytes;        // the partition: offset 0 .. bytes
    uint32_t bps, cluster, type, clusters, root_cluster, root_entries;
    uint64_t fat_off, fat_bytes, root_off, data_off;
} AwfVol;
typedef struct {char name[AWF_NAME]; uint32_t first, size; uint8_t attr;} AwfEnt;

static inline int awf_mount(AwfVol *v, void *c, awf_read_fn rd, uint64_t bytes) {
    uint8_t b[512];
    memset(v, 0, sizeof *v); v->ctx = c; v->rd = rd; v->bytes = bytes;
    if (bytes < 4096 || rd(c, 0, sizeof b, b)) return AWF_EIO;
    if (b[510] != 0x55 || b[511] != 0xaa) return AWF_EBPB;
    const uint32_t bps = awf_le16(b + 11), spc = b[13], reserved = awf_le16(b + 14), nfats = b[16], rootEnt = awf_le16(b + 17);
    uint32_t total = awf_le16(b + 19), fatSec = awf_le16(b + 22);
    if (!total) total = awf_le32(b + 32);
    if (!fatSec) fatSec = awf_le32(b + 36);
    if (bps < 512 || bps > 4096 || (bps & (bps - 1)) || !spc || (spc & (spc - 1)) || bps * spc > AWF_MAX_CLUSTER || !reserved || !nfats ||
        nfats > 2 || !fatSec || !total) return AWF_EBPB;
    if ((uint64_t)total * bps > bytes) return AWF_ERANGE;
    const uint32_t rootSec = (rootEnt * 32 + bps - 1) / bps;
    const uint64_t meta = (uint64_t)reserved + (uint64_t)nfats * fatSec + rootSec;
    if (meta >= total) return AWF_EBPB;
    v->bps = bps; v->cluster = bps * spc;
    v->clusters = (uint32_t)((total - meta) / spc);
    v->type = v->clusters < 4085 ? 12 : v->clusters < 65525 ? 16 : 32;
    v->fat_off = (uint64_t)reserved * bps; v->fat_bytes = (uint64_t)fatSec * bps;
    v->root_off = v->fat_off + (uint64_t)nfats * v->fat_bytes; v->root_entries = rootEnt;
    v->data_off = v->root_off + (uint64_t)rootSec * bps;
    const uint64_t need = v->type == 12 ? ((uint64_t)v->clusters + 2) * 3 / 2 + 1 : ((uint64_t)v->clusters + 2) * (v->type / 8);
    if (need > v->fat_bytes) return AWF_EBPB;
    if (v->type == 32) {
        if (rootEnt) return AWF_EBPB;
        v->root_cluster = awf_le32(b + 44);
        if (v->root_cluster < 2 || v->root_cluster - 2 >= v->clusters) return AWF_EBPB;
    } else if (!rootEnt) return AWF_EBPB;
    return AWF_OK;
}
// 0 and *next (0x0fffffff = end of chain), or a negative code (free, bad or reserved cluster = chain error)
static inline int awf_next(const AwfVol *v, uint32_t cl, uint32_t *next) {
    if (cl < 2 || cl - 2 >= v->clusters) return AWF_ECHAIN;
    uint8_t b[4] = {0};
    uint32_t n;
    if (v->type == 12) {
        const uint64_t at = (uint64_t)cl * 3 / 2;
        if (v->rd(v->ctx, v->fat_off + at, 2, b)) return AWF_EIO;
        n = awf_le16(b); n = (cl & 1) ? n >> 4 : n & 0xfff;
        if (n >= 0xff8) n = 0x0fffffff;
    } else if (v->type == 16) {
        if (v->rd(v->ctx, v->fat_off + (uint64_t)cl * 2, 2, b)) return AWF_EIO;
        n = awf_le16(b);
        if (n >= 0xfff8) n = 0x0fffffff;
    } else {
        if (v->rd(v->ctx, v->fat_off + (uint64_t)cl * 4, 4, b)) return AWF_EIO;
        n = awf_le32(b) & 0x0fffffff;
        if (n >= 0x0ffffff8) n = 0x0fffffff;
    }
    if (n != 0x0fffffff && (n < 2 || n - 2 >= v->clusters)) return AWF_ECHAIN;
    *next = n;
    return AWF_OK;
}
static inline uint64_t awf_cluster_off(const AwfVol *v, uint32_t cl) {return v->data_off + (uint64_t)(cl - 2) * v->cluster;}

// Calls cb(ctx, entry) for every file/directory entry (no volume labels, no "." / ".."); cb returns nonzero to stop (AWF_ECB).
// dir_cluster 0 = the root (fixed region on FAT12/16).
typedef int (*awf_ent_fn)(void *ctx, const AwfEnt *e);
static inline int awf_dir_walk(const AwfVol *v, uint32_t dir_cluster, awf_ent_fn cb, void *cbctx) {
    if (!dir_cluster && v->type == 32) dir_cluster = v->root_cluster;
    uint32_t cl = dir_cluster, clustersSeen = 0, seen = 0;
    uint16_t lfn[AWF_NAME + 13]; unsigned lfnOrd = 0; uint8_t lfnSum = 0; int lfnOk = 0;
    for (;;) {
        uint64_t base; uint32_t bytes;
        if (!cl) {base = v->root_off; bytes = v->root_entries * 32u;}
        else {
            if (++clustersSeen > AWF_MAX_DIR_CLUSTERS) return AWF_EDIR;
            if (cl < 2 || cl - 2 >= v->clusters) return AWF_ECHAIN;
            base = awf_cluster_off(v, cl); bytes = v->cluster;
        }
        if (base + bytes > v->bytes) return AWF_ERANGE;
        for (uint32_t at = 0; at < bytes; at += 32) {
            uint8_t d[32];
            if (++seen > AWF_MAX_DIR_ENTRIES) return AWF_EDIR;
            if (v->rd(v->ctx, base + at, 32, d)) return AWF_EIO;
            if (d[0] == 0) return AWF_OK;
            if (d[0] == 0xe5) {lfnOk = 0; continue;}
            if (d[11] == 0x0f) {   // long-name slot: ordinal (bit 6 = last), 13 UCS-2 characters
                const unsigned ord = d[0] & 0x3f;
                if (d[0] & 0x40) {lfnOrd = ord; lfnSum = d[13]; lfnOk = ord >= 1 && ord <= 5; for (unsigned i = 0; i < sizeof lfn / 2; ++i) lfn[i] = 0;}
                else if (!lfnOk || ord + 1 != lfnOrd || d[13] != lfnSum) {lfnOk = 0; continue;}
                else lfnOrd = ord;
                if (lfnOk && ord >= 1) {
                    static const uint8_t pos[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
                    for (unsigned i = 0; i < 13; ++i) lfn[(ord - 1) * 13 + i] = awf_le16(d + pos[i]);
                }
                continue;
            }
            if (d[11] & 0x08) {lfnOk = 0; continue;}   // volume label
            AwfEnt e; memset(&e, 0, sizeof e);
            uint8_t sum = 0;
            for (unsigned i = 0; i < 11; ++i) sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + d[i]);
            if (lfnOk && lfnOrd == 1 && sum == lfnSum) {
                unsigned n = 0;
                for (unsigned i = 0; i < AWF_NAME - 1 && lfn[i] && lfn[i] != 0xffff; ++i) e.name[n++] = lfn[i] < 0x7f ? (char)lfn[i] : '?';
                e.name[n] = 0;
            } else {   // 8.3, lower-cased (the volume is mounted shortname=lower on Android)
                unsigned n = 0;
                for (unsigned i = 0; i < 8 && d[i] != ' '; ++i) e.name[n++] = (char)(d[i] >= 'A' && d[i] <= 'Z' ? d[i] + 32 : d[i]);
                if (d[8] != ' ') {e.name[n++] = '.'; for (unsigned i = 8; i < 11 && d[i] != ' '; ++i) e.name[n++] = (char)(d[i] >= 'A' && d[i] <= 'Z' ? d[i] + 32 : d[i]);}
                e.name[n] = 0;
                if (e.name[0] == 0x05) e.name[0] = (char)0xe5;
            }
            lfnOk = 0;
            if (!strcmp(e.name, ".") || !strcmp(e.name, "..")) continue;
            e.attr = d[11];
            e.first = awf_le16(d + 26) | (v->type == 32 ? (uint32_t)awf_le16(d + 20) << 16 : 0);
            e.size = awf_le32(d + 28);
            if (cb(cbctx, &e)) return AWF_ECB;
        }
        if (!cl) return AWF_OK;
        uint32_t next;
        const int rc = awf_next(v, cl, &next);
        if (rc) return rc;
        if (next == 0x0fffffff) return AWF_OK;
        cl = next;
    }
}
static inline int awf_ieq(const char *a, const char *b) {
    for (;; ++a, ++b) {
        const char x = (char)(*a >= 'A' && *a <= 'Z' ? *a + 32 : *a), y = (char)(*b >= 'A' && *b <= 'Z' ? *b + 32 : *b);
        if (x != y) return 0;
        if (!x) return 1;
    }
}
typedef struct {const char *want; AwfEnt found; int hit;} AwfFind;
static inline int awf_find_cb(void *c, const AwfEnt *e) {AwfFind *f = (AwfFind *)c; if (awf_ieq(e->name, f->want)) {f->found = *e; f->hit = 1; return 1;} return 0;}
static inline int awf_lookup(const AwfVol *v, uint32_t dir, const char *name, AwfEnt *out) {
    AwfFind f; memset(&f, 0, sizeof f); f.want = name;
    const int rc = awf_dir_walk(v, dir, awf_find_cb, &f);
    if (f.hit) {*out = f.found; return AWF_OK;}
    return rc == AWF_OK ? AWF_ENOENT : rc;
}
// Path of directories ("image/qca6750"), depth at most 4: the directory's first cluster.
static inline int awf_open_dir(const AwfVol *v, const char *path, uint32_t *dir) {
    uint32_t cur = 0; unsigned depth = 0;
    while (*path) {
        char part[AWF_NAME]; unsigned n = 0;
        while (*path && *path != '/' && n < AWF_NAME - 1) part[n++] = *path++;
        part[n] = 0;
        if (*path && *path != '/') return AWF_ENOENT;
        if (*path == '/') ++path;
        if (!n) continue;
        if (++depth > 4) return AWF_ENOENT;
        AwfEnt e;
        const int rc = awf_lookup(v, cur, part, &e);
        if (rc) return rc;
        if (!(e.attr & 0x10)) return AWF_ENOTDIR;
        if (e.first < 2 || e.first - 2 >= v->clusters) return AWF_ECHAIN;
        cur = e.first;
    }
    *dir = cur;
    return AWF_OK;
}
// Streams a file's bytes cluster by cluster into cb (at most `max` bytes: a larger file is AWF_ESIZE, nothing read). The chain must hold
// exactly ceil(size / cluster) clusters and then end: a short, long, looping or out-of-range chain is AWF_ECHAIN. buf >= v->cluster.
typedef int (*awf_data_fn)(void *ctx, const uint8_t *data, uint32_t len);
static inline int awf_read_file(const AwfVol *v, const AwfEnt *e, uint32_t max, uint8_t *buf, awf_data_fn cb, void *cbctx) {
    if (e->attr & 0x10) return AWF_ENOTDIR;
    if (e->size > max) return AWF_ESIZE;
    if (!e->size) return e->first ? AWF_ECHAIN : AWF_OK;
    const uint32_t want = (uint32_t)(((uint64_t)e->size + v->cluster - 1) / v->cluster);
    uint32_t cl = e->first, left = e->size;
    for (uint32_t i = 0; i < want; ++i) {
        if (cl < 2 || cl - 2 >= v->clusters) return AWF_ECHAIN;
        const uint64_t off = awf_cluster_off(v, cl);
        const uint32_t len = left < v->cluster ? left : v->cluster;
        if (off + len > v->bytes) return AWF_ERANGE;
        if (v->rd(v->ctx, off, len, buf)) return AWF_EIO;
        if (cb(cbctx, buf, len)) return AWF_ECB;
        left -= len;
        uint32_t next;
        const int rc = awf_next(v, cl, &next);
        if (rc) return rc;
        if ((next == 0x0fffffff) != (i + 1 == want)) return AWF_ECHAIN;
        cl = next;
    }
    return AWF_OK;
}

// ---- qcom .mdt: ELF32/64 header + program headers. For each segment i: file b<i> must exist with size p_filesz when p_filesz > 0
// (and must not exist when 0). size_of(i) returns the size of "<base>.b%02d" or -1 when absent. Reports the hash segment.
typedef int64_t (*awf_size_fn)(void *ctx, unsigned index);
typedef struct {unsigned phnum, loads, hash_index, files, mismatch_first; uint32_t hash_size; int bad_index;} AwfMdt;
static inline int awf_mdt_check(const uint8_t *m, uint32_t len, awf_size_fn size_of, void *ctx, AwfMdt *out) {
    memset(out, 0, sizeof *out); out->bad_index = -1; out->hash_index = ~0u;
    if (len < 52 || memcmp(m, "\177ELF", 4) || m[5] != 1) return AWF_EMDT;
    const int is64 = m[4] == 2;
    if (!is64 && m[4] != 1) return AWF_EMDT;
    if (is64 && len < 64) return AWF_EMDT;
    const uint64_t phoff = is64 ? awf_le64(m + 32) : awf_le32(m + 28);
    const unsigned phentsize = awf_le16(m + (is64 ? 54 : 42)), phnum = awf_le16(m + (is64 ? 56 : 44));
    if (phentsize != (is64 ? 56u : 32u) || !phnum || phnum > 100 || phoff > len || (uint64_t)phnum * phentsize > len - phoff) return AWF_EMDT;
    out->phnum = phnum;
    for (unsigned i = 0; i < phnum; ++i) {
        const uint8_t *p = m + phoff + (uint64_t)i * phentsize;
        const uint32_t type = awf_le32(p), flags = awf_le32(p + (is64 ? 4 : 24));
        const uint64_t filesz = is64 ? awf_le64(p + 32) : awf_le32(p + 16);
        if (type == 1) ++out->loads;
        if (((flags >> 24) & 7) == 2) {out->hash_index = i; out->hash_size = (uint32_t)filesz;}
        const int64_t have = size_of(ctx, i);
        if (have >= 0) ++out->files;
        const int ok = filesz ? have == (int64_t)filesz : have < 0;
        if (!ok && out->bad_index < 0) out->bad_index = (int)i;
    }
    for (unsigned i = phnum; i < 100; ++i) if (size_of(ctx, i) >= 0 && out->bad_index < 0) out->bad_index = (int)i;   // a b-file with no header
    return out->bad_index < 0 && out->hash_index != ~0u ? AWF_OK : AWF_EMDT;
}
#endif
