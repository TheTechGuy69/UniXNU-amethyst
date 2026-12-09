// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AmethystTouchLoopbackStage.h"
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include "AmethystTouchPreset.h"
#include "AmethystTouchClock.h"
#include "AmethystTouchDfs.h"
#include "AmethystTouchDma.h"
#include "AmethystTouchRoute.h"
#include "AmethystTouchEvidence.h"

extern "C" {
volatile int amethyst_touch_2a_verdict;
void snapshotLog(const char *format,...);
#include "GeniSpi.h"
#include "AmethystTouchLoopback.h"
int amethyst_touch_dma_prepare(uint8_t **,uint8_t **,uint64_t *);
int amethyst_touch_dma_bind(struct geni_spi *);
int amethyst_touch_dma_claim(void);
int amethyst_touch_dma_idle(void);
int amethyst_touch_dma_visibility_probe(void);
int amethyst_touch_dma_state(void);
int amethyst_touch_dma_refusal_reason(void);
int amethyst_touch_dma_prepare_count(void);
int amethyst_touch_goodix_stage(struct geni_spi *spi);
}

namespace {
constexpr uint32_t kSe0=0xa80000;
constexpr uint32_t kQupWrapper=0xac0000;
constexpr uint32_t kStatusPage=0x123000;
constexpr uint32_t kAlternativeStatusPage=0x118000;
constexpr uint32_t kQup0Vote=0x152008;
constexpr uint64_t kSmmu=0x15000000;
constexpr unsigned kSmmuBytes=0xd0000;
constexpr unsigned kMaxVoteWait=2000;

uint32_t load32(uintptr_t address) {
    uint32_t value;
    __asm__ volatile("ldr %w0, [%1]" : "=r"(value) : "r"(address) : "memory");
    return value;
}
void store32(uintptr_t address,uint32_t value) {
    __asm__ volatile("str %w0, [%1]\n\tdsb sy" :: "r"(value),"r"(address) : "memory");
}
IOMemoryMap *mapMemory(uint64_t address,uint64_t bytes,IOOptionBits options) {
    IODeviceMemory *memory=IODeviceMemory::withRange(address,bytes);
    if(!memory)return nullptr;
    IOMemoryMap *result=memory->map(options);
    memory->release();
    return result;
}
void seDelay(void *,unsigned microseconds) {
    IODelay(microseconds);
}
// Only the caller's own local structures are handed to the engine callbacks.
struct Se {
    uintptr_t base;
    static uint32_t read(void *context,uint32_t offset) {
        return load32(static_cast<Se *>(context)->base+offset);
    }
    static void write(void *context,uint32_t offset,uint32_t value) {
        store32(static_cast<Se *>(context)->base+offset,value);
    }
};
struct Wrapper {
    uintptr_t base;
    static uint32_t read(void *context,uint32_t offset) {
        return load32(static_cast<Wrapper *>(context)->base+offset);
    }
    static void write(void *,uint32_t,uint32_t) {}
};
// Additive vote left in place; a failed vote never clears a shared clock.
bool vote(uint32_t &before,uint32_t &after) {
    IOMemoryMap *registers=mapMemory(kQup0Vote&~4095u,4096,kIOMapInhibitCache);
    if(!registers)return false;
    uintptr_t base=registers->getVirtualAddress();
    bool valid=base && registers->getLength()>=4096;
    if(valid) {
        before=load32(base+(kQup0Vote&4095));
        uint32_t value=amethyst_qup0_vote(before);
        store32(base+(kQup0Vote&4095),value);
        after=load32(base+(kQup0Vote&4095));
        valid=(after&AmethystQup0VoteMask)==AmethystQup0VoteMask;
    }
    registers->release();
    return valid;
}
// touch stage 2a: read-only SMMU evidence and DMA canaries (AmethystTouchEvidence.h, host test check-touch-evidence.c).
typedef AmethystSmmuEvidence SmmuEvidence;
bool smmuEvidence(void *smmuContext,unsigned touchSlot,SmmuEvidence &e) {
    return amethyst_smmu_evidence(Se::read,smmuContext,touchSlot,kSmmuBytes,&e);
}
void logEvidence(const char *when,const SmmuEvidence &e) {
    snapshotLog("AmethystTouch: smmu %s ufs slot=%u smr=%08x s2cr=%08x bank=%u sctlr=%08x cbar=%08x cba2r=%08x\n",
        when,e.ufsSlot,e.ufsSmr,e.ufsS2cr,e.bank,e.sctlr,e.cbar,e.cba2r);
    snapshotLog("AmethystTouch: smmu %s touch smr=%08x s2cr=%08x gfsr=%08x gfsynr0=%08x\n",
        when,e.touchSmr,e.touchS2cr,e.gfsr,e.gfsynr0);
}
constexpr uint8_t kRxCanary=0xa5,kTxCanary=0x3c;
// The verdict amethyst-home-touch-gate reads: 0 pending (or the stage never ran), 1 PASS, -n the step that stopped it.
// Published once, when the stage returns by any path.
struct Verdict {
    int step=1;bool pass=false;
    ~Verdict() {
        __atomic_store_n(&amethyst_touch_2a_verdict,pass?1:-step,__ATOMIC_RELEASE);
        snapshotLog("AmethystTouch: 2a verdict=%d\n",pass?1:-step);
    }
};
// Reads the divider back so the log records what the engine clocks, not only
// what was requested.
extern "C" { uint32_t amethyst_touch_source_hz; }
bool qualifyClock(struct geni_spi *spi,uint32_t sourceHz,uint32_t &sclkHz,uint32_t &divider) {
    uint32_t version=spi->wrapper.rd(spi->wrapper.ctx,QUPV3_HW_VER_REG);
    snapshotLog("AmethystTouch: clock wrapper=%08x oversampling=%u source=%u\n",
        version,spi->oversampling,sourceHz);
    if(version==0xffffffffu || !sourceHz)return false;
    int status=geni_spi_set_clock(spi,960000,sourceHz,0);
    snapshotLog("AmethystTouch: clock setup rc=%d\n",status);
    if(status)return false;
    uint32_t cfg=spi->se.rd(spi->se.ctx,GENI_SER_M_CLK_CFG);
    uint32_t selector=spi->se.rd(spi->se.ctx,SE_GENI_CLK_SEL);
    uint32_t cpha=spi->se.rd(spi->se.ctx,SE_SPI_CPHA);
    uint32_t cpol=spi->se.rd(spi->se.ctx,SE_SPI_CPOL);
    snapshotLog("AmethystTouch: clock cfg=%08x sel=%08x cpha=%08x cpol=%08x\n",
        cfg,selector,cpha,cpol);
    divider=(cfg>>GENI_CLK_DIV_SHIFT)&0xfffu;
    if(!(cfg&GENI_SER_CLK_EN) || !divider || selector!=0 || cpha || cpol)
        return false;
    sclkHz=sourceHz/(divider*spi->oversampling);
    return true;
}
}
extern "C" void amethyst_touch_loopback_stage(void);
// Opt-in DMA-only internal loopback. Installs the verified stream route, runs a
// single 16-byte loopback and returns the buffers to prepared only when the
// engine is proven idle. Touch reset, regulators and chip commands are not used.
// touch stage 3: what the frame worker's periodic health check compares against. Set once, after a clean 2a commit; read only after.
namespace {
struct Health {
    bool armed=false;
    Se *se=nullptr,*smmu=nullptr;
    struct geni_spi *spi=nullptr;
    uint8_t *tx=nullptr,*rx=nullptr;
    unsigned touchSlot=0,used=0;
    SmmuEvidence before{};
} health;
}
extern "C" void amethyst_touch_loopback_stage(void) {
    unsigned enabled=0;
    if(!amethyst_touch_arg("amethyst-touch-loopback",&enabled) ||
        enabled!=1)return;
    static bool started=false;
    if(__atomic_exchange_n(&started,true,__ATOMIC_ACQ_REL))return;
    Verdict verdict;
    uint32_t before=0,after=0;
    if(!vote(before,after)) {
        snapshotLog("AmethystTouch: loopback stopped: clock vote before=%08x after=%08x\n",before,after);
        return;
    }
    verdict.step=2;
    IOMemoryMap *maps[2]={mapMemory(kStatusPage,4096,0),mapMemory(kAlternativeStatusPage,4096,0)};
    if(!maps[0] || !maps[1] || !maps[0]->getVirtualAddress() ||
        !maps[1]->getVirtualAddress()) {
        snapshotLog("AmethystTouch: loopback stopped: status mapping failed\n");
        if(maps[0])maps[0]->release();
        if(maps[1])maps[1]->release();
        return;
    }
    const uint32_t offsets[5]={0x23018,0x23008,0x23000,0x23004,0x18004};
    unsigned attempt=0;
    for(;attempt<kMaxVoteWait;++attempt) {
        uint32_t clocks[5];
        for(unsigned i=0;i<5;++i)
            clocks[i]=load32((i==4?maps[1]:maps[0])->getVirtualAddress()+
                (offsets[i]&4095));
        if(amethyst_qup0_running(clocks))break;
        IODelay(10);
    }
    // SE0 RCG DFS level 0 (selector 0) gives the source rate actually programmed.
    const uintptr_t rcg=maps[1]->getVirtualAddress()+(AmethystGccS0Rcg&4095);
    const uint32_t dfsr=load32(rcg+AmethystDfsrOffset);
    const uint32_t perf0=load32(rcg+AmethystDfsPerfOffset);
    const uint32_t m0=load32(rcg+AmethystDfsMOffset);
    const uint32_t n0=load32(rcg+AmethystDfsNOffset);
    const uint32_t sourceHz=amethyst_dfs_level0_hz(dfsr,perf0,m0,n0);
    maps[0]->release();maps[1]->release();
    snapshotLog("AmethystTouch: dfs dfsr=%08x l0 cfg=%08x m=%08x n=%08x hz=%u\n",
        dfsr,perf0,m0,n0,sourceHz);
    snapshotLog("AmethystTouch: loopback vote %08x->%08x wait=%u max=%u\n",
        before,after,attempt,kMaxVoteWait);
    verdict.step=3;
    if(attempt==kMaxVoteWait)return;
    verdict.step=4;
    IOMemoryMap *se=mapMemory(kSe0,0x4000,kIOMapInhibitCache);
    IOMemoryMap *wrapper=mapMemory(kQupWrapper,4096,kIOMapInhibitCache);
    IOMemoryMap *smmu=mapMemory(kSmmu,kSmmuBytes,kIOMapInhibitCache);
    if(!se || !wrapper || !smmu || !se->getVirtualAddress() ||
        !wrapper->getVirtualAddress() || !smmu->getVirtualAddress()) {
        snapshotLog("AmethystTouch: loopback stopped: engine/SMMU mapping failed\n");
        if(se)se->release();
        if(wrapper)wrapper->release();
        if(smmu)smmu->release();
        return;
    }
    // Static: the touch event poller (amethyst-touch-events) keeps using the engine after this returns.
    static Se seContext;seContext.base=se->getVirtualAddress();
    static Se smmuContext;smmuContext.base=smmu->getVirtualAddress();
    static Wrapper wrapperContext;wrapperContext.base=wrapper->getVirtualAddress();
    verdict.step=5;
    if(Se::read(&seContext,SE_GENI_STATUS)&GENI_STATUS_M_ACTIVE) {
        snapshotLog("AmethystTouch: loopback skipped: engine already active\n");
        se->release();wrapper->release();smmu->release();
        return;
    }
    static struct geni_spi spi;memset(&spi,0,sizeof spi);
    spi.se.ctx=&seContext;spi.se.rd=Se::read;spi.se.wr=Se::write;spi.se.delay_us=seDelay;
    spi.wrapper.ctx=&wrapperContext;spi.wrapper.rd=Wrapper::read;spi.wrapper.wr=Wrapper::write;
    spi.poll_limit=200000;spi.poll_only=1;
    // Read-only identity first: the survey values must still hold before any write.
    verdict.step=6;
    int status=geni_spi_read_info(&spi);
    snapshotLog("AmethystTouch: loopback identity info=%d proto=%u fifo=%d fw=%08x hw=%08x\n",
        status,spi.info.protocol,spi.info.fifo_disabled,spi.info.fw_revision,spi.info.hw_param0);
    if(status || spi.info.protocol!=GENI_PROTO_SPI || spi.info.fifo_disabled!=1) {
        snapshotLog("AmethystTouch: loopback stopped: identity mismatch\n");
        return;
    }
    verdict.step=7;
    uint8_t *tx=nullptr,*rx=nullptr;uint64_t dma=0;
    status=amethyst_touch_dma_prepare(&tx,&rx,&dma);
    if(!status)status=amethyst_touch_dma_bind(&spi);
    snapshotLog("AmethystTouch: loopback DMA prepare/bind=%d tx=%llx state=%d calls=%d refusal=%d\n",
        status,(unsigned long long)dma,amethyst_touch_dma_state(),
        amethyst_touch_dma_prepare_count(),amethyst_touch_dma_refusal_reason());
    if(status) {
        snapshotLog("AmethystTouch: loopback stopped: buffers unavailable\n");
        return;
    }
    verdict.step=8;
    AmethystTouchRoute plan=amethyst_touch_route(Se::read,&smmuContext,dma,AmethystTouchDmaBytes);
    snapshotLog("AmethystTouch: loopback route valid=%d slot=%u bank=%u reuse=%d\n",
        plan.valid,plan.slot,plan.bank,plan.reuse);
    if(!plan.valid) {
        snapshotLog("AmethystTouch: loopback route refused; no mapping written\n");
        return;
    }
    verdict.step=9;
    if(amethyst_touch_dma_claim()) {
        snapshotLog("AmethystTouch: loopback stopped: buffers already in use\n");
        return;
    }
    verdict.step=10;
    status=amethyst_touch_dma_visibility_probe();
    snapshotLog("AmethystTouch: loopback cache visibility=%d\n",status);
    if(status) {
        snapshotLog("AmethystTouch: loopback skipped: DMA memory not coherently visible\n");
        return;
    }
    verdict.step=11;
    SmmuEvidence smmuBefore,smmuAfter;
    if(!smmuEvidence(&smmuContext,plan.slot,smmuBefore)) {
        snapshotLog("AmethystTouch: loopback stopped: SMMU evidence unreadable; no mapping written\n");
        return;
    }
    logEvidence("before",smmuBefore);
    verdict.step=12;
    status=amethyst_touch_route_commit(Se::read,Se::write,&smmuContext,&plan,dma,AmethystTouchDmaBytes);
    snapshotLog("AmethystTouch: loopback route commit=%d\n",status);
    const bool afterRead=smmuEvidence(&smmuContext,plan.slot,smmuAfter);
    if(afterRead)logEvidence("after",smmuAfter);
    if(status) {
        snapshotLog("AmethystTouch: loopback stopped: route not published; no DMA\n");
        return;
    }
    verdict.step=13;
    if(!afterRead || !amethyst_smmu_commit_clean(&smmuBefore,&smmuAfter)) {
        snapshotLog("AmethystTouch: loopback stopped: SMMU state after commit differs; no DMA\n");
        return;
    }
    health.se=&seContext;health.smmu=&smmuContext;health.spi=&spi;health.tx=tx;health.rx=rx;
    health.touchSlot=plan.slot;health.before=smmuBefore;
    verdict.step=14;
    spi.use_dma=1;
    status=geni_spi_init(&spi);
    snapshotLog("AmethystTouch: loopback init rc=%d\n",status);
    uint32_t divider=0,sclkHz=0;
    if(status)return;
    verdict.step=15;
    if(!status && !qualifyClock(&spi,sourceHz,sclkHz,divider)) {
        snapshotLog("AmethystTouch: loopback stopped: clock source unqualified; buffers quarantined\n");
        return;
    }
    if(!status)amethyst_touch_source_hz=sourceHz;   // the Goodix stage raises the bus clock from it
    if(!status)snapshotLog("AmethystTouch: loopback clock div=%u sclk=%u request=960000\n",divider,sclkHz);
    verdict.step=16;
    if(!status)status=geni_spi_setup(&spi,0,0);
    if(status)return;
    // Canaries past the 16 transferred bytes of each retained half (the driver itself fills RX[0,16) with 0x5a before the transfer).
    for(unsigned i=16;i<AmethystTouchDmaHalf;++i){tx[i]=kTxCanary;rx[i]=kRxCanary;}
    spi.dma.clean(spi.dma.ctx,tx,AmethystTouchDmaHalf);
    spi.dma.clean_inval(spi.dma.ctx,rx,AmethystTouchDmaHalf);
    verdict.step=17;
    AmethystLoopbackResult result;memset(&result,0,sizeof result);
    if(!status)status=amethyst_touch_loopback(&spi,&result);
    snapshotLog("AmethystTouch: loopback rc=%d pre=%d idle=%d txb=%u rxb=%u\n",
        status,result.transferStatus,result.idle,result.txBytes,result.rxBytes);
    snapshotLog("AmethystTouch: loopback match=%d st=%08x data=%02x%02x%02x%02x\n",
        result.matched,result.status,result.received[0],result.received[1],
        result.received[2],result.received[3]);
    // The engine's DMA pointers still hold what was programmed: they must be the retained halves' physical addresses.
    const uint64_t txPtr=(uint64_t)Se::read(&seContext,SE_DMA_TX_PTR_L)|((uint64_t)Se::read(&seContext,SE_DMA_TX_PTR_H)<<32);
    const uint64_t rxPtr=(uint64_t)Se::read(&seContext,SE_DMA_RX_PTR_L)|((uint64_t)Se::read(&seContext,SE_DMA_RX_PTR_H)<<32);
    spi.dma.inval(spi.dma.ctx,rx,AmethystTouchDmaHalf);
    const bool rxCanary=amethyst_canary_intact(rx,16,AmethystTouchDmaHalf,kRxCanary),txCanary=amethyst_canary_intact(tx,16,AmethystTouchDmaHalf,kTxCanary);
    const uint32_t gfsrEnd=Se::read(&smmuContext,0x48);
    snapshotLog("AmethystTouch: loopback dma tx=%llx/%llx rx=%llx/%llx canary rx=%d tx=%d gfsr=%08x\n",
        (unsigned long long)txPtr,(unsigned long long)spi.dma.tx_phys,(unsigned long long)rxPtr,(unsigned long long)spi.dma.rx_phys,
        rxCanary,txCanary,gfsrEnd);
    if(status || !result.idle || result.transferStatus)verdict.step=17;
    else if(!result.matched || result.txBytes!=16 || result.rxBytes!=16)verdict.step=18;
    else if(txPtr!=spi.dma.tx_phys || rxPtr!=spi.dma.rx_phys)verdict.step=19;
    else if(!rxCanary || !txCanary)verdict.step=20;
    else if(gfsrEnd!=smmuBefore.gfsr)verdict.step=21;
    else verdict.step=22;
    if(result.idle && !result.transferStatus) {
        const int released=amethyst_touch_dma_idle();
        snapshotLog("AmethystTouch: loopback buffers released=%d\n",released);
        if(verdict.step==22 && !released)verdict.pass=true;
        // Opt-in controller bring-up only after a passing loopback.
        if(result.matched && amethyst_touch_goodix_stage(&spi))
            return; // Engine uncertain: retain mappings and buffers.
    } else {
        snapshotLog("AmethystTouch: loopback buffers quarantined; no retry this boot\n");
        return; // Retain mappings as well as buffers on an uncertain stop.
    }
    se->release();wrapper->release();smmu->release();
}

// touch stage 3 (amethyst-touch-events=2): the frame worker arms the tail canaries once, before its first transfer, with the largest
// transfer it will make (`used` bytes of each retained half), then calls the health check every 256 frames. Both are CPU stores to
// our own retained buffers and reads of SE0/SMMU only: no device register is written here.
extern "C" int amethyst_touch_dma_canary_arm(unsigned used);
extern "C" int amethyst_touch_dma_canary_arm(unsigned used) {
    if(!health.spi || !health.tx || !health.rx || !used || used>=AmethystTouchDmaHalf)return -22;
    for(unsigned i=used;i<AmethystTouchDmaHalf;++i){health.tx[i]=kTxCanary;health.rx[i]=kRxCanary;}
    health.spi->dma.clean(health.spi->dma.ctx,health.tx,AmethystTouchDmaHalf);
    health.spi->dma.clean_inval(health.spi->dma.ctx,health.rx,AmethystTouchDmaHalf);
    health.used=used;health.armed=true;
    return 0;
}
// 0 healthy; -1 not armed, -2/-3 TX/RX DMA pointer, -4/-5 RX/TX tail canary, -6 SMMU unreadable, -7 SMMU changed since 2a,
// -8 last RX length (`expected`, 0 = skip).
extern "C" int amethyst_touch_dma_health(unsigned expected);
extern "C" int amethyst_touch_dma_health(unsigned expected) {
    if(!health.armed)return -1;
    const uint64_t txPtr=(uint64_t)Se::read(health.se,SE_DMA_TX_PTR_L)|((uint64_t)Se::read(health.se,SE_DMA_TX_PTR_H)<<32);
    const uint64_t rxPtr=(uint64_t)Se::read(health.se,SE_DMA_RX_PTR_L)|((uint64_t)Se::read(health.se,SE_DMA_RX_PTR_H)<<32);
    if(txPtr!=health.spi->dma.tx_phys)return -2;
    if(rxPtr!=health.spi->dma.rx_phys)return -3;
    health.spi->dma.inval(health.spi->dma.ctx,health.rx,AmethystTouchDmaHalf);
    if(!amethyst_canary_intact(health.rx,health.used,AmethystTouchDmaHalf,kRxCanary))return -4;
    if(!amethyst_canary_intact(health.tx,health.used,AmethystTouchDmaHalf,kTxCanary))return -5;
    SmmuEvidence now;
    if(!smmuEvidence(health.smmu,health.touchSlot,now))return -6;
    if(!amethyst_smmu_commit_clean(&health.before,&now))return -7;
    if(expected && health.spi->last_rx_in!=expected)return -8;
    return 0;
}
