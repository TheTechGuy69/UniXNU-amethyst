// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <assert.h>
#include <stdio.h>
#include "AmethystTouchPower.h"
int main(void) {
    // Encodings must equal the DTS active states through the generic encoder.
    const unsigned ma[4]={6,4,4,6};
    for(unsigned i=0;i<4;++i) {
        assert(amethyst_spi_pins[i].pin==i);
        assert(amethyst_spi_pins[i].ctl==amethyst_tlmm_ctl(1,ma[i],0,0));
    }
    assert(amethyst_reset_ctl==amethyst_tlmm_ctl(0,8,0,1));
    assert(amethyst_irq_ctl==0);
    // Asteroids' proven SPI value (function 1, 6mA, no pull) for comparison.
    assert(amethyst_tlmm_ctl(1,6,0,0)==((1u<<2)|(2u<<6)));
    assert(amethyst_tlmm_ctl(1,5,0,0)==0xffffffffu);
    assert(amethyst_tlmm_ctl(1,18,0,0)==0xffffffffu);
    uint32_t a[3],v[3];
    amethyst_rail_commands(0x40000,AmethystAvddMv,a,v);
    assert(a[0]==0x40008 && v[0]==7 && a[1]==0x40000 && v[1]==3224 && a[2]==0x40004 && v[2]==1);
    assert(AmethystIovddMv==1800 && AmethystAvddMv<=3300);
    // touch 2b: the exact values Android's overlay fixes (fragment@17 L13B min=max 0x3131c0, fragment@18 L23B min=max 0x1b7740 uV).
    assert(AmethystAvddMv*1000u==0x3131c0u && AmethystIovddMv*1000u==0x1b7740u);
    // Each rail gets exactly mode 7 (HPM), its millivolts and enable 1: never 0, never another register.
    const uint32_t rails[2][2]={{0x42900,AmethystIovddMv},{0x41f00,AmethystAvddMv}};
    for(unsigned r=0;r<2;++r) {
        amethyst_rail_commands(rails[r][0],rails[r][1],a,v);
        assert(a[0]==rails[r][0]+8 && v[0]==7);
        assert(a[1]==rails[r][0] && v[1]==rails[r][1]);
        assert(a[2]==rails[r][0]+4 && v[2]==1);
    }
    // Pin values against Android's active states (fragment@16) and upstream V12's read-back (rst 2c0, spi 84/44/44/84).
    assert(amethyst_reset_ctl==0x2c0u);
    assert(amethyst_spi_pins[0].ctl==0x84u && amethyst_spi_pins[1].ctl==0x44u &&
           amethyst_spi_pins[2].ctl==0x44u && amethyst_spi_pins[3].ctl==0x84u);
    assert(AmethystPinReset==87 && AmethystPinIrq==70 && AmethystTlmmBase==0xf100000 && AmethystTlmmStride==0x1000);
    assert(AmethystIovddSettleMs==3 && AmethystAvddSettleMs==15 && AmethystResetSettleMs==4 && AmethystFirmwareBootMs==100);
    puts("check-touch-power: ok");
    return 0;
}
