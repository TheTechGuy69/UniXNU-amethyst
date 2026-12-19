// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// H1b (PLAN-h1.md): one lock for every SPMI command of this kernel (these reads and AmethystSpmiWrite.h's writes; buttons and Wi-Fi).
// Run A: a button poll and a Wi-Fi read issued at the same moment both came back dropped (status 0x09). The lock is held from the
// command store to the last status poll; a waiter polls with its own delay callback at most AMETHYST_SPMI_LOCK_POLLS times, then gives
// up with -16 having issued no command. One weak definition shared by every object that includes this header.
#define AMETHYST_SPMI_LOCK_POLLS 20000u
__attribute__((weak)) uint32_t amethyst_spmi_busy;
static inline int amethyst_spmi_lock(void *ctx, void (*delay)(void *)) {
    for (unsigned i = 0; i < AMETHYST_SPMI_LOCK_POLLS; ++i) {
        if (!__atomic_exchange_n(&amethyst_spmi_busy, 1u, __ATOMIC_ACQUIRE)) return 0;
        delay(ctx);
    }
    return -16;
}
static inline void amethyst_spmi_unlock(void) {__atomic_store_n(&amethyst_spmi_busy, 0u, __ATOMIC_RELEASE);}
// v7 observer, EE0, one EXT_READL byte. The caller supplies mapped MMIO callbacks; the command runs under the shared lock above.
// No PMIC write command is exposed.
static inline int amethyst_spmi_read8(void *ctx,
    uint32_t (*read)(void *,unsigned),void (*write)(void *,unsigned,uint32_t),
    void (*delay)(void *),unsigned apid,unsigned reg,uint8_t *value,uint32_t *status) {
    if(!read || !write || !delay || !value || !status || apid>=1024 || reg>255)return -22;
    unsigned channel=apid*0x20;
    *status=0;
    if(amethyst_spmi_lock(ctx,delay))return -16;   // busy: no command issued
    int rc=-110;
    write(ctx,channel,(1u<<27)|(reg<<4));
    for(unsigned i=0;i<1000;++i) {
        *status=read(ctx,channel+8);
        if(*status&1) {
            if(*status&14) {rc=-5;break;}
            *value=(uint8_t)read(ctx,channel+0x18);
            rc=0;break;
        }
        delay(ctx);
    }
    amethyst_spmi_unlock();
    return rc;
}
