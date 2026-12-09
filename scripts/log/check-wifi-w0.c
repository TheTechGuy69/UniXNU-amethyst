// Host test for AmethystWifiW0.h (PLAN-wifi.md section 21, W0a): SMEM TOC/partition/items on synthetic tables (uncached and cached items,
// missing, corrupt canary, bad TOC, partition header mismatch), the SMR match, and the TLMM / PMIC GPIO / slave-kernel decoders.
// Build: cc -Wall -Wextra -Werror -I. check-wifi-w0.c && ./a.out
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "AmethystWifiW0.h"
static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)
#define SZ 0x4000u
static uint32_t mem[SZ / 4];
static uint32_t rd(void *c, uint32_t at) {(void)c; return at + 4 <= SZ && !(at & 3) ? mem[at / 4] : 0xdeadbeefu;}
static void w(uint32_t at, uint32_t v) {mem[at / 4] = v;}
// TOC at SZ-0x1000; one partition apps(0)/wpss(13) at 0x1000, size 0x1000, cacheline 64: uncached item 616 (24 bytes, pad 4), cached 617
static void build(void) {
    memset(mem, 0, sizeof mem);
    const uint32_t toc = SZ - 0x1000, part = 0x1000, psize = 0x1000;
    w(toc, AW0_TOC_MAGIC); w(toc + 4, 1); w(toc + 8, 1);
    w(toc + 32, part); w(toc + 36, psize); w(toc + 44, 0u | 13u << 16); w(toc + 48, 64);
    w(part, AW0_PART_MAGIC); w(part + 4, 0u | 13u << 16); w(part + 8, psize);
    // uncached: entry at +32: canary|item<<16, size 24, pads (header 0, data 4)
    w(part + 32, 0xa5a5u | 616u << 16); w(part + 36, 24); w(part + 40, 4);
    w(part + 12, 32 + 16 + 24);               // free_uncached
    // cached: entry header (64 bytes, cacheline) at the end, data (40 bytes) below it
    const uint32_t header = 64, e = psize - header;
    w(part + e, 0xa5a5u | 617u << 16); w(part + e + 4, 40); w(part + e + 8, 0);
    w(part + 16, e - 40);                     // free_cached = lowest cached byte
}
int main(void) {
    AW0Part p; uint32_t n = 0, off = 0, size = 0;
    build();
    CHECK(aw0_smem_partition(0, rd, SZ, 0, 13, &p, &n) == 0 && n == 1 && p.offset == 0x1000 && p.cacheline == 64);
    CHECK(aw0_smem_partition(0, rd, SZ, 13, 0, &p, &n) == 0);                 // either host order
    CHECK(aw0_smem_partition(0, rd, SZ, 0xfffe, 0xfffe, &p, &n) == -2);        // no global partition here
    aw0_smem_partition(0, rd, SZ, 0, 13, &p, &n);
    CHECK(aw0_smem_find(0, rd, &p, 616, &off, &size) == 0 && off == 0x1000 + 32 + 16 && size == 20);
    CHECK(aw0_smem_find(0, rd, &p, 617, &off, &size) == 0 && off == 0x1000 + 0x1000 - 64 - 40 && size == 40);
    CHECK(aw0_smem_find(0, rd, &p, 478, &off, &size) == -7);
    w(0x1000 + 32, 0x1234u | 616u << 16);                                      // corrupt canary
    CHECK(aw0_smem_find(0, rd, &p, 616, &off, &size) == -4);
    build(); w(0x1000 + 12, 32 + 16 + 24 + 8);                                 // uncached end past the last entry
    CHECK(aw0_smem_find(0, rd, &p, 478, &off, &size) == -4);
    build(); w(0x1000 + 0x1000 - 64, 0xa5a5u | 617u << 16); w(0x1000 + 0x1000 - 64 + 4, 0x2000);   // cached size past the partition
    CHECK(aw0_smem_find(0, rd, &p, 617, &off, &size) == -4);
    build(); w(SZ - 0x1000, 0);                                                 // no TOC
    CHECK(aw0_smem_partition(0, rd, SZ, 0, 13, &p, &n) == -1);
    build(); w(SZ - 0x1000 + 8, 200);                                           // absurd count
    CHECK(aw0_smem_partition(0, rd, SZ, 0, 13, &p, &n) == -1);
    build(); w(0x1000 + 8, 0x800);                                              // header size != TOC size
    CHECK(aw0_smem_partition(0, rd, SZ, 0, 13, &p, &n) == -3);
    build(); w(SZ - 0x1000 + 32, SZ);                                           // partition outside the region
    CHECK(aw0_smem_partition(0, rd, SZ, 0, 13, &p, &n) == -3);
    CHECK(aw0_smem_partition(0, rd, 0x1800, 0, 13, &p, &n) == -1);              // size not page-aligned
    // SMR
    CHECK(aw0_smr_matches(0x80001400u, 0x1400) && !aw0_smr_matches(0x80001400u, 0x1401));
    CHECK(aw0_smr_matches(0x80011400u, 0x1401) && aw0_smr_matches(0x80011400u, 0x1400));   // mask 1
    CHECK(!aw0_smr_matches(0x00001400u, 0x1400));                                         // invalid
    // decoders
    CHECK(!strcmp(aw0_slave_kernel_text(0x2), " (fatal=0 ready=1 handover=0 stopack=0)"));
    CHECK(!strcmp(aw0_slave_kernel_text(0x9), " (fatal=1 ready=0 handover=0 stopack=1)"));
    CHECK(!strcmp(aw0_tlmm_text(0x200, 0x2), "func=0 oe=1 pull=0 in=0 out=1"));
    CHECK(!strcmp(aw0_tlmm_text(0x1, 0x1), "func=0 oe=0 pull=1 in=1 out=0"));
    char t[96]; const uint8_t clk[6] = {0x80, 0x01, 0x00, 0x05, 0x02, 0x80}, s1j[6] = {0x00, 0x00, 0x00, 0x05, 0x00, 0x00};
    aw0_pin_text(clk, t, sizeof t); CHECK(!strcmp(t, "en=1 output func=2 level=0 pull=5 vin=0"));
    aw0_pin_text(s1j, t, sizeof t); CHECK(!strcmp(t, "en=0 input func=0 level=0 pull=5 vin=0"));
    CHECK(AW0_PIN_COUNT == 2 && aw0_pins[0].ppid == 0x0bc && aw0_pins[1].ppid == 0x588);
    CHECK(AW0_RAIL_COUNT == 9);
    for (size_t i = 0; i < AW0_RAIL_COUNT; ++i) CHECK(strlen(aw0_rails[i]) <= 8);
    printf("%s check-wifi-w0 (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails != 0;
}
