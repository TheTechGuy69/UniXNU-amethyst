// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G4c (AmethystGpuG4c.h), read only. Proves: the clock gate reads the six clocks and decides on each; with any clock off or reading 0
// the GMU and RSCC windows are never read (the read callback counts window 5/6 accesses); with all on the 16 GMU words and RSCC SEQ_BUSY_DRV0 are read
// in V40's order through a refusing write callback; no store ever happens; the diagnostic offsets stay inside the GPUCC window the probe maps; verdicts.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG4a.h"
#include "AmethystGpuG4c.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
struct sim {uint32_t clk[AG4C_CLOCKS]; unsigned gmu_reads, rscc_reads, other_reads, writes; int fail_clock; uint32_t gmu[16], rscc; unsigned seq[40], n;};
static int rd(void *c, unsigned w, uint32_t off, uint32_t *out) {
    struct sim *s = c;
    if (w == GPB_WIN_GMU) {++s->gmu_reads; for (unsigned i = 0; i < GPB_GMU_STATE_READS; ++i) if (gpb_gmu_state_reg[i] == off) {*out = s->gmu[i]; if (s->n < 40) s->seq[s->n++] = i; return 0;} CHECK(0);}
    if (w == GPB_WIN_RSCC) {++s->rscc_reads; CHECK(off == GPB_RSCC_SEQ_BUSY_DRV0); *out = s->rscc; return 0;}
    ++s->other_reads;
    for (unsigned i = 0; i < AG4C_CLOCKS; ++i) if (ag4c_clocks[i].window == w && ag4c_clocks[i].offset == off) {if ((int)i == s->fail_clock) return -1; *out = s->clk[i]; return 0;}
    *out = 0; return 0;
}
static int wr(void *c, unsigned w, uint32_t off, uint32_t v) {struct sim *s = c; (void)w; (void)off; (void)v; ++s->writes; return ag4a_refuse_write(0, 0, 0, 0);}
static void sim_reset(struct sim *s) {
    memset(s, 0, sizeof *s); s->fail_clock = -1;
    s->clk[0] = 0x2001; s->clk[1] = 0x1; s->clk[2] = 0x1; s->clk[3] = 0x1; s->clk[4] = 0x3; s->clk[5] = 0x00300003;
    s->gmu[0] = 1;                       // CM3_SYSRESET: held in reset
    s->gmu[13] = 0x1234; s->gmu[14] = 0; s->gmu[15] = 0x1234 + 840; s->gmu[5] = 0; s->gmu[6] = 0x4052; s->gmu[1] = 0; s->gmu[2] = 0; s->gmu[3] = 0;
}
static int run(struct sim *s, int *offmask, struct gpb_gmu_state *g) {
    struct gpb_io io = {s, rd, wr, 0, 0};
    uint32_t v[AG4C_CLOCKS];
    *offmask = ag4c_gate(&io, v);
    memset(g, 0, sizeof *g);
    int mapped = 0;
    if (*offmask == 0) {
        mapped = 1;   // the probe maps the two windows only here
        struct gpb_result r; memset(&r, 0, sizeof r);
        gpb_read_gmu_state(&io, &r, 1, g);
        if (r.io_error) g->io_error = 1;
    }
    return ag4c_verdict(*offmask, mapped, g);
}
int main(void) {
    struct sim s; struct gpb_gmu_state g; int off;
    // all clocks on, clean GMU: PASS, 16 GMU reads in order + 1 RSCC read, no write
    sim_reset(&s); CHECK(run(&s, &off, &g) == 1 && off == 0 && s.gmu_reads == 16 && s.rscc_reads == 1 && s.writes == 0 && !g.gate && g.done);
    for (unsigned i = 0; i < 15; ++i) CHECK(s.seq[i] == i);
    CHECK(s.seq[15] == 13);   // the AO counter low word is read twice (reads 14 and 16 are the same register)
    CHECK(s.other_reads == AG4C_CLOCKS);
    // each clock off (reads 0, CLK_OFF set, enable clear): the window is never read
    for (unsigned i = 0; i < AG4C_CLOCKS; ++i) {
        const uint32_t bad[3] = {0x0, 0x80000001u, 0x80000000u};
        for (unsigned b = 0; b < 3; ++b) {
            if (i == 1 && b == 0) continue;   // the AHB entry only needs CLK_OFF clear: reading 0 is ON (tested below)
            sim_reset(&s); s.clk[i] = bad[b];
            CHECK(run(&s, &off, &g) == -61 && off == (1 << i) && s.gmu_reads == 0 && s.rscc_reads == 0 && s.writes == 0);
        }
    }
    // G4c2: the observed state (ahb reads exactly 0 = CLK_OFF clear) passes the gate; ahb with CLK_OFF set still stops it
    sim_reset(&s); s.clk[1] = 0; CHECK(run(&s, &off, &g) == 1 && off == 0 && s.gmu_reads == 16 && s.rscc_reads == 1 && s.writes == 0);
    sim_reset(&s); s.clk[1] = 0x80000000u; CHECK(run(&s, &off, &g) == -61 && off == 2 && s.gmu_reads == 0 && s.rscc_reads == 0);
    sim_reset(&s); s.clk[1] = 0x1; CHECK(run(&s, &off, &g) == 1);
    // the other five stay strict: 0 on any of them stops it even when ahb reads 0
    for (unsigned i = 0; i < AG4C_CLOCKS; ++i) if (i != 1) {sim_reset(&s); s.clk[1] = 0; s.clk[i] = 0; CHECK(run(&s, &off, &g) == -61 && off == (1 << i) && s.gmu_reads == 0);}
    // several off: mask has all of them
    sim_reset(&s); s.clk[0] = 0; s.clk[5] = 0; CHECK(run(&s, &off, &g) == -61 && off == 0x21);
    sim_reset(&s); s.clk[0] = 0; s.clk[1] = 0x80000000u; s.clk[5] = 0; CHECK(run(&s, &off, &g) == -61 && off == 0x23);
    // a clock read error: -63, windows untouched
    for (unsigned i = 0; i < AG4C_CLOCKS; ++i) {sim_reset(&s); s.fail_clock = (int)i; CHECK(run(&s, &off, &g) == -63 && s.gmu_reads == 0 && s.rscc_reads == 0);}
    // GMU state not clean: -64 (read, not a pass)
    sim_reset(&s); s.gmu[0] = 0; CHECK(run(&s, &off, &g) == -64 && g.gate == 3);          // CM3 not in reset
    sim_reset(&s); s.rscc = 1; CHECK(run(&s, &off, &g) == -64 && g.gate == 4);            // RSCC busy
    sim_reset(&s); s.gmu[1] = 1; CHECK(run(&s, &off, &g) == -64 && g.gate == 5);          // stale HFI ready
    sim_reset(&s); s.gmu[2] = 0x1; CHECK(run(&s, &off, &g) == -64 && g.gate == 6);        // AO fatal
    sim_reset(&s); s.gmu[3] = 0x800000; CHECK(run(&s, &off, &g) == -64 && g.gate == 7);   // CM3 fatal
    // verdict function directly
    memset(&g, 0, sizeof g); g.done = 1;
    CHECK(ag4c_verdict(0, 1, &g) == 1 && ag4c_verdict(-1, 1, &g) == -63 && ag4c_verdict(2, 1, &g) == -61 && ag4c_verdict(0, 0, &g) == -62);
    g.io_error = 1; CHECK(ag4c_verdict(0, 1, &g) == -63); g.io_error = 0; g.done = 0; CHECK(ag4c_verdict(0, 1, &g) == -63);
    // the diagnostics stay inside the GPUCC window the probe maps (0x9800) and are aligned; the watched registers are in the list
    for (unsigned i = 0; i < AG4C_DIAG; ++i) CHECK(!(ag4c_diag[i] & 3) && ag4c_diag[i] <= 0x9800 - 4);
    for (unsigned i = 0; i < AG4C_WATCH; ++i) {unsigned f = 0; for (unsigned j = 0; j < AG4C_DIAG; ++j) f |= ag4c_diag[j] == ag4c_watch[i]; CHECK(f);}
    printf("g4c2: gate on 6 clocks (five need enable + CLK_OFF clear, ahb only CLK_OFF clear; a failing clock keeps the windows unread), 16+1 reads when clean, 0 writes, verdicts -61..-64\n");
    printf("PASS check-gpu-g4c\n");
    return 0;
}
