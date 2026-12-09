// Host test for W0b (PLAN-wifi.md section 24): AmethystWifiFat.h + AmethystWifiFwSurvey.h on FAT images built by mtools
// (make-wifi-fat-image.py: every pinned name and size under image/qca6750, dummy contents, an ELF32 wpss.mdt matching the b-files).
// Cases: FAT16 and FAT32 baselines; the real pins (right sizes, other hashes) against the dummy image; cluster-chain loop, out-of-range,
// truncated and over-long chains; a size above the pin; a looping directory; bad boot sectors; a partition shorter than the volume;
// random byte damage to the metadata (must end, ASan clean, verdict 0 or 1 only); GPT and mdt unit cases.
// Build: cc -fsanitize=address,undefined -I. check-wifi-fat.c -lcrypto; run: ./a.out f16.img f16.manifest f32.img f32.manifest
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystWifiFwSurvey.h"

static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)

typedef struct {uint8_t *data; uint64_t size; uint64_t limit; uint64_t reads;} Disk;
static int rd(void *c, uint64_t off, uint32_t len, void *dst) {
    Disk *d = (Disk *)c;
    ++d->reads;
    if (off > d->limit || len > d->limit - off) return -1;
    memcpy(dst, d->data + off, len);
    return 0;
}
static void h_init(void *c) {EVP_DigestInit_ex((EVP_MD_CTX *)c, EVP_sha256(), NULL);}
static void h_update(void *c, const void *d, size_t n) {EVP_DigestUpdate((EVP_MD_CTX *)c, d, n);}
static void h_final(void *c, uint8_t out[32]) {unsigned n = 32; EVP_DigestFinal_ex((EVP_MD_CTX *)c, out, &n);}
static int quiet;
static void note(void *c, const char *name, const char *what, int rc) {(void)c; if (!quiet) printf("  note: %s: %s (%d)\n", name, what, rc);}

static uint8_t *load(const char *path, uint64_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) {perror(path); exit(2);}
    fseek(f, 0, SEEK_END); *size = (uint64_t)ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*size);
    if (fread(b, 1, *size, f) != *size) exit(2);
    fclose(f);
    return b;
}
static AwfPin man[AWF_MAX_ENTRIES]; static char manNames[AWF_MAX_ENTRIES][32]; static unsigned manCount;
static void load_manifest(const char *path) {
    FILE *f = fopen(path, "r");
    char hex[65]; unsigned size; char name[32];
    manCount = 0;
    while (f && fscanf(f, "%64s %u %31s", hex, &size, name) == 3 && manCount < AWF_MAX_ENTRIES) {
        strcpy(manNames[manCount], name);
        man[manCount].name = manNames[manCount]; man[manCount].size = size;
        for (unsigned i = 0; i < 32; ++i) {unsigned b; sscanf(hex + 2 * i, "%2x", &b); man[manCount].sha256[i] = (uint8_t)b;}
        ++manCount;
    }
    if (f) fclose(f);
}

static EVP_MD_CTX *md;
static AwfEnt table[AWF_MAX_ENTRIES]; static uint8_t buf[AWF_MAX_CLUSTER]; static uint8_t mdtbuf[AWF_MDT_MAX];
static int survey(Disk *d, const AwfPin *pins, unsigned n, AwfReport *r) {
    AwfVol v;
    AwfHash h = {md, h_init, h_update, h_final};
    const int mrc = awf_mount(&v, d, rd, d->limit);
    if (mrc) {memset(r, 0, sizeof *r); r->dir_rc = mrc; return 0;}
    return awf_fw_survey(&v, "image/qca6750", pins, n, &h, table, buf, mdtbuf, note, NULL, r);
}
// FAT entry of cluster cl (first FAT) for corruption
static void set_fat(Disk *d, const AwfVol *v, uint32_t cl, uint32_t value) {
    if (v->type == 16) {d->data[v->fat_off + cl * 2] = (uint8_t)value; d->data[v->fat_off + cl * 2 + 1] = (uint8_t)(value >> 8);}
    else for (unsigned i = 0; i < 4; ++i) d->data[v->fat_off + cl * 4 + i] = (uint8_t)(value >> (8 * i));
}
static uint32_t get_fat(const Disk *d, const AwfVol *v, uint32_t cl) {
    uint32_t n = 0; awf_next(v, cl, &n); (void)d; return n;
}
// offset of the 32-byte directory entry of `name` in the qca6750 directory (first cluster only)
static uint64_t dirent_off(Disk *d, const AwfVol *v, const char *shortname11) {
    uint32_t dir = 0; awf_open_dir(v, "image/qca6750", &dir);
    const uint64_t base = awf_cluster_off(v, dir);
    for (uint32_t cl = dir, guard = 0; guard < 64; ++guard) {
        const uint64_t b = awf_cluster_off(v, cl);
        for (uint32_t at = 0; at < v->cluster; at += 32) if (!memcmp(d->data + b + at, shortname11, 11)) return b + at;
        uint32_t n; if (awf_next(v, cl, &n) || n == 0x0fffffff) break; cl = n;
    }
    (void)base; return 0;
}

static void run_image(const char *img, const char *manifest, int fat32) {
    uint64_t size; uint8_t *orig = load(img, &size), *work = malloc(size);
    load_manifest(manifest);
    printf("== %s (%s, %u pinned)\n", img, fat32 ? "FAT32" : "FAT16", manCount);
    CHECK(manCount == AWF_PIN_COUNT);
    Disk d = {work, size, size, 0};
    AwfReport r; AwfVol v;
#define RESET() memcpy(work, orig, size), d.limit = size
    RESET();
    CHECK(awf_mount(&v, &d, rd, size) == 0 && v.type == (fat32 ? 32u : 16u));
    // 1 baseline
    CHECK(survey(&d, man, manCount, &r) == 1 && r.ok == manCount && r.extras == 1 && r.mdt_rc == 0 && r.mdt.phnum == 13 && r.mdt.hash_index == 1);
    printf("  baseline: ok %u/%u extras %u mdt phnum %u files %u hash seg %u (%u B)\n", r.ok, r.pinned, r.extras, r.mdt.phnum, r.mdt.files, r.mdt.hash_index, r.mdt.hash_size);
    quiet = 1;
    // 2 the real pins: same names and sizes, other contents
    CHECK(survey(&d, awf_pins, AWF_PIN_COUNT, &r) == 0 && r.size_bad == 0 && r.missing == 0 && r.hash_bad == AWF_PIN_COUNT);
    // locate wpss.b06 (largest, multi-cluster)
    AwfEnt e; uint32_t dir = 0;
    CHECK(awf_open_dir(&v, "image/qca6750", &dir) == 0 && awf_lookup(&v, dir, "wpss.b06", &e) == 0 && e.size > v.cluster * 2);
    { AwfHash hh = {md, h_init, h_update, h_final}; AwfHashCb hc = {&hh}; h_init(md);   // awf_read_file's own size guard (the survey compares first)
      CHECK(awf_read_file(&v, &e, e.size - 1, buf, awf_hash_cb, &hc) == AWF_ESIZE); uint8_t t[32]; h_final(md, t); }
    // 3 chain loop: the second cluster points back to the first
    RESET(); { uint32_t c2 = get_fat(&d, &v, e.first); set_fat(&d, &v, c2, e.first); }
    CHECK(survey(&d, man, manCount, &r) == 0 && r.read_bad == 1 && r.ok == manCount - 1);
    // 4 out-of-range cluster
    RESET(); set_fat(&d, &v, e.first, v.clusters + 5);
    CHECK(survey(&d, man, manCount, &r) == 0 && r.read_bad == 1);
    // 5 truncated chain (end after the first cluster)
    RESET(); set_fat(&d, &v, e.first, fat32 ? 0x0fffffff : 0xffff);
    CHECK(survey(&d, man, manCount, &r) == 0 && r.read_bad == 1);
    // 6 free cluster in the chain
    RESET(); set_fat(&d, &v, e.first, 0);
    CHECK(survey(&d, man, manCount, &r) == 0 && r.read_bad == 1);
    // 7 size above the pin: never read
    RESET(); { uint64_t o = dirent_off(&d, &v, "WPSS    B06"); CHECK(o); if (o) {d.data[o + 28] ^= 0; uint32_t s = e.size + 1; memcpy(d.data + o + 28, &s, 4);} }
    d.reads = 0;
    CHECK(survey(&d, man, manCount, &r) == 0 && r.size_bad == 1 && r.read_bad == 0);
    // 8 over-long chain: the last cluster of wpss.b06 continues into a free one instead of ending
    RESET(); { uint32_t c = e.first, n = 0; for (int g = 0; g < 100000 && !awf_next(&v, c, &n) && n != 0x0fffffff; ++g) c = n; set_fat(&d, &v, c, 2 + v.clusters - 1); }
    CHECK(survey(&d, man, manCount, &r) == 0 && r.read_bad == 1);
    // 9 looping directory chain (qca6750's first cluster points to itself): bounded
    RESET(); set_fat(&d, &v, dir, dir);
    { const uint64_t b = awf_cluster_off(&v, dir); for (uint32_t at = 0; at < v.cluster; at += 32) if (!work[b + at]) work[b + at] = 0xe5; }   // no end marker: follow the chain
    CHECK(survey(&d, man, manCount, &r) == 0 && (r.dir_rc == AWF_EDIR || r.dir_rc == AWF_ECHAIN));
    // 10 boot sector damage
    RESET(); work[510] = 0; CHECK(survey(&d, man, manCount, &r) == 0 && r.dir_rc == AWF_EBPB);
    RESET(); work[11] = 0; work[12] = 0; CHECK(survey(&d, man, manCount, &r) == 0 && r.dir_rc == AWF_EBPB);
    RESET(); work[13] = 3; CHECK(survey(&d, man, manCount, &r) == 0 && r.dir_rc == AWF_EBPB);
    // 11 partition shorter than the volume
    RESET(); d.limit = size / 2; CHECK(survey(&d, man, manCount, &r) == 0 && r.dir_rc == AWF_ERANGE);
    // 12 directory missing
    RESET(); { uint64_t o = dirent_off(&d, &v, "WPSS    MDT"); (void)o; }
    { AwfVol v2; awf_mount(&v2, &d, rd, size); uint32_t root = 0; AwfEnt im; awf_lookup(&v2, 0, "image", &im); (void)root;
      // rename "image" -> "imagx" in the root directory (short name entry; LFN-less)
      uint64_t base = fat32 ? awf_cluster_off(&v2, v2.root_cluster) : v2.root_off;
      for (uint32_t at = 0; at < 4096; at += 32) if (!memcmp(work + base + at, "IMAGE      ", 11)) {work[base + at + 4] = 'X'; break;} }
    CHECK(survey(&d, man, manCount, &r) == 0 && r.dir_rc == AWF_ENOENT);
    // 13 random metadata damage: must end, ASan clean
    srand(fat32 ? 32 : 16);
    unsigned ones = 0;
    for (int it = 0; it < 150; ++it) {
        RESET();
        const uint64_t meta = v.data_off + (uint64_t)v.cluster * 16;
        for (int k = 0; k < 1 + rand() % 24; ++k) work[(uint64_t)rand() % (meta < size ? meta : size)] = (uint8_t)rand();
        const int vr = survey(&d, man, manCount, &r);
        CHECK(vr == 0 || vr == 1);
        ones += vr == 1;
    }
    printf("  fuzz: 150 damaged volumes ended (%u still verified: damage outside the walked metadata)\n", ones);
    quiet = 0;
    free(orig); free(work);
}

typedef struct {int64_t s[100];} Segs;
static int64_t seg(void *c, unsigned i) {return i < 100 ? ((Segs *)c)->s[i] : -1;}
static void unit_mdt(void) {
    uint8_t m[52 + 4 * 32]; memset(m, 0, sizeof m);
    memcpy(m, "\177ELF", 4); m[4] = 1; m[5] = 1;
    m[28] = 52; m[42] = 32; m[44] = 4;
    const uint32_t fs[4] = {180, 100, 5000, 0}, fl[4] = {0, 2u << 24, 7, 7};
    for (int i = 0; i < 4; ++i) {uint8_t *p = m + 52 + 32 * i; p[0] = i ? 1 : 0; memcpy(p + 16, &fs[i], 4); memcpy(p + 24, &fl[i], 4);}
    Segs s; for (int i = 0; i < 100; ++i) s.s[i] = -1;
    s.s[0] = 180; s.s[1] = 100; s.s[2] = 5000;
    AwfMdt r;
    CHECK(awf_mdt_check(m, sizeof m, seg, &s, &r) == 0 && r.hash_index == 1 && r.files == 3 && r.loads == 3);
    s.s[3] = 10; CHECK(awf_mdt_check(m, sizeof m, seg, &s, &r) == AWF_EMDT && r.bad_index == 3); s.s[3] = -1;   // b-file for an empty segment
    s.s[2] = 4999; CHECK(awf_mdt_check(m, sizeof m, seg, &s, &r) == AWF_EMDT && r.bad_index == 2); s.s[2] = 5000;
    s.s[2] = -1; CHECK(awf_mdt_check(m, sizeof m, seg, &s, &r) == AWF_EMDT && r.bad_index == 2); s.s[2] = 5000;
    s.s[7] = 1; CHECK(awf_mdt_check(m, sizeof m, seg, &s, &r) == AWF_EMDT && r.bad_index == 7); s.s[7] = -1;     // b-file beyond phnum
    m[44] = 200; CHECK(awf_mdt_check(m, sizeof m, seg, &s, &r) == AWF_EMDT); m[44] = 4;
    m[44] = 5; CHECK(awf_mdt_check(m, sizeof m, seg, &s, &r) == AWF_EMDT); m[44] = 4;                              // headers past the buffer
    m[1] = 'X'; CHECK(awf_mdt_check(m, sizeof m, seg, &s, &r) == AWF_EMDT); m[1] = 'E';
    { uint32_t f = 7; memcpy(m + 52 + 32 + 24, &f, 4); CHECK(awf_mdt_check(m, sizeof m, seg, &s, &r) == AWF_EMDT); }  // no hash segment
}
static void unit_gpt(void) {
    static uint8_t disk[4096 * 8];
    memset(disk, 0, sizeof disk);
    uint8_t *h = disk + 4096;
    memcpy(h, "EFI PART", 8);
    const uint64_t ent = 2; const uint32_t cnt = 8, esz = 128;
    memcpy(h + 72, &ent, 8); memcpy(h + 80, &cnt, 4); memcpy(h + 84, &esz, 4);
    uint8_t *e5 = disk + 2 * 4096 + 5 * 128;
    e5[0] = 1; const uint64_t first = 6, last = 2000; memcpy(e5 + 32, &first, 8); memcpy(e5 + 40, &last, 8);
    const char *nm = "modem_a"; for (int i = 0; nm[i]; ++i) e5[56 + 2 * i] = (uint8_t)nm[i];
    Disk d = {disk, sizeof disk, sizeof disk, 0};
    AwfGptPart p;
    CHECK(awf_gpt_entry(&d, rd, 4096, 5, &p) == 0 && p.first == 6 && p.last == 2000 && !strcmp(p.name, "modem_a"));
    CHECK(awf_gpt_entry(&d, rd, 4096, 4, &p) == AWF_ENOENT);
    CHECK(awf_gpt_entry(&d, rd, 4096, 9, &p) == AWF_EGPT);
    { const uint32_t big = 5000; memcpy(h + 80, &big, 4); CHECK(awf_gpt_entry(&d, rd, 4096, 5, &p) == AWF_EGPT); memcpy(h + 80, &cnt, 4); }
    { const uint64_t far = 1000; memcpy(h + 72, &far, 8); CHECK(awf_gpt_entry(&d, rd, 4096, 5, &p) == AWF_EIO); memcpy(h + 72, &ent, 8); }
    h[0] = 'X'; CHECK(awf_gpt_entry(&d, rd, 4096, 5, &p) == AWF_EGPT);
}
int main(int argc, char **argv) {
    if (argc != 5) {fprintf(stderr, "usage: %s f16.img f16.manifest f32.img f32.manifest\n", argv[0]); return 2;}
    md = EVP_MD_CTX_new();
    unit_mdt();
    unit_gpt();
    run_image(argv[1], argv[2], 0);
    run_image(argv[3], argv[4], 1);
    EVP_MD_CTX_free(md);
    printf("%s check-wifi-fat (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails != 0;
}
