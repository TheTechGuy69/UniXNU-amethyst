// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of G5d (AmethystGpuG5d.h, AmethystGpuG5dScreen.h): the table equals what upstream's gpb_hw_init writes; the guard passes exactly that
// sequence and refuses every alteration; a failure at any access stops with exactly the stores before it; the verdicts; the screen drawing stays inside
// its band. With an argument, the band is also written there as a PGM picture.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG5d.h"
#include "AmethystGpuG5dScreen.h"
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "check-gpu-g5d.c:%d: %s\n", __LINE__, #x); exit(1);}} while (0)

struct Dev {
    struct ag5e_guard g;
    unsigned accesses, stores, fail_at, gate_at, gate_why;   // fail_at / gate_at: 1-based access number
    unsigned drop;                                           // number of checked registers that read back 0
    uint32_t xoclk0;
    uint32_t reg[2][0x20000];
};
static unsigned dev_gate(void *c) {struct Dev *d = c; return ++d->accesses == d->gate_at ? d->gate_why : AG5E_OK;}
static int dev_read(void *c, unsigned w, uint32_t off, uint32_t *out) {
    struct Dev *d = c;
    if (d->accesses == d->fail_at || !ag5e_read_allowed(&d->g, w, off)) return 1;
    *out = w == GPB_WIN_GMU && off == AG5E_XOCLK0 ? d->xoclk0 : d->reg[w - GPB_WIN_GPU][off / 4];
    for (unsigned i = 0; i < d->drop; ++i) if (w == gpb_hw_check[i][0] && off == gpb_hw_check[i][1]) *out = 0;
    return 0;
}
static int dev_write(void *c, unsigned w, uint32_t off, uint32_t v) {
    struct Dev *d = c;
    if (d->accesses == d->fail_at || !ag5e_write_allowed(&d->g, w, off, v)) return 1;
    CHECK(off / 4 < 0x20000);
    d->reg[w - GPB_WIN_GPU][off / 4] = v;
    ++d->stores;
    return 0;
}
static struct Dev dev;
static struct ag5e_result run_dev(void) {
    struct ag5e_result r = {0};
    const struct ag5e_io io = {&dev, dev_gate, dev_read, dev_write};
    dev.g.enabled = 1;
    ag5e_run(&io, &dev.g, &r);
    return r;
}
static void fresh(void) {memset(&dev, 0, sizeof dev);}
// upstream's own sequence, recorded without any guard
static unsigned rec_n;
static uint32_t rec[256][3];
static int rec_read(void *c, unsigned w, uint32_t off, uint32_t *out) {(void)c; (void)w; (void)off; *out = 0; return 0;}
static int rec_write(void *c, unsigned w, uint32_t off, uint32_t v) {(void)c; CHECK(rec_n < 256); rec[rec_n][0] = w; rec[rec_n][1] = off; rec[rec_n][2] = v; ++rec_n; return 0;}

int main(int argc, char **argv) {
    const struct gpb_gx_io io = {0, rec_read, rec_write, 0, 0};
    struct gpb_hw h;
    gpb_hw_init(&io, &h);
    CHECK(h.step == 9 && rec_n == AG5E_WRITES && h.writes == AG5E_WRITES);
    CHECK(!memcmp(rec, ag5e_table, sizeof ag5e_table));
    unsigned dynamic_at = 0;
    for (unsigned i = 0; i < AG5E_WRITES; ++i) if (ag5e_table[i][0] == GPB_WIN_GMU && ag5e_table[i][1] == AG5E_XOCLK0) dynamic_at = i + 1;
    CHECK(dynamic_at);
    // a clean run, with arbitrary upper bytes in the read-modify-write register
    fresh(); dev.xoclk0 = 0xa1b2c3d4u;
    struct ag5e_result r = run_dev();
    CHECK(ag5e_verdict(&dev.g, &r) == 1 && dev.stores == AG5E_WRITES && dev.g.reads == AG5E_READS && !r.hw.mismatches && dev.reg[1][AG5E_XOCLK0 / 4] == 0xa1b2c320u);
    const unsigned accesses = dev.accesses;
    CHECK(accesses == AG5E_WRITES + AG5E_READS);
    // the guard alone: every position refuses another value, window or offset, and a store out of turn; nothing after a refusal
    for (unsigned i = 0; i < AG5E_WRITES; ++i) {
        struct ag5e_guard g = {0};
        g.enabled = 1; g.xoclk0_seen = 1; g.next = i;
        const uint32_t w = ag5e_table[i][0], off = ag5e_table[i][1], v = ag5e_table[i][2];
        struct ag5e_guard a = g, b = g, c = g, ok = g;
        CHECK(!ag5e_write_allowed(&a, w, off, v ^ 1u) && !ag5e_write_allowed(&b, w ^ 1u, off, v) && !ag5e_write_allowed(&c, w, off + 4, v));
        CHECK(!ag5e_write_allowed(&a, w, off, v) && a.next == i);
        CHECK(ag5e_write_allowed(&ok, w, off, v) && ok.next == i + 1);
    }
    {struct ag5e_guard g = {0}; g.enabled = 1; g.next = AG5E_WRITES; CHECK(!ag5e_write_allowed(&g, ag5e_table[202][0], ag5e_table[202][1], ag5e_table[202][2]));}
    {struct ag5e_guard g = {0}; CHECK(!ag5e_write_allowed(&g, ag5e_table[0][0], ag5e_table[0][1], ag5e_table[0][2]) && !ag5e_read_allowed(&g, GPB_WIN_GPU, GPB_GPU_REG(A810_RBBM_STATUS)));}
    {struct ag5e_guard g = {0}; g.enabled = 1; g.next = dynamic_at - 1;   // the dynamic store without its read
     CHECK(!ag5e_write_allowed(&g, GPB_WIN_GMU, AG5E_XOCLK0, 0x20u));}
    {struct ag5e_guard g = {0}; g.enabled = 1; CHECK(!ag5e_read_allowed(&g, GPB_WIN_GPU, GPB_GPU_REG(A810_CP_SQE_CNTL)) && g.reads_refused == 1);}
    // a failed access, a lost GX or a fault at EVERY access: the stores stop there
    for (unsigned at = 1; at <= accesses; ++at) {
        static const unsigned why[3] = {AG5E_IO, AG5E_FAULT, AG5E_GX_OFF};
        static const int want[3] = {-82, -82, -83};
        for (unsigned k = 0; k < 3; ++k) {
            fresh(); dev.gate_at = at; dev.gate_why = why[k];
            r = run_dev();
            CHECK(r.stop == why[k] && ag5e_verdict(&dev.g, &r) == want[k] && dev.stores + dev.g.reads == at - 1);
        }
        fresh(); dev.fail_at = at;
        r = run_dev();
        CHECK(r.stop == AG5E_IO && ag5e_verdict(&dev.g, &r) == -82 && dev.stores + dev.g.reads == at - 1);
    }
    // read-back: one mismatch passes (upstream saw one), two do not; both runs still make all writes
    fresh(); dev.drop = 1; r = run_dev(); CHECK(r.hw.mismatches == 1 && ag5e_verdict(&dev.g, &r) == 1);
    fresh(); dev.drop = 2; r = run_dev(); CHECK(r.hw.mismatches == 2 && dev.stores == AG5E_WRITES && ag5e_verdict(&dev.g, &r) == -84);
    // the other verdicts
    {struct ag5e_guard g = {0}; struct ag5e_result n = {0};
     CHECK(ag5e_verdict(&g, &n) == -80); n.no_screen = 1; CHECK(ag5e_verdict(&g, &n) == -86); n.no_screen = 0; n.ran = 1; CHECK(ag5e_verdict(&g, &n) == -85);
     g.refused = 1; CHECK(ag5e_verdict(&g, &n) == -81);}
    // the screen: stays inside the band and the width, whatever the strings
    const uint32_t w = 1220, rows = 2712;
    uint32_t *fb = malloc((size_t)w * rows * 4);
    CHECK(fb && ag5s_fits(w, rows, w * 4ull, (uint64_t)w * 4 * rows) && !ag5s_fits(1199, rows, 1199 * 4, 1199ull * 4 * rows) && !ag5s_fits(w, 400, w * 4, w * 4ull * 400) &&
          !ag5s_fits(w, rows, w * 4 - 4, (uint64_t)w * 4 * rows) && !ag5s_fits(w, rows, w * 4, (uint64_t)w * 4 * rows - 1));
    for (size_t i = 0; i < (size_t)w * rows; ++i) fb[i] = 0x12345678u;
    ag5s_draw(fb, w * 4ull, w, "G5D W 057/203 STEP 6 ABCDEFGHIJ", "GPU 3E00C = 89ABCDEF");
    unsigned white = 0;
    for (uint32_t y = 0; y < rows; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t p = fb[(size_t)y * w + x];
            if (y >= AG5S_Y && y < AG5S_Y + AG5S_HEIGHT) {CHECK(p == 0 || p == 0xffffffffu); white += p != 0;}
            else CHECK(p == 0x12345678u);
        }
    CHECK(white > 10000);
    if (argc > 1) {
        FILE *f = fopen(argv[1], "wb");
        CHECK(f);
        fprintf(f, "P5 %u %u 255\n", w, 3u * AG5S_HEIGHT);
        const char *l1[3] = {"G5D W 057/203 STEP 6", "G5D R 014/14 STEP 8", "G5D DONE W 203/203"};
        const char *l2[3] = {"GPU 3E00C = 89ABCDEF", "GMU 48100", "MISMATCH 1 STOP 0"};
        for (unsigned k = 0; k < 3; ++k) {
            ag5s_draw(fb, w * 4ull, w, l1[k], l2[k]);
            for (size_t i = (size_t)AG5S_Y * w; i < (size_t)(AG5S_Y + AG5S_HEIGHT) * w; ++i) fputc(fb[i] ? 255 : 0, f);
        }
        fclose(f);
    }
    free(fb);
    printf("PASS check-gpu-g5d: table = gpb_hw_init (%u writes), guard, %u failure points x 4, read-back and verdicts, screen bounds\n", AG5E_WRITES, accesses);
    return 0;
}
