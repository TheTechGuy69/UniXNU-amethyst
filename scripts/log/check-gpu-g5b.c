// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G5b's guard, gate and verdict (AmethystGpuG5b.h). The real kit's store sequence is checked end to end by check-gpu-chain.cpp.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG5b.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
#define ROOT ((uint64_t)2 << 48 | 0x90f8cc000ull)
static uint64_t value_of(unsigned i) {return ag5c_prefix[i].dynamic ? ROOT : ag5c_prefix[i].value;}
static void run_prefix(struct ag5c_guard *g, unsigned n) {
    memset(g, 0, sizeof *g); g->enabled = 1;
    for (unsigned i = 0; i < n; ++i) CHECK(ag5c_allow(g, ag5c_prefix[i].bytes, ag5c_prefix[i].offset, value_of(i)));
}
int main(void) {
    // the written-out list: ACTLR, then the kit's recorded sequence for bank 0 / ASID 2 / slot 0 / SID 0
    static const struct {unsigned bytes; uint32_t at; uint64_t v;} want[18] = {{4,0x20004,0x32b},{4,0x20000,0},{4,0x1800,1},{4,0x1000,0x1f300},{4,0x20010,0x38011},
        {4,0x20030,0x80803510},{8,0x20020,ROOT},{8,0x20028,0x0002000000000000ull},{4,0x20038,0xff44},{4,0x2003c,0},{4,0x20058,0xffffffff},{4,0x20610,2},{4,0x207f0,0xffffffff},
        {4,0x20000,0x1167},{4,0xc00,0},{4,0x800,0x80000000},{4,0x20610,2},{4,0x207f0,0xffffffff}};
    struct ag5c_guard g; memset(&g, 0, sizeof g); g.enabled = 1;
    for (unsigned i = 0; i < 18; ++i) CHECK(ag5c_allow(&g, want[i].bytes, want[i].at, want[i].v));
    CHECK(g.next == AG5C_PREFIX && g.stores == AG5C_STORES && !g.refused && !g.recovering && g.tlbi == 2 && g.sync == 2 && g.ttbr0 == ROOT);
    // not enabled: nothing at all
    memset(&g, 0, sizeof g); CHECK(!ag5c_allow(&g, 4, 0x20004, 0x32b) && g.refused == 1 && g.stores == 0);
    // never bank 1 / slot 2 (the GMU's), another slot, sCR0, TLBIALL, wrong values, order or width
    static const struct {unsigned bytes; uint32_t at; uint64_t v;} bad[] = {{4,0x21000,0},{4,0x21004,0x32b},{4,0x808,0x80000005},{4,0xc08,1},{4,0x1004,0x1f300},{4,0x1804,1},
        {4,0x804,0x80000000},{4,0xc04,0},{4,0x0,0x002a0406},{4,0x20618,0},{4,0x20620,0},{4,0x68,0},{4,0x20004,0x32a},{4,0x800,0x80000005},{4,0xc00,1},{4,0x20610,1},
        {4,0x20000,0x1167},{8,0x20020,0x0001000090f8cc000ull},{8,0x20020,ROOT | 0x800},{4,0x20020,0},{8,0x20038,0xff44},{4,0x1000,0},{4,0x22000,0}};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {memset(&g, 0, sizeof g); g.enabled = 1; CHECK(!ag5c_allow(&g, bad[i].bytes, bad[i].at, bad[i].v) && g.refused == 1 && g.stores == 0);}
    CHECK(!ag5c_ttbr0_ok((uint64_t)2 << 48) && !ag5c_ttbr0_ok(((uint64_t)2 << 48) | (1ull << 36)) && ag5c_ttbr0_ok(ROOT));
    // quarantine / disable stores are possible from any prefix position, and mark the run as recovering
    for (unsigned n = 1; n <= AG5C_PREFIX; ++n) {
        run_prefix(&g, n);
        CHECK(ag5c_allow(&g, 4, 0x20000, 0) && ag5c_allow(&g, 4, 0xc00, AG5C_FAULT) && ag5c_allow(&g, 4, 0x800, AG5C_SMR_VALUE) && !g.refused);
        CHECK(g.recovering == (n < AG5C_PREFIX));
    }
    run_prefix(&g, 16); g.stores = AG5C_MAX_STORES; CHECK(!ag5c_allow(&g, 4, 0x20000, 0));
    // the gate: only gfsr, cbar, cba2r, fsr, the M bit and slot 0; every other register is ignored
    struct ag5c_before b = {0, 0, 0, 0x1ff9e506u, 0, AG5C_FAULT, 0, 0x149bd6ffu, 0x12345678u, 0x7d376ff9u, 0x5960dd15u};
    CHECK(ag5c_gate(&b) == 0);
    b.sctlr = 0x3fe9e50eu; b.ttbr0_lo = ~0u; b.tcr = 0; b.mair0 = ~0u; CHECK(ag5c_gate(&b) == 0);
    for (uint32_t v = 0; v < 64; ++v) {struct ag5c_before c = b; c.sctlr = v * 0x9e3779b9u; CHECK(ag5c_gate(&c) == ((c.sctlr & 1) ? 5 : 0));}
    {struct ag5c_before c; c = b; c.gfsr = 2; CHECK(ag5c_gate(&c) == 1); c = b; c.cbar = 1; CHECK(ag5c_gate(&c) == 2); c = b; c.cba2r = 1; CHECK(ag5c_gate(&c) == 3);
     c = b; c.fsr = 0x400; CHECK(ag5c_gate(&c) == 4); c = b; c.fsr = 2; CHECK(ag5c_gate(&c) == 4); c = b; c.s2cr = 0; CHECK(ag5c_gate(&c) == 6);
     c = b; c.smr = 0x80000000u; CHECK(ag5c_gate(&c) == 7);}
    // verdict
    run_prefix(&g, 16); CHECK(ag5c_allow(&g, 4, 0x20610, 2) && ag5c_allow(&g, 4, 0x207f0, 0xffffffffu));
    struct ag5c_result r; memset(&r, 0, sizeof r);
    r.ran = 1; r.step = 7; r.routes = 1; r.spans = 5; r.enabled = 1; r.sctlr = 0x167; r.cbar = 0x1f300; r.s2cr = 0; r.smr = 0x80000000u; r.tcr = 0x80803510u;
    r.tcr2 = 0x38071; r.ttbr0_lo = (uint32_t)ROOT; r.ttbr0_hi = (uint32_t)(ROOT >> 32); r.fsr_after = 0x400;
    CHECK(ag5c_verdict(&g, &r) == 1);
    r.sctlr = 0x1167; r.tcr2 = 0x38011; CHECK(ag5c_verdict(&g, &r) == 1); r.sctlr = 0x167;
    struct ag5c_result w;
    #define BAD(field, v) do {w = r; w.field = (v); CHECK(ag5c_verdict(&g, &w) == -72);} while (0)
    BAD(step, 6); BAD(routes, 0); BAD(spans, 4); BAD(enabled, 0); BAD(sctlr, 0x166); BAD(cbar, 0); BAD(s2cr, AG5C_FAULT); BAD(smr, 0); BAD(tcr, 0x80803520u);
    BAD(tcr2, 0x38010); BAD(ttbr0_lo, 0); BAD(ttbr0_hi, 1); BAD(readback_failed, 1); BAD(gfsr_after, 2); BAD(fsr_after, 0x402);
    w = r; w.gate = 5; CHECK(ag5c_verdict(&g, &w) == -70);
    w = r; w.status = 7; CHECK(ag5c_verdict(&g, &w) == -71);
    w = r; w.pool_bytes_mib = 1536; CHECK(ag5c_verdict(&g, &w) == -74);
    w = r; w.ran = 0; CHECK(ag5c_verdict(&g, &w) == -72);
    g.refused = 1; CHECK(ag5c_verdict(&g, &r) == -73);
    printf("PASS check-gpu-g5b: 18 stores = the recorded list; bank 1 / slot 2 never; quarantine possible; gate ignores the random registers; verdicts\n");
    return 0;
}
