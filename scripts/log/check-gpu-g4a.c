// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G4a (AmethystGpuG4a.h): mode 6 is read only. Proves:
//   1 gpb_read_gmu_clocks, given the refusing write callback, performs exactly the 29 planned reads in order, every offset inside the window the
//     probe maps (GCC GPU page 0x1000, GCC vote page 0x1000, GPUCC 0x9800), and never calls write32;
//   2 the write callback refuses every store (so a stray write could not reach a register even if the function tried);
//   3 the V39 comparison mask: V39's recorded facts give every bit; each single deviation clears exactly its bit;
//   4 the verdict function (-40 snapshot, -41 map, -42 magic/parse, -43 build, 1).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG4a.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static const uint32_t window_bytes[3] = {0x1000u, 0x1000u, 0x9800u};
struct rec {unsigned reads, writes; struct {unsigned w; uint32_t off;} log[64];};
static int rd(void *c, unsigned w, uint32_t off, uint32_t *out) {
    struct rec *r = c;
    CHECK(w < 3 && !(off & 3) && off <= window_bytes[w] - 4);
    CHECK(r->reads < 64);
    r->log[r->reads].w = w; r->log[r->reads].off = off; ++r->reads;
    *out = 0x1000u + off;
    return 0;
}
static int wr(void *c, unsigned w, uint32_t off, uint32_t v) {struct rec *r = c; (void)w; (void)off; (void)v; ++r->writes; return -1;}
int main(void) {
    // 1 + 2
    struct rec rec; memset(&rec, 0, sizeof rec);
    struct gpb_io io = {&rec, rd, wr, 0, 0};
    struct gpb_result r; memset(&r, 0, sizeof r); r.cc = GPB_DONE; r.cfg_ahb_after = 1;
    struct gpb_gmu_clocks k;
    gpb_read_gmu_clocks(&io, &r, &k);
    CHECK(k.done && !r.io_error && rec.reads == AG4A_CLOCK_READS && rec.writes == 0);
    static const struct {unsigned w; uint32_t off;} want[AG4A_CLOCK_READS] = {
        {2,0x0},{2,0x4},{2,0xc},{2,0x10},{2,0x14},{2,0x18},                 // PLL0 mode, opmode, status, L, alpha, user
        {2,0x9318},{2,0x931c},{2,0x93ec},{2,0x93f0},{2,0x942c},{2,0x9474},{2,0x9478},   // GMU, HUB RCGs, hub div, FF RCG
        {2,0x90d4},{2,0x90e4},{2,0x90bc},{2,0x90e8},{2,0x93e8},{2,0x90f4},   // six GMU branches
        {2,0x93a4},{2,0x9008},{2,0x9010},{2,0x9064},{2,0x93a8},{2,0x9004},{2,0x90cc},   // seven critical branches
        {0,0x15c},{0,0x10},{1,0x0}};                                       // GCC: ddrss axi, memnoc, gpll0 vote
    for (unsigned i = 0; i < AG4A_CLOCK_READS; ++i) CHECK(rec.log[i].w == want[i].w && rec.log[i].off == want[i].off);
    // not run without the interface clock
    memset(&rec, 0, sizeof rec); memset(&r, 0, sizeof r); r.cc = GPB_DONE; r.cfg_ahb_after = 0;
    gpb_read_gmu_clocks(&io, &r, &k); CHECK(!k.done && rec.reads == 0 && rec.writes == 0);
    memset(&rec, 0, sizeof rec); memset(&r, 0, sizeof r); r.cfg_ahb_after = 1;   // GPUCC not read
    gpb_read_gmu_clocks(&io, &r, &k); CHECK(!k.done && rec.reads == 0);
    CHECK(ag4a_refuse_write(0, 2, 0x9318, 1) != 0 && ag4a_refuse_write(0, 0, 0x4, 1) != 0);
    // 3: V39's facts
    struct gpb_gmu_clocks kk; memset(&kk, 0, sizeof kk);
    kk.done = 1; kk.pll0_mode = 0x100; kk.branch[0] = 1; kk.branch[1] = 1; kk.gmu_cmd = 0x1; kk.hub_cmd = 0x1;   // enabled, on; root not off
    struct ag4a_db d; memset(&d, 0, sizeof d);
    d.version = 1; d.magic = AG4A_MAGIC; d.gfx = d.cx = d.mx = 32; d.sh0 = d.mc0 = d.acv = 8; d.cn0 = 0x50030u;
    d.gpu_count = 10; d.gmu_count = 3; d.bw_count = 8;
    d.gpu_hz[1] = 264000000ull; d.gpu_hz[9] = 1050000000ull; d.gpu_vote[1] = 0x00380201u; d.gpu_vote[9] = 0x01a00d09u;
    d.gmu_hz[1] = 350000000ull; d.gmu_hz[2] = 650000000ull;
    CHECK(ag4a_v39_mask(&kk, &d) == AG4A_M_ALL);
    d.gpu_vote[1] = 0; d.gpu_vote[0] = 0x00380201u; CHECK(ag4a_v39_mask(&kk, &d) == AG4A_M_ALL);   // first vote at index 0 also accepted
    d.gpu_vote[0] = 0; d.gpu_vote[1] = 0x00380201u;
    struct {unsigned bit; void (*mut)(struct gpb_gmu_clocks *, struct ag4a_db *);} dev[] = {
        {AG4A_M_DB, 0}, {AG4A_M_AUX, 0}, {AG4A_M_BCM, 0}, {AG4A_M_CN0, 0}, {AG4A_M_GPU_N, 0}, {AG4A_M_GMU_N, 0}, {AG4A_M_BW_N, 0}, {AG4A_M_GPU_HZ, 0},
        {AG4A_M_GPU_VOTE, 0}, {AG4A_M_GMU_HZ, 0}, {AG4A_M_PLL0, 0}, {AG4A_M_BRANCH, 0}, {AG4A_M_RCG, 0}};
    for (unsigned i = 0; i < 13; ++i) {
        struct gpb_gmu_clocks k2 = kk; struct ag4a_db d2 = d;
        switch (i) {
        case 0: d2.magic ^= 1; break; case 1: d2.mx = 16; break; case 2: d2.acv = 4; break; case 3: d2.cn0 = 0; break;
        case 4: d2.gpu_count = 11; d2.gpu_hz[10] = 1150000000ull; d2.gpu_vote[10] = 0x01a00d09u; d2.gpu_vote[9] = 0; break;   // also moves the last-level test
        case 5: d2.gmu_count = 2; break; case 6: d2.bw_count = 7; break; case 7: d2.gpu_hz[9] = 960000000ull; break;
        case 8: d2.gpu_vote[9] = 0x01a00d08u; break; case 9: d2.gmu_hz[2] = 700000000ull; break;
        case 10: k2.pll0_mode = 0x101; break; case 11: k2.branch[1] = 2; break; case 12: k2.hub_cmd = 0x80000000u; break;
        }
        unsigned m = ag4a_v39_mask(&k2, &d2);
        CHECK(!(m & dev[i].bit));
        if (i == 4) CHECK((m & ~(AG4A_M_GPU_N | AG4A_M_GPU_HZ | AG4A_M_GPU_VOTE)) == (AG4A_M_ALL & ~(AG4A_M_GPU_N | AG4A_M_GPU_HZ | AG4A_M_GPU_VOTE)));
        else if (i == 5) CHECK(m == (AG4A_M_ALL & ~(AG4A_M_GMU_N | AG4A_M_GMU_HZ)));   // the level test needs three entries
        else CHECK(m == (AG4A_M_ALL & ~dev[i].bit));
    }
    // 4: verdict
    struct gpb_gmu_clocks none; memset(&none, 0, sizeof none);
    CHECK(ag4a_verdict(&kk, 0, 1, &d) == 1);
    CHECK(ag4a_verdict(&none, 0, 1, &d) == -40 && ag4a_verdict(&kk, 1, 1, &d) == -40);
    CHECK(ag4a_verdict(&kk, 0, 0, &d) == -41);
    d.parse = 3; CHECK(ag4a_verdict(&kk, 0, 1, &d) == -42); d.parse = 0;
    d.magic = 0; CHECK(ag4a_verdict(&kk, 0, 1, &d) == -42); d.magic = AG4A_MAGIC;
    d.build = 1; CHECK(ag4a_verdict(&kk, 0, 1, &d) == -43); d.build = 0;
    printf("g4a: 29 reads in order, 0 writes, refusing write callback; V39 mask 13 bits (each deviation clears its bit); verdict codes\n");
    printf("PASS check-gpu-g4a\n");
    return 0;
}
