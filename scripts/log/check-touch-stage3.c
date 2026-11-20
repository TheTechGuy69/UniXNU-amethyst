// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for touch stage 3's fixed facts: upstream's frame layout (V18 block/head/attr/log/grid, V27 grid offset +20) gives exactly 1638 bytes, so the largest transfer (read prefix +
// frame) fits a retained 4 KiB DMA half with room for the tail canaries, and the frame-sync clear (write prefix + 1 byte) is smaller still.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "GoodixBerlinSpi.h"
#include "GoodixBerlinFrame.h"
#include "GoodixBerlinEvent.h"
#include "AmethystTouchEvidence.h"
int main(void) {
    struct GoodixBerlinFrameLayout l = {0};
    l.headLen = 16; l.attrLen = 30; l.logLen = 132; l.drvNum = 18; l.senNum = 40;
    const size_t n = goodix_berlin_frame_bytes(&l);
    assert(n == 1638);
    assert(goodix_berlin_frame_grid_offset(&l) == 16 + 30 + 132 + 20);
    const unsigned used = GoodixBerlinReadPrefix + (unsigned)n;
    assert(used == 1646 && used < 4096);
    uint8_t tx[GoodixBerlinWritePrefix + 1], zero = 0;
    const size_t clear = goodix_berlin_write_frame(0x10400, &zero, 1, tx, sizeof tx);
    assert(clear && clear <= used);
    assert(tx[0] == 0xf0 && tx[1] == 0x00 && tx[2] == 0x01 && tx[3] == 0x04 && tx[4] == 0x00 && tx[clear - 1] == 0);
    // Any other layout is refused by the worker's pin; a different grid changes the size.
    l.senNum = 41; assert(goodix_berlin_frame_bytes(&l) != 1638);
    uint8_t half[4096];
    memset(half, 0x5a, used); memset(half + used, 0xa5, sizeof half - used);
    assert(amethyst_canary_intact(half, used, sizeof half, 0xa5));
    half[used] = 0; assert(!amethyst_canary_intact(half, used, sizeof half, 0xa5));
    puts("PASS: stage 3 layout 1638 B, 1646 B max transfer, 1-byte clear at 0x10400, tail canaries");
    return 0;
}
