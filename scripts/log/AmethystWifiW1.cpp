// SPDX-License-Identifier: BSD-2-Clause-Patent
// Wi-Fi W1 (amethyst-wifi=4, PLAN-wifi.md sections 29-30): start the WPSS (PAS 6), see it ready, open GLINK IPCRTR + QRTR and log the
// services it announces (WLFW = 69). Called by AmethystWifiW0.cpp after the W0b survey ("w0b done"), on the W0 thread, once.
// Order, gates and stop rule: AmethystWifiW1.h (aw1_run). Owner decisions W1-1..5: the sleep clock stays set, doorbells are polled every
// 1 ms (no interrupt attached), the firmware is read once from image/qca6750 with no retries, a 60 s watch follows ready, the proxy votes
// stay on after ready. Nothing is undone, retried or shut down: there is no PAS shutdown here (the SCM table in AmethystWifiW1.h holds
// init_image, mem_setup and auth_and_reset for PAS 6 only).
// Sources: filipnavara/UniXNU-asteroids 699a7b7 package/WpssProbe.cpp (start, startGlink, wlanEnable, serviceSmp2p, serviceGlink,
// channelState/Receive), AdspProbe.cpp (lockSmem/allocItem, item, readCrashReason, qmp, voteResources, scm, cleanToPoc,
// authenticateHeader, loadSegments) with the shutdown calls and the retry loops left out, and the interrupt handlers replaced by polling.
// W2 (amethyst-wifi=5, PLAN-wifi.md 32-33): amethyst_wifi_w2_run below runs W1's steps 0..15, then the supplies (VRM votes through the
// same TCS 1, S1J through W0's SPMI hook), the WLFW QMI handshake to FW_READY (AmethystWifiW2.h) and the servicing loop for the boot.
// The RSC store gate (rscStore) also checks every TCS 1 command slot against an (address, value) table: W1's ARC pairs, W2's VRM pairs.
// Store sites (object proof in build-gpu-w1.py): tlmmStore, ipccStore, rscStore, mutexStore, the carveout copy, and the SMEM / AOSS
// message RAM writes inside QcomSmem.c, QcomSmp2p.c, QcomGlink.c, QcomQmp.c. The SMC is sheng_smc_call (AmethystSmc.c), reached only
// from scmCall with x0 taken from aw1_scm_fn.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/clock.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
extern "C" {
#include "QcomGlink.h"
#include "QcomMdt.h"
#include "QcomQmp.h"
#include "QcomQrtr.h"
#include "QcomScm.h"
#include "QcomSmem.h"
#include "QcomSmp2p.h"
}
#include "QcomRpmh.h"
#include "AmethystWifiW0.h"
#include "AmethystWifiW1.h"
#include "AmethystWifiW1Glue.h"
#include "AmethystWifiW2.h"
#include "AmethystWifiW3.h"

extern "C" void sheng_smc_call(uint64_t r[8]);   // AmethystSmc.c
extern unsigned long gPhysBase, gPhysSize;       // osfmk/mach/arm/vm_param.h
extern "C" int pmap_valid_address(uint64_t physical);   // XNU: is this page managed memory (the zap's gate, AmethystGpuCxProbe.cpp)

namespace {
// ---- windows
struct Win {
    IOMemoryMap *map = nullptr; uintptr_t va = 0;
    bool open(uint64_t pa, uint64_t bytes, IOOptionBits extra) {
        IODeviceMemory *m = IODeviceMemory::withRange(pa, bytes);
        if (!m) return false;
        map = m->map(kIOMapAnywhere | extra);
        m->release();
        va = map ? map->getVirtualAddress() : 0;
        return va && map->getLength() >= bytes;
    }
    void close() {if (map) map->release(); map = nullptr; va = 0;}
};
Win gSmemW, gMutexW, gIpccW, gAossW, gRscW, gTlmmW;
uint32_t gReads, gStores;
uint32_t ld(uintptr_t a) {uint32_t v; __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(a) : "memory"); ++gReads; return v;}
inline void st(uintptr_t a, uint32_t v) {__asm__ volatile("str %w0, [%1]\n\tdsb sy" :: "r"(v), "r"(a) : "memory"); ++gStores;}

QcomRscLayout gLayout;
Aw2CmdGate gGate;   // the TCS 1 command (address, value) pairs allowed: ARC (W1), VRM (W2), the CPR smpb3 vote once accepted
// Store sites: each checks its window's rule (AmethystWifiW1.h) before the store; a refused store is counted and logged once.
uint32_t gRefused;
__attribute__((noinline)) void tlmmStore(uint32_t off, uint32_t v) {if (!aw1_tlmm_store_ok(off)) {++gRefused; return;} st(gTlmmW.va + off, v);}
__attribute__((noinline)) void ipccStore(uint32_t off, uint32_t v) {
    if (!aw1_ipcc_store_ok(off) || (off != QCOM_IPCC_RECV_CLEAR && !aw1_ring_ok(v >> 16, v & 0xffff))) {++gRefused; return;}
    st(gIpccW.va + off, v);
}
__attribute__((noinline)) void rscStore(uint32_t off, uint32_t v) {
    const uint32_t lo = AW1_RSC_TCS_OFFSET + gLayout.tcs_stride * AW1_TCS;
    const int cmd = off >= lo && off < lo + gLayout.tcs_stride ?
        aw2_cmd_store_ok(&gGate, off - lo, v, gLayout.cmd_msgid, gLayout.cmd_addr, gLayout.cmd_data, gLayout.cmd_stride) : -1;
    if (!cmd || !aw1_rsc_store_ok(off, v, gLayout.tcs_stride, gLayout.irq_clear)) {++gRefused; return;}
    st(gRscW.va + off, v);
}
__attribute__((noinline)) void mutexStore(uint32_t v) {if (v > 1) {++gRefused; return;} st(gMutexW.va, v);}

void ring(uint32_t client, uint32_t signal) {ipccStore(QCOM_IPCC_SEND, qcom_ipcc_id(client, signal));}
void kickAop(void *) {ring(QCOM_IPCC_CLIENT_AOP, QCOM_IPCC_SIGNAL_GLINK_QMP);}
void kickGlink(void *) {ring(AW1_IPCC_CLIENT_WPSS, AW1_SIGNAL_GLINK);}
void kickSmp2p() {ring(AW1_IPCC_CLIENT_WPSS, AW1_SIGNAL_SMP2P);}

uint64_t msSince(uint64_t t) {uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time() - t, &ns); return ns / 1000000ull;}

// ---- SMEM (asteroids AdspProbe.cpp lockSmem/allocItem/item), under TCSR mutex 3
QcomSmem gSmem;
QcomSmemPartition gPart;
bool lockSmem() {
    for (unsigned i = 0; i < 1000; ++i) {
        mutexStore(1);
        if (ld(gMutexW.va) == 1) return true;
        IODelay(10);
    }
    return false;
}
void unlockSmem() {mutexStore(0);}
int allocItem(uint16_t id, uint32_t size) {
    if (!lockSmem()) return -16;
    const int rc = qcom_smem_alloc(&gSmem, &gPart, id, size);
    unlockSmem();
    return rc == QcomSmemExists ? 0 : rc;
}
volatile uint8_t *item(uint16_t id, uint32_t *size) {
    uint32_t at = 0, bytes = 0;
    if (qcom_smem_find(&gSmem, &gPart, id, &at, &bytes)) return nullptr;
    if (size) *size = bytes;
    return reinterpret_cast<volatile uint8_t *>(gSmemW.va) + at;
}
// The crash reason (asteroids readCrashReason): item 626 in the APPS-WPSS partition, else the global one. Read-only.
void crashReason(void *) {
    QcomSmemPartition p;
    uint32_t at = 0, size = 0;
    const bool shared = !qcom_smem_partition(&gSmem, QCOM_SMEM_HOST_APPS, AW1_REMOTE_PID, &p) && !qcom_smem_find(&gSmem, &p, AW1_ITEM_CRASH, &at, &size) && size;
    if (!shared && (qcom_smem_partition(&gSmem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &p) ||
                    qcom_smem_find(&gSmem, &p, AW1_ITEM_CRASH, &at, &size) || !size)) {
        IOLog("AMETHYST WIFI: w1 crash reason: none (item %u absent)\n", AW1_ITEM_CRASH);
        return;
    }
    char text[100]; size_t n = 0;
    const volatile uint8_t *s = reinterpret_cast<volatile uint8_t *>(gSmemW.va) + at;
    for (; n < sizeof text - 1 && n < size; ++n) {const char c = (char)s[n]; if (!c) break; text[n] = c >= 32 && c < 127 ? c : '.';}
    text[n] = 0;
    IOLog("AMETHYST WIFI: w1 crash reason (%s, %u bytes): %s\n", shared ? "apps-wpss" : "global", size, n ? text : "(empty)");
}

// ---- the poll loop (W1-2: every 1 ms; no interrupt attached)
QcomSmp2p gP2p;
bool gP2pOn;
uint32_t gSlave, gDoorbells, gSlaveChanges;
QcomGlink gGlink;
QcomGlinkChannel *gChan;
bool gGlinkOn;
uint8_t *gIntents;
constexpr uint32_t kIntentSize = 0x4400, kIntents = 6;
QcomQrtr gQrtr;
struct Packet {uint32_t length; uint8_t data[256];};
Packet gQueue[8];
unsigned gHead, gCount, gDropped;
int routerSend(void *, const uint8_t *packet, uint32_t length) {
    if (!length || length > sizeof gQueue[0].data || gCount >= 8) {++gDropped; return -1;}
    Packet &p = gQueue[(gHead + gCount) % 8];
    memcpy(p.data, packet, length); p.length = length; ++gCount;
    return 0;
}
// W2: the QMI client's one outstanding request (up to a 6 KiB BDF segment), sent after the router's own packets.
struct ClientPacket {uint32_t length; uint8_t data[QCOM_QRTR_HEADER + AW2_MAX_MSG];};
ClientPacket gClient;
// ---- W3 (amethyst-wifi=6): the channel belongs to the module (it is the QRTR router); this thread only moves its packets
bool gW3;
void (*volatile gW3Rx)(const uint8_t *, uint32_t);   // set by the module thread (attach); called here, on this thread
void (*volatile gW3State)(int);
IOLock *gW3Lock;                     // gW3Tx and gW3Ops (the module thread queues, this thread sends)
Aw3Ring gW3Tx, gW3Backlog;           // backlog: channel packets before the module attached (this thread only)
struct Aw3Op {int entry; uint32_t mask, value;};
Aw3Op gW3Ops[16]; unsigned gW3OpCount; uint32_t gW3OpsDone, gW3OpsRefused;
uint32_t gW3RxPackets, gW3TxPackets, gW3TxStalls, gW3BacklogReplayed;
void w3Replay() {
    Aw3Packet k;
    while (gW3Rx && aw3_ring_pop(&gW3Backlog, &k)) {gW3Rx(k.data, k.length); IOFreeData(k.data, k.length); ++gW3BacklogReplayed;}
}
void w3Forward(const uint8_t *data, uint32_t length) {
    ++gW3RxPackets;
    if (gW3Rx) {w3Replay(); gW3Rx(data, length); return;}
    uint8_t *copy = length ? static_cast<uint8_t *>(IOMallocData(length)) : nullptr;
    if (!copy) {++gW3Backlog.dropped; return;}
    memcpy(copy, data, length);
    if (aw3_ring_push(&gW3Backlog, copy, length)) IOFreeData(copy, length);
}
// The module's packets, in order; a GLINK send that does not fit now stays at the head for the next round.
void w3Pump() {
    if (!gW3Lock || !gChan || !gChan->up) return;
    for (unsigned n = 0; n < AW3_RING; ++n) {
        IOLockLock(gW3Lock);
        if (!gW3Tx.count) {IOLockUnlock(gW3Lock); return;}
        const Aw3Packet head = gW3Tx.slot[gW3Tx.head];
        IOLockUnlock(gW3Lock);
        if (qcom_glink_send(&gGlink, gChan, head.data, head.length) != QcomGlinkOk) {++gW3TxStalls; return;}
        IOLockLock(gW3Lock);
        Aw3Packet k; aw3_ring_pop(&gW3Tx, &k);
        IOLockUnlock(gW3Lock);
        IOFreeData(k.data, k.length);
        ++gW3TxPackets;
    }
}
void pump() {
    if (gW3) {w3Pump(); return;}
    while (gCount && gChan && gChan->up) {
        if (qcom_glink_send(&gGlink, gChan, gQueue[gHead].data, gQueue[gHead].length) != QcomGlinkOk) break;
        gHead = (gHead + 1) % 8; --gCount;
    }
    if (!gCount && gClient.length && gChan && gChan->up && qcom_glink_send(&gGlink, gChan, gClient.data, gClient.length) == QcomGlinkOk)
        gClient.length = 0;
}
void channelState(void *, QcomGlinkChannel *, int up) {
    if (gW3) {if (gW3State) gW3State(up); return;}   // W3: the module says hello itself
    if (!up) return;
    gQrtr.hello_sent = gQrtr.hello_received = 0;
    gQrtr.remote_count = 0;
    gQrtr.remote_node = QCOM_QRTR_NODE_BROADCAST;
    qcom_qrtr_start(&gQrtr);
}
bool clientReceive(const uint8_t *data, uint32_t length);   // W2, below
void channelReceive(void *, QcomGlinkChannel *, const uint8_t *data, uint32_t length) {
    if (gW3) {w3Forward(data, length); return;}
    if (clientReceive(data, length)) return;
    qcom_qrtr_receive(&gQrtr, data, length);
}

void service() {
    for (unsigned n = 0; n < 32; ++n) {
        const uint32_t id = ld(gIpccW.va + QCOM_IPCC_RECV_ID);
        if (id == QCOM_IPCC_NONE) break;
        ipccStore(QCOM_IPCC_RECV_CLEAR, id);
        ++gDoorbells;
    }
    if (gP2pOn) {
        if (!gP2p.in) if (volatile uint8_t *in = item(AW1_ITEM_IN, nullptr)) gP2p.in = reinterpret_cast<volatile uint32_t *>(in);
        if (gP2p.in) {
            uint32_t value = 0, changed = 0;
            if (qcom_smp2p_service(&gP2p, "slave-kernel", &value, &changed)) kickSmp2p();
            if (value != gSlave) {++gSlaveChanges; IOLog("AMETHYST WIFI: w1 slave-kernel %x -> %x\n", gSlave, value);}
            gSlave = value;
        }
    }
    if (gGlinkOn) {
        if (!gGlink.rx.data) {uint32_t size = 0; if (volatile uint8_t *rx = item(AW1_ITEM_GLINK_RX, &size)) qcom_glink_set_rx(&gGlink, rx, size);}
        qcom_glink_poll(&gGlink);
        pump();
    }
}
// Services every 1 ms until done() or ms pass (both a clock and a count bound). Returns done().
template <typename F> bool pollUntil(uint32_t ms, F done) {
    const uint64_t t = mach_absolute_time();
    for (uint32_t i = 0; i <= ms + 50; ++i) {
        service();
        if (done()) return true;
        if (msSince(t) >= ms) break;
        IOSleep(1);
    }
    return done();
}

// ---- SCM: x0 only from aw1_scm_fn (no PAS shutdown exists in that table)
struct ScmOut {int64_t x0; uint64_t x1; unsigned resumes, busy;};
int64_t gScm[AW1_SCM_COUNT] = {-1, -1, -1};
__attribute__((noinline)) ScmOut scmCall(unsigned call, uint64_t pas, uint64_t a1, uint64_t a2) {
    ScmOut o{-0x7fff, 0, 0, 0};
    if (!aw1_scm_allowed(call, pas)) {++gRefused; return o;}
    // QCOM_SCM_V2_EBUSY: the monitor's own protocol (try again after a pause), at most 20 times; INTERRUPTED: resume in the session.
    for (unsigned busy = 0; busy < 20; ++busy) {
        uint64_t fn = aw1_scm_fn[call], session = 0;
        for (;;) {
            uint64_t r[8] = {fn, aw1_scm_arginfo[call], pas, a1, a2, 0, session, 0};
            sheng_smc_call(r);
            o.x0 = (int64_t)r[0]; o.x1 = r[1];
            if (o.x0 != QCOM_SCM_INTERRUPTED || ++o.resumes > 100000) break;
            fn = QCOM_SCM_INTERRUPTED; session = r[6];
        }
        if (o.x0 != QCOM_SCM_V2_EBUSY) break;
        ++o.busy;
        IOSleep(30);
    }
    gScm[call] = o.x0;
    IOLog("AMETHYST WIFI: w1 scm %s(%u, %llx, %llx) x0=%llx x1=%llx resumes=%u busy=%u\n", call == AW1_SCM_INIT ? "init_image" : call == AW1_SCM_SETUP ? "mem_setup" :
          "auth_and_reset", (unsigned)pas, a1, a2, (unsigned long long)o.x0, o.x1, o.resumes, o.busy);
    return o;
}
bool scmOk(const ScmOut &o) {return o.x0 == 0 && o.x1 == 0;}

void cleanToPoc(const void *start, size_t length) {
    uint64_t ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    const uintptr_t line = static_cast<uintptr_t>(4) << ((ctr >> 16) & 15);
    for (uintptr_t a = reinterpret_cast<uintptr_t>(start) & ~(line - 1); a < reinterpret_cast<uintptr_t>(start) + length; a += line)
        __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

// ---- the run's state
const Aw1Hooks *gHooks;
Aw1Fw gFw;
QcomMdtImage gImg;   // static: a few KiB of segment table
uint64_t gMetaPa, gSpan;
uint32_t gMetaBytes, gLoadKiB, gReadyMs;
IOBufferMemoryDescriptor *gMeta;
QcomRpmhResource gCx, gMx;
uint32_t gCxIdx, gMxIdx;
bool gW2;                               // amethyst-wifi=5
QcomRpmhResource gRail[AW2_RAILS];      // smpb3, smpb1, smpb2 (W2)
QcomQmp gQmp;
uint64_t gReadyAt;

int pieceRead(void *c, unsigned piece, uint64_t offset, void *to, size_t length) {
    const Aw1Fw *f = static_cast<const Aw1Fw *>(c);
    if (piece >= f->count || piece >= AW1_MAX_PIECES || !f->piece[piece] || offset > f->size[piece] || length > f->size[piece] - offset) return -1;
    memcpy(to, f->piece[piece] + offset, length);
    return 0;
}
int imageRead(void *c, uint64_t offset, void *to, size_t length) {return qcom_mdt_split_read(&static_cast<Aw1Fw *>(c)->split, pieceRead, c, offset, to, length);}

// ---- steps
int sFirmware(void *) {
    const int rc = gHooks->firmware(&gFw);
    IOLog("AMETHYST WIFI: w1 firmware rc=%d pieces=%u files=%u hashed=%u bytes=%llu (image/qca6750, read once, pins checked before any PAS call)\n", rc,
          gFw.count, gFw.files, gFw.hashed, gFw.bytes);
    if (gFw.extra) IOLog("AMETHYST WIFI: w2 board files rc=%d files=%u hashed=%u bytes=%llu (every pinned bdwlan.b* + bdwlan.elf + regdb.bin, before any PAS call)\n", rc,
                         gFw.extra->count, gFw.extra->hashed, gFw.extra->bytes);
    return rc;
}
int sGates(void *) {
    // the range test, and XNU's own page test at the first, middle and last page (as the zap's gate)
    const int managed = pmap_valid_address(AW1_CARVEOUT) | pmap_valid_address(AW1_CARVEOUT + AW1_CARVEOUT_BYTES / 2) |
                        pmap_valid_address(AW1_CARVEOUT + AW1_CARVEOUT_BYTES - 0x1000);
    const bool carve = aw1_carveout_ok(AW1_CARVEOUT, AW1_CARVEOUT_BYTES, gPhysBase, gPhysSize) && !managed;
    IOLog("AMETHYST WIFI: w1 gates carveout %llx+%llx xnu %lx+%lx pmap_managed=%d %s\n", AW1_CARVEOUT, AW1_CARVEOUT_BYTES, gPhysBase, gPhysSize,
          managed, carve ? "outside XNU (ok)" : "OVERLAPS XNU-MANAGED MEMORY");
    if (!carve) return -1;
    if (!gSmemW.open(AW1_SMEM, AW1_SMEM_BYTES, kIOMapInhibitCache) || !gMutexW.open(AW1_MUTEX, 0x1000, kIOMapInhibitCache) ||
        !gIpccW.open(AW1_IPCC, 0x1000, kIOMapInhibitCache) || !gAossW.open(AW1_AOSS, 0x1000, kIOMapInhibitCache) ||
        !gRscW.open(AW1_RSC, 0x10000, kIOMapInhibitCache) || !gTlmmW.open(AW1_TLMM_PIN44, 0x1000, kIOMapInhibitCache)) {
        IOLog("AMETHYST WIFI: w1 gates window map failed\n");
        return -2;
    }
    gSmem = {reinterpret_cast<volatile uint8_t *>(gSmemW.va), AW1_SMEM_BYTES};
    if (qcom_smem_partition(&gSmem, QCOM_SMEM_HOST_APPS, AW1_REMOTE_PID, &gPart)) {IOLog("AMETHYST WIFI: w1 gates no APPS-WPSS partition\n"); return -3;}
    uint32_t slave = 0; int have = 0;
    if (volatile uint8_t *in = item(AW1_ITEM_IN, nullptr)) {
        QcomSmp2p view = {};
        view.in = reinterpret_cast<volatile uint32_t *>(in); view.local_pid = 0; view.remote_pid = AW1_REMOTE_PID;
        const int index = qcom_smp2p_check_in(view.in, 0, AW1_REMOTE_PID) ? -1 : qcom_smp2p_find_in(&view, "slave-kernel");
        if (index >= 0) {have = 1; slave = qcom_smp2p_in_value(&view, index);}
    }
    if (!aw1_not_running(have, slave)) {IOLog("AMETHYST WIFI: w1 gates the WPSS is running already (slave-kernel %x): left alone\n", slave); return -114;}
    // cmd-db: cx.lvl, mx.lvl and the index of level 384 (read-only copy)
    Win db;
    uint8_t *copy = static_cast<uint8_t *>(IOMallocData(AW0_CMD_DB_BYTES));
    int rc = copy && db.open(AW0_CMD_DB_BASE, AW0_CMD_DB_BYTES, kIOMapInhibitCache | kIOMapReadOnly) ? 0 : -12;
    if (!rc) {
        for (uint32_t i = 0; i < AW0_CMD_DB_BYTES / 4; ++i) {const uint32_t w = ld(db.va + 4 * i); memcpy(copy + 4 * i, &w, 4);}
        if (qcom_cmd_db_find(copy, AW0_CMD_DB_BYTES, "cx.lvl", &gCx) || qcom_cmd_db_find(copy, AW0_CMD_DB_BYTES, "mx.lvl", &gMx)) rc = -4;
        else if (qcom_rpmh_level_index(&gCx, AW1_LEVEL, &gCxIdx) || qcom_rpmh_level_index(&gMx, AW1_LEVEL, &gMxIdx)) rc = -5;
        for (unsigned i = 0; !rc && gW2 && i < AW2_RAILS; ++i)
            if (qcom_cmd_db_find(copy, AW0_CMD_DB_BYTES, aw2_rail_name[i], &gRail[i])) rc = -24;
    }
    // the TCS 1 command table: W1's two ARC votes; W2's three commands per rail (mode 7, the live.dtb minimum mV, enable)
    gGate = Aw2CmdGate{};
    if (!rc && (aw2_gate_add(&gGate, gCx.address, gCxIdx) || aw2_gate_add(&gGate, gMx.address, gMxIdx))) rc = -25;
    for (unsigned i = 0; !rc && gW2 && i < AW2_RAILS; ++i) {
        uint32_t a[3], v[3];
        aw2_rail_cmds(gRail[i].address, aw2_rail_mv[i], a, v);
        for (unsigned k = 0; k < 3; ++k) if (aw2_gate_add(&gGate, a[k], v[k])) rc = -25;
    }
    if (gW2) IOLog("AMETHYST WIFI: w2 gates rails smpb3=%x smpb1=%x smpb2=%x at %u/%u/%u mV (live.dtb minimums) gate=%u pairs rc=%d\n", gRail[0].address,
                   gRail[1].address, gRail[2].address, aw2_rail_mv[0], aw2_rail_mv[1], aw2_rail_mv[2], gGate.count, rc);
    db.close();
    if (copy) IOFreeData(copy, AW0_CMD_DB_BYTES);
    IOLog("AMETHYST WIFI: w1 gates partition ok, slave-kernel %s%x, cmddb rc=%d cx=%x idx %u mx=%x idx %u (level %u)\n", have ? "" : "absent/", slave, rc,
          gCx.address, gCxIdx, gMx.address, gMxIdx, AW1_LEVEL);
    if (rc) return rc;
    const uint32_t magic = ld(gAossW.va), version = ld(gAossW.va + 4);
    gLayout = qcom_rsc_layout(ld(gRscW.va));
    IOLog("AMETHYST WIFI: w1 gates aoss magic=%08x version=%u rsc tcs stride=%u\n", magic, version, gLayout.tcs_stride);
    if (magic != 0x4d41494cu || version != 1) return -6;
    // the image: headers, span, metadata (memory only; no hardware write)
    rc = qcom_mdt_parse(&gImg, gFw.split.size, imageRead, &gFw);
    gSpan = rc ? 0 : qcom_mdt_span(&gImg);
    const uint64_t meta = rc ? 0 : qcom_mdt_metadata_size(&gImg);
    IOLog("AMETHYST WIFI: w1 gates mdt rc=%d segments=%u relocatable=%u span=%llx min=%llx meta=%llu bytes\n", rc, gImg.count, gImg.relocatable, gSpan,
          gImg.min_address, meta);
    if (rc) return -7;
    if (!gSpan || gSpan > AW1_CARVEOUT_BYTES || !meta || meta > 0x10000) return -8;
    // W1 boot 1 (2026-12-09): the zap's recipe (32-bit mask, kIOMemoryMapperNone) stopped here with -12 for this 2-page block. Now the
    // touch DMA buffer's recipe, which gets 8192 contiguous bytes on every boot (40-bit mask, default mapper; AmethystTouchDma.cpp).
    const uint64_t metaAlloc = (meta + 0xfff) & ~0xfffull;
    gMeta = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous), metaAlloc, 0xfffffff000ull);
    int mrc = !gMeta ? -12 : gMeta->prepare() != kIOReturnSuccess ? -13 : 0;
    uint8_t *va = mrc ? nullptr : static_cast<uint8_t *>(gMeta->getBytesNoCopy());
    addr64_t len = 0;
    gMetaPa = mrc ? 0 : gMeta->getPhysicalSegment(0, &len);
    if (!mrc && (!va || !gMetaPa)) mrc = -14;
    if (!mrc && len < metaAlloc) mrc = -15;   // not one contiguous segment
    IOLog("AMETHYST WIFI: w1 gates metadata page rc=%d pa=%llx segment=%llx of %llx bytes\n", mrc, gMetaPa, (unsigned long long)len, metaAlloc);
    if (mrc) return mrc;
    memset(va, 0, (size_t)((meta + 0xfff) & ~0xfffull));
    if (qcom_mdt_metadata(&gImg, imageRead, &gFw, va, meta)) return -9;
    cleanToPoc(va, (size_t)meta);
    gMetaBytes = (uint32_t)meta;
    return 0;
}
int sSleepclk(void *) {return gHooks->sleepclk();}
int sWlen(void *) {
    const uint32_t cfg = ld(gTlmmW.va), io = ld(gTlmmW.va + 4);
    if (!aw1_tlmm_pre_ok(cfg, io)) {IOLog("AMETHYST WIFI: w1 wlen cfg=%08x io=%08x: not input/pull-down/low, no write\n", cfg, io); return -1;}
    tlmmStore(4, 2);          // the level first (asteroids wlanEnable)
    tlmmStore(0, 1u << 9);    // GPIO function, output, 2 mA, no pull
    IOSleep(50);
    const uint32_t cfg2 = ld(gTlmmW.va), io2 = ld(gTlmmW.va + 4);
    const bool ok = aw1_tlmm_post_ok(cfg2, io2);
    IOLog("AMETHYST WIFI: w1 wlen cfg=%08x io=%08x -> cfg=%08x io=%08x %s\n", cfg, io, cfg2, io2, ok ? "ok" : "MISMATCH");
    return ok ? 0 : -2;
}
int sSmem(void *) {
    uint32_t size = 0;
    const bool before = item(AW1_ITEM_OUT, nullptr) != nullptr;
    const int rc = allocItem(AW1_ITEM_OUT, QCOM_SMP2P_ITEM_BYTES);
    volatile uint8_t *out = rc ? nullptr : item(AW1_ITEM_OUT, &size);
    IOLog("AMETHYST WIFI: w1 smem %u rc=%d %s size=%u 478=%d 479=%d\n", AW1_ITEM_OUT, rc, before ? "existed" : "new", size,
          item(AW1_ITEM_GLINK_DESC, nullptr) != nullptr, item(AW1_ITEM_GLINK_TX, nullptr) != nullptr);
    return out && size >= QCOM_SMP2P_ITEM_BYTES ? 0 : rc ? rc : -2;
}
int sSmp2p(void *) {
    qcom_smp2p_init_out(&gP2p, reinterpret_cast<volatile uint32_t *>(item(AW1_ITEM_OUT, nullptr)), 0, AW1_REMOTE_PID);
    const int a = qcom_smp2p_add_entry(&gP2p, "master-kernel"), b = qcom_smp2p_add_entry(&gP2p, "wlan"),
              c = qcom_smp2p_add_entry(&gP2p, "wlan_soc_wake"), d = qcom_smp2p_add_entry(&gP2p, "wlan_ep_power_save");
    const bool ok = a >= 0 && b >= 0 && c >= 0 && d >= 0;
    IOLog("AMETHYST WIFI: w1 smp2p out entries=4 (%d %d %d %d) %s\n", a, b, c, d, ok ? "ok" : "FAILED");
    if (!ok) return -1;
    gP2pOn = true;
    return 0;
}
int sIpcc(void *) {
    ipccStore(QCOM_IPCC_RECV_ENABLE, qcom_ipcc_id(AW1_IPCC_CLIENT_WPSS, AW1_SIGNAL_SMP2P));
    ipccStore(QCOM_IPCC_RECV_ENABLE, qcom_ipcc_id(AW1_IPCC_CLIENT_WPSS, AW1_SIGNAL_GLINK));
    kickSmp2p();
    IOLog("AMETHYST WIFI: w1 ipcc enabled (24,2) (24,0), smp2p kicked, refused=%u (polled every 1 ms; no interrupt attached)\n", gRefused);
    return gRefused ? -1 : 0;
}
int sQmp(void *) {
    qcom_qmp_init(&gQmp, reinterpret_cast<volatile uint32_t *>(gAossW.va), AW1_AOSS_BYTES, kickAop, nullptr);
    for (int phase = 0; phase < 4 && qcom_qmp_step(&gQmp) > 0 && gQmp.state != QcomQmpOpen; ++phase)
        pollUntil(1000, [] {return qcom_qmp_step(&gQmp) == QcomQmpOpen || gQmp.state < 0;});
    if (gQmp.state != QcomQmpOpen) {IOLog("AMETHYST WIFI: w1 qmp channel not open (state %d)\n", gQmp.state); return -19;}
    int rc = qcom_qmp_send(&gQmp, "{class: image, res: load_state, name: wpss, val: on}");
    if (rc >= 0 && !pollUntil(1000, [] {return qcom_qmp_step(&gQmp) == QcomQmpOpen;})) {qcom_qmp_abandon(&gQmp); rc = -60;}
    if (rc > 0) rc = 0;
    IOLog("AMETHYST WIFI: w1 qmp load_state wpss on rc=%d\n", rc);
    return rc;
}
int sArc(void *) {
    const uint32_t base = AW1_RSC_TCS_OFFSET + gLayout.tcs_stride * AW1_TCS;
    if (!(ld(gRscW.va + base + gLayout.status) & 1) || ld(gRscW.va + base + gLayout.control) || ld(gRscW.va + base + gLayout.cmd_enable)) {
        IOLog("AMETHYST WIFI: w1 arc tcs %u busy: no request\n", AW1_TCS);
        return -16;
    }
    const uint32_t addresses[2] = {gCx.address, gMx.address}, values[2] = {gCxIdx, gMxIdx};
    QcomRpmhWrite writes[16];
    const unsigned n = qcom_rpmh_active_request(&gLayout, AW1_TCS, addresses, values, 2, writes, 16);
    if (!n) return -22;
    const uint32_t refused = gRefused;
    for (unsigned i = 0; i < n && gRefused == refused; ++i) rscStore(AW1_RSC_TCS_OFFSET + writes[i].offset, writes[i].value);   // the trigger never follows a refused store
    uint32_t s0 = 0, s1 = 0; bool done = false, idle = false;
    for (unsigned i = 0; i < 1000 && !done; ++i) {   // 100 ms
        s0 = ld(gRscW.va + base + gLayout.cmd_data + 4);
        s1 = ld(gRscW.va + base + gLayout.cmd_stride + gLayout.cmd_data + 4);
        done = (s0 & (1u << 16)) && (s1 & (1u << 16));
        if (!done) IODelay(100);
    }
    for (unsigned i = 0; i < 1000 && !idle; ++i) {idle = (ld(gRscW.va + base + gLayout.status) & 1) != 0; if (!idle) IODelay(100);}
    const unsigned m = qcom_rpmh_finish(&gLayout, AW1_TCS, writes, 16);
    for (unsigned i = 0; i < m; ++i) rscStore(AW1_RSC_TCS_OFFSET + writes[i].offset, writes[i].value);
    const int rc = gRefused != refused ? -1 : !idle ? -11 : !done ? -110 : 0;
    IOLog("AMETHYST WIFI: w1 arc cx/mx %u (idx %u/%u) tcs %u rc=%d status %08x %08x\n", AW1_LEVEL, gCxIdx, gMxIdx, AW1_TCS, rc, s0, s1);
    return rc;
}
int sPasInit(void *) {return scmOk(scmCall(AW1_SCM_INIT, AW1_PAS, gMetaPa, 0)) ? 0 : -1;}
int sPasSetup(void *) {
    if (!gImg.relocatable) {IOLog("AMETHYST WIFI: w1 pas mem_setup skipped (image not relocatable)\n"); return 0;}
    return scmOk(scmCall(AW1_SCM_SETUP, AW1_PAS, AW1_CARVEOUT, gSpan)) ? 0 : -1;
}
int sPasLoad(void *) {
    Win region;
    if (!region.open(AW1_CARVEOUT, AW1_CARVEOUT_BYTES, kIOMapWriteCombineCache)) {IOLog("AMETHYST WIFI: w1 pas carveout map failed\n"); return -12;}
    int rc = 0; uint64_t bytes = 0;
    for (unsigned i = 0; !rc && i < gImg.count; ++i) {
        const QcomMdtSegment &s = gImg.segment[i];
        uint64_t at = 0;
        if (!s.load) continue;
        if (qcom_mdt_place(&gImg, i, AW1_CARVEOUT, AW1_CARVEOUT_BYTES, &at) || at + s.memory_size > AW1_CARVEOUT_BYTES || s.file_size > s.memory_size) {rc = -7; break;}
        uint8_t *to = reinterpret_cast<uint8_t *>(region.va) + at;
        if (s.file_size && imageRead(&gFw, s.file_offset, to, (size_t)s.file_size)) {rc = -5; break;}
        if (s.memory_size > s.file_size) bzero(to + s.file_size, (size_t)(s.memory_size - s.file_size));
        bytes += s.memory_size;
    }
    __asm__ volatile("dsb sy" ::: "memory");
    region.close();
    gLoadKiB = (uint32_t)(bytes >> 10);
    IOLog("AMETHYST WIFI: w1 pas load rc=%d %u KiB into %llx (span %llx)\n", rc, gLoadKiB, AW1_CARVEOUT, gSpan);
    return rc;
}
int sPasAuth(void *) {
    const bool ok = scmOk(scmCall(AW1_SCM_AUTH, AW1_PAS, 0, 0));
    gReadyAt = mach_absolute_time();
    IOLog("AMETHYST WIFI: w1 pas init=%llx setup=%llx load=%u KiB auth=%llx\n", (unsigned long long)gScm[0], (unsigned long long)gScm[1], gLoadKiB,
          (unsigned long long)gScm[2]);
    return ok ? 0 : -1;
}
int sReady(void *) {
    const bool seen = pollUntil(AW1_READY_MS, [] {return (gSlave & (AW1_READY | AW1_FATAL)) != 0;});
    gReadyMs = (uint32_t)msSince(gReadyAt);
    IOLog("AMETHYST WIFI: w1 ready ms=%u slave-kernel=%x %s\n", gReadyMs, gSlave, !seen ? "TIMEOUT" : (gSlave & AW1_FATAL) ? "FATAL" : "ok");
    if (!seen) return -60;
    return (gSlave & AW1_FATAL) ? -5 : 0;
}
int sGlink(void *) {
    int rc = allocItem(AW1_ITEM_GLINK_DESC, 32);
    if (!rc) rc = allocItem(AW1_ITEM_GLINK_TX, AW1_GLINK_FIFO);
    uint32_t size = 0;
    volatile uint8_t *desc = item(AW1_ITEM_GLINK_DESC, nullptr), *txf = item(AW1_ITEM_GLINK_TX, &size);
    gIntents = static_cast<uint8_t *>(IOMallocData(kIntentSize * kIntents));
    if (rc || !desc || !txf || !gIntents) {IOLog("AMETHYST WIFI: w1 glink items rc=%d desc=%d tx=%d\n", rc, desc != nullptr, txf != nullptr); return rc ? rc : -2;}
    volatile uint32_t *d = reinterpret_cast<volatile uint32_t *>(desc);
    const QcomGlinkFifo tx = {&d[1], &d[0], txf, size}, rx = {&d[3], &d[2], nullptr, 0};
    qcom_glink_init(&gGlink, tx, rx, kickGlink, nullptr);
    static const QcomGlinkClient client = {channelState, channelReceive};
    qcom_qrtr_init(&gQrtr, 1, routerSend, nullptr);
    gChan = qcom_glink_channel(&gGlink, "IPCRTR", kIntentSize, kIntents, gIntents, &client, nullptr, 0);
    if (!gChan) return -12;
    gGlinkOn = true;
    const uint64_t t = mach_absolute_time();
    const bool up = pollUntil(AW1_GLINK_MS, [] {return gChan->up && (gW3 || gQrtr.hello_received);});   // W3: no router of ours
    IOLog("AMETHYST WIFI: w1 glink items 478/479 ok fifo=%u version=%u ipcrtr=%s hello=%u node=%u msgs in/out %u/%u broken=%u ms=%llu\n", size,
          gGlink.version_agreed, gChan->up ? "up" : "DOWN", gQrtr.hello_received, gQrtr.remote_node, gGlink.rx_messages, gGlink.tx_messages,
          gGlink.broken, msSince(t));
    if (gSlave & AW1_FATAL) return -5;
    return up ? 0 : gGlink.broken ? -71 : -60;
}
void logServices() {
    char line[200]; line[0] = 0;
    for (uint32_t i = 0; i < gQrtr.remote_count; ++i) {
        char e[24]; snprintf(e, sizeof e, "%s%u:%x", i ? " " : "", gQrtr.remote[i].service, gQrtr.remote[i].instance);
        strlcat(line, e, sizeof line);
    }
    IOLog("AMETHYST WIFI: w1 qrtr services (%u): %s\n", gQrtr.remote_count, line[0] ? line : "-");
}
int sWlfw(void *) {
    const bool seen = pollUntil(AW1_WLFW_MS, [] {return qcom_qrtr_find_remote(&gQrtr, AW1_WLFW) >= 0 || (gSlave & AW1_FATAL);});
    logServices();
    const int at = qcom_qrtr_find_remote(&gQrtr, AW1_WLFW);
    if (gSlave & AW1_FATAL) return -5;
    if (!seen || at < 0) return -60;
    return (int)(gQrtr.remote[at].instance & 0x7fffffff);
}
int sWatch(void *) {
    uint32_t start = gSlave, changes = gSlaveChanges;
    for (unsigned s = 1; s <= AW1_WATCH_S; ++s) {
        pollUntil(1000, [] {return (gSlave & AW1_FATAL) != 0;});
        if (gSlave & AW1_FATAL) {IOLog("AMETHYST WIFI: w1 watch FATAL at %u s slave-kernel=%x\n", s, gSlave); return -5;}
        if (s % 20 == 0) IOLog("AMETHYST WIFI: w1 watch %u s slave-kernel=%x doorbells=%u glink in/out %u/%u qrtr rx %u\n", s, gSlave, gDoorbells,
                                gGlink.rx_messages, gGlink.tx_messages, gQrtr.rx_packets);
    }
    IOLog("AMETHYST WIFI: w1 watch %u s quiet: fatal=0 slave-kernel %x -> %x changes=%u (SPI 579 not read: GICD base unverified)\n", AW1_WATCH_S,
          start, gSlave, gSlaveChanges - changes);
    return 0;
}

void w1Log(void *, const char *fmt, ...) {va_list ap; va_start(ap, fmt); IOLogv(fmt, ap); va_end(ap);}

// ======================================================================== W2 (amethyst-wifi=5, PLAN-wifi.md 32-33)
// ---- the QMI client: one port of ours (node 1), one request at a time to WLFW (69) at the node:port it announced
constexpr uint32_t kClientPort = AW2_CLIENT_PORT;
struct ClientState {
    uint32_t wlfw_node, wlfw_port;
    uint16_t want_msg, want_txn; bool waiting, ready; uint32_t length;
    uint8_t resp[AW2_MAX_MSG];
    uint32_t inds, ind_other, last_other, stray, rx, tx, resumes, dropped;
    bool fw_ready, cal_done, init_done;
    uint16_t first_ready; uint64_t first_ready_at;   // W2c: the first of 0x38/0x21 and its mach time
};
ClientState gCl;
uint8_t gQmiTx[AW2_MAX_MSG], gQmiRx[AW2_MAX_MSG];
// A QRTR data packet for our port: taken here, never given to the router library (which would count it unrouted).
bool clientReceive(const uint8_t *d, uint32_t n) {
    Aw2Rx rx;
    const int mine = gW2 ? aw2_qrtr_for_port(d, n, &rx) : 0;
    if (mine <= 0) return mine < 0;
    ++gCl.rx;
    if (rx.confirm) {   // the sender waits for a resume before it sends more to this port
        uint8_t pkt[AW2_QRTR_HEADER + 20];
        if (!routerSend(nullptr, pkt, aw2_qrtr_resume(pkt, gQrtr.local_node, rx.from_node, rx.from_port))) ++gCl.resumes;
    }
    Aw2Msg m;
    if (rx.from_node != gCl.wlfw_node || rx.from_port != gCl.wlfw_port || aw2_parse(rx.data, rx.size, &m)) {++gCl.stray; return true;}
    if (m.type == QCOM_QMI_RESPONSE) {
        if (gCl.waiting && m.msg == gCl.want_msg && m.txn == gCl.want_txn && rx.size <= sizeof gCl.resp) {
            memcpy(gCl.resp, rx.data, rx.size); gCl.length = rx.size; gCl.ready = true; gCl.waiting = false;
        } else {
            ++gCl.stray;
        }
    } else if (m.type == QCOM_QMI_INDICATION) {
        ++gCl.inds;
        if (m.msg == AW2_QMI_FW_READY_IND) gCl.fw_ready = true;
        else if (m.msg == AW2_QMI_COLD_BOOT_CAL_DONE_IND) gCl.cal_done = true;
        else if (m.msg == AW2_QMI_FW_INIT_DONE_IND) gCl.init_done = true;
        if ((m.msg == AW2_QMI_FW_READY_IND || m.msg == AW2_QMI_FW_INIT_DONE_IND) && !gCl.first_ready) {
            gCl.first_ready = m.msg; gCl.first_ready_at = mach_absolute_time();
        }
        else {++gCl.ind_other; gCl.last_other = m.msg;}
    } else {
        ++gCl.stray;
    }
    return true;
}
bool linkGone() {return (gSlave & AW1_FATAL) || gGlink.broken || !gChan || !gChan->up || qcom_qrtr_find_remote(&gQrtr, AW1_WLFW) < 0;}
int linkCode() {return (gSlave & AW1_FATAL) ? -5 : -71;}
int qSend(void *, const uint8_t *msg, uint32_t len) {
    if (gClient.length) return -16;
    gClient.length = aw2_qrtr_data(gClient.data, sizeof gClient.data, gQrtr.local_node, gCl.wlfw_node, gCl.wlfw_port, msg, len);
    if (!gClient.length) return -22;
    ++gCl.tx;
    pump();
    return 0;
}
int qWait(void *, uint16_t msg, uint16_t txn, uint32_t ms, uint8_t *buf, uint32_t cap) {
    gCl.want_msg = msg; gCl.want_txn = txn; gCl.ready = false; gCl.waiting = true;
    pollUntil(ms, [] {return gCl.ready || linkGone();});
    gCl.waiting = false;
    if (!gCl.ready) {
        if (gClient.length) {gClient.length = 0; ++gCl.dropped;}   // never send a stale request later
        return linkGone() ? linkCode() : -60;
    }
    if (gCl.length > cap) return -74;
    memcpy(buf, gCl.resp, gCl.length);
    return (int)gCl.length;
}
uint64_t gBoardDataAt;   // W2c: mach time when the board data step ended
int qWaitInd(void *, uint32_t ms, uint16_t *which, int32_t *after) {
    if (pollUntil(ms, [] {return gCl.first_ready || linkGone();}) && gCl.first_ready) {
        uint64_t ns = 0;
        const bool late = gCl.first_ready_at >= gBoardDataAt;
        absolutetime_to_nanoseconds(late ? gCl.first_ready_at - gBoardDataAt : gBoardDataAt - gCl.first_ready_at, &ns);
        *which = gCl.first_ready; *after = late ? (int32_t)(ns / 1000000ull) : -(int32_t)(ns / 1000000ull);
        return 0;
    }
    return linkGone() ? linkCode() : -60;
}

// ---- one active request in TCS 1 with every command acknowledged (response requested, wait_for_cmpl): the W1 ARC pattern for n commands
int tcsRequest(const uint32_t *addresses, const uint32_t *values, unsigned n, uint32_t *acked, char *status, size_t status_len) {
    const uint32_t base = AW1_RSC_TCS_OFFSET + gLayout.tcs_stride * AW1_TCS;
    *acked = 0; status[0] = 0;
    if (!n || n > 4) return -22;
    if (!(ld(gRscW.va + base + gLayout.status) & 1) || ld(gRscW.va + base + gLayout.control) || ld(gRscW.va + base + gLayout.cmd_enable)) return -16;
    QcomRpmhWrite writes[24];
    const unsigned w = qcom_rpmh_active_request(&gLayout, AW1_TCS, addresses, values, n, writes, 24);
    if (!w) return -22;
    const uint32_t refused = gRefused;
    for (unsigned i = 0; i < w && gRefused == refused; ++i) rscStore(AW1_RSC_TCS_OFFSET + writes[i].offset, writes[i].value);
    if (gRefused != refused) {   // a store the gate refused: the request is not triggered as built; return the TCS to idle
        const unsigned m = qcom_rpmh_finish(&gLayout, AW1_TCS, writes, 24);
        for (unsigned i = 0; i < m; ++i) rscStore(AW1_RSC_TCS_OFFSET + writes[i].offset, writes[i].value);
        return -1;
    }
    uint32_t st[4] = {}; bool done = false, idle = false;
    for (unsigned i = 0; i < 1000 && !done; ++i) {   // 100 ms
        done = true;
        for (unsigned c = 0; c < n; ++c) {st[c] = ld(gRscW.va + base + gLayout.cmd_stride * c + gLayout.cmd_data + 4); done = done && (st[c] & (1u << 16));}
        if (!done) IODelay(100);
    }
    for (unsigned c = 0; c < n; ++c) if (st[c] & (1u << 16)) ++*acked;
    for (unsigned i = 0; i < 1000 && !idle; ++i) {idle = (ld(gRscW.va + base + gLayout.status) & 1) != 0; if (!idle) IODelay(100);}
    const unsigned m = qcom_rpmh_finish(&gLayout, AW1_TCS, writes, 24);
    for (unsigned i = 0; i < m; ++i) rscStore(AW1_RSC_TCS_OFFSET + writes[i].offset, writes[i].value);
    size_t at = 0;
    for (unsigned c = 0; c < n && at < status_len; ++c) {
        const int k = snprintf(status + at, status_len - at, "%s%08x", c ? " " : "", st[c]);
        if (k > 0) at += (size_t)k;
    }
    return gRefused != refused ? -1 : !done ? -110 : !idle ? -11 : 0;
}

// ---- steps 16..26
unsigned gRailsAcked;
int sVrm(void *) {
    gRailsAcked = 0;
    for (unsigned i = 0; i < AW2_RAILS; ++i) {
        uint32_t a[3], v[3], acked = 0; char st[40];
        aw2_rail_cmds(gRail[i].address, aw2_rail_mv[i], a, v);
        const int rc = tcsRequest(a, v, 3, &acked, st, sizeof st);
        IOLog("AMETHYST WIFI: w2 vrm %s (%x) mode %u, %u mV, enable: rc=%d acked %u/3 status %s\n", aw2_rail_name[i], gRail[i].address, AW2_VRM_HPM,
              aw2_rail_mv[i], rc, acked, st[0] ? st : "-");
        if (rc || acked != 3) return rc ? rc : -110;   // a rail RPMh did not acknowledge: stop here, S1J untouched
        ++gRailsAcked;
    }
    IOLog("AMETHYST WIFI: w2 vrm rc=0 rails acked %u/%u (9 commands, TCS %u, refused=%u)\n", gRailsAcked, AW2_RAILS, AW1_TCS, gRefused);
    return 0;
}
int sS1j(void *) {
    const int rc = gHooks->s1j ? gHooks->s1j(gRailsAcked) : -19;
    IOLog("AMETHYST WIFI: w2 s1j rc=%d\n", rc);
    return rc;
}
Aw2State gW2s;
int qCxVote(void *, uint32_t mv) {
    uint32_t a = gRail[0].address, acked = 0; char st[16];
    if (aw2_gate_add(&gGate, a, mv)) return -25;   // the accepted CPR value joins the table only now
    const int rc = tcsRequest(&a, &mv, 1, &acked, st, sizeof st);
    IOLog("AMETHYST WIFI: w2 cpr vote smpb3 %u mV rc=%d acked %u/1 status %s\n", mv, rc, acked, st[0] ? st : "-");
    return rc ? rc : acked == 1 ? 0 : -110;
}
int qPdc(void *, uint32_t mv) {
    char msg[64];
    snprintf(msg, sizeof msg, "{class: wlan_pdc, res: s3b.v, upval: %u}", mv);
    int rc = qcom_qmp_send(&gQmp, msg);
    if (rc >= 0 && !pollUntil(1000, [] {return qcom_qmp_step(&gQmp) == QcomQmpOpen;})) {qcom_qmp_abandon(&gQmp); rc = -60;}
    return rc > 0 ? 0 : rc;
}
Aw2Files gBoards;
int qFile(void *, const char *name, const uint8_t **data, uint32_t *size) {
    for (unsigned i = 0; i < gBoards.count; ++i)
        if (!strcmp(gBoards.file[i].name, name) && gBoards.file[i].data) {*data = gBoards.file[i].data; *size = gBoards.file[i].size; return 0;}
    return -1;
}
Aw2Qmi gQ = {nullptr, qSend, qWait, qWaitInd, qCxVote, qPdc, qFile, w1Log, gQmiTx, gQmiRx};
int sWlfwW2(void *c) {
    const int inst = sWlfw(c);
    const int at = qcom_qrtr_find_remote(&gQrtr, AW1_WLFW);
    if (inst >= 0 && at >= 0) {gCl.wlfw_node = gQrtr.remote[at].node; gCl.wlfw_port = gQrtr.remote[at].port;}
    if (inst >= 0) IOLog("AMETHYST WIFI: w2 wlfw at node %u port %u instance %x (our client port %x)\n", gCl.wlfw_node, gCl.wlfw_port, (unsigned)inst, kClientPort);
    return inst;
}
int sIndRegister(void *) {return aw2_step_ind_register(&gQ, &gW2s);}
int sHostCap(void *) {return aw2_step_host_cap(&gQ, &gW2s);}
int sCap(void *) {return aw2_step_cap(&gQ, &gW2s);}
int sDeviceInfo(void *) {return aw2_step_device_info(&gQ, &gW2s);}
int sCpr(void *) {return aw2_step_cpr(&gQ, &gW2s);}
int sRegdb(void *) {return aw2_step_regdb(&gQ, &gW2s);}
int sBdf(void *) {const int rc = aw2_step_bdf(&gQ, &gW2s); gBoardDataAt = mach_absolute_time(); return rc;}
int sCaldata(void *) {return aw2_step_caldata(&gQ, &gW2s);}
int sFwReady(void *) {return aw2_step_fw_ready(&gQ, &gW2s);}

// ---- servicing for the rest of the boot (W2-6: 10 ms after FW_READY; a heartbeat every 60 s)
[[noreturn]] void serviceForever(uint64_t since, bool healthy) {
    uint64_t last = mach_absolute_time();
    unsigned beats = 0, changes = 0;
    uint32_t seen = gSlave;
    for (;;) {
        if (healthy) {
            service();
            const int f = aw2_service_fault(gSlave, qcom_qrtr_find_remote(&gQrtr, AW1_WLFW) >= 0, gGlink.broken);
            if (f) {
                IOLog("AMETHYST WIFI: w2 fault at %llu s reason=%d slave-kernel=%x glink broken=%u wlfw=%d: no restart, no shutdown\n", msSince(since) / 1000,
                      f, gSlave, gGlink.broken, qcom_qrtr_find_remote(&gQrtr, AW1_WLFW) >= 0);
                crashReason(nullptr);
                IOLog("AMETHYST WIFI: w2 DSP STATE UNKNOWN (fault after the done line): left as it is; a reboot clears it\n");
                healthy = false;
            }
            IOSleep(10);
        } else {   // after a fault: only the slave-kernel watch, once a second, changes logged (at most 20)
            uint32_t value = 0, changed = 0;
            if (gP2p.in) qcom_smp2p_service(&gP2p, "slave-kernel", &value, &changed); else value = gSlave;
            if (value != seen && ++changes <= 20) IOLog("AMETHYST WIFI: w2 watch slave-kernel %x -> %x\n", seen, value);
            seen = value;
            IOSleep(1000);
        }
        if (msSince(last) >= 60000) {
            last = mach_absolute_time();
            beats += 60;
            IOLog("AMETHYST WIFI: w2 heartbeat %u s fatal=%u slave-kernel=%x wlfw=%s doorbells=%u glink in/out %u/%u qrtr rx %u qmi rx/tx %u/%u inds %u%s\n",
                  beats, (gSlave & AW1_FATAL) ? 1u : 0u, gSlave, qcom_qrtr_find_remote(&gQrtr, AW1_WLFW) >= 0 ? "up" : "gone", gDoorbells,
                  gGlink.rx_messages, gGlink.tx_messages, gQrtr.rx_packets, gCl.rx, gCl.tx, gCl.inds, healthy ? "" : " (after a fault: watch only)");
        }
    }
}
// ======================================================================== W3 (amethyst-wifi=6, PLAN-wifi.md 38-39)
// ---- the link the module thread uses (AmethystWifiW1Glue.h Aw3Link)
int lSend(const void *packet, uint32_t length) {
    if (!packet || !length || length > kIntentSize) return -22;
    uint8_t *copy = static_cast<uint8_t *>(IOMallocData(length));
    if (!copy) return -12;
    memcpy(copy, packet, length);
    IOLockLock(gW3Lock);
    const int rc = aw3_ring_push(&gW3Tx, copy, length);
    IOLockUnlock(gW3Lock);
    if (rc) IOFreeData(copy, length);
    return rc;
}
int lUp() {return gChan && gChan->up && !gGlink.broken;}
int lFatal() {return (gSlave & AW1_FATAL) != 0;}
// Entries 1..3 only (wlan, wlan_soc_wake, wlan_ep_power_save: sSmp2p's order); master-kernel (0) is W1's.
int lSmp2p(int entry, uint32_t mask, uint32_t value) {
    if (entry < 1 || entry > 3) {__atomic_fetch_add(&gW3OpsRefused, 1u, __ATOMIC_RELAXED); return -22;}
    IOLockLock(gW3Lock);
    const bool room = gW3OpCount < 16;
    if (room) gW3Ops[gW3OpCount++] = {entry, mask, value};
    IOLockUnlock(gW3Lock);
    return room ? 0 : -11;
}
int32_t lSmp2pIn(const char *name) {
    const int at = gP2p.in ? qcom_smp2p_find_in(&gP2p, name) : -1;
    return at >= 0 ? (int32_t)qcom_smp2p_in_value(&gP2p, at) : -1;
}
volatile uint32_t gW3Cpr;   // the firmware's CX voltage, voted on this thread
void lCpr(uint32_t mv) {uint32_t zero = 0; __atomic_compare_exchange_n(&gW3Cpr, &zero, mv ? mv : 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);}
int lFile(const char *name, const uint8_t **data, uint32_t *size) {return qFile(nullptr, name, data, size) ? -1 : 0;}
void lAttach(void (*rx)(const uint8_t *, uint32_t), void (*state)(int)) {gW3State = state; __atomic_store_n(&gW3Rx, rx, __ATOMIC_RELEASE);}
const Aw3Link gW3Link = {lSend, lUp, lFatal, lSmp2p, lSmp2pIn, lCpr, lFile, lAttach};

// ---- this thread for the rest of the boot: GLINK every 1 ms (the module's QMI and WMI traffic), the queued SMP2P updates, the CPR vote
// once (W2's step: 850..1050 mV, smpb3 floor 968, wlan_pdc), a heartbeat every 60 s. After a fatal: the slave-kernel watch only.
[[noreturn]] void w3ServiceForever() {
    uint64_t last = mach_absolute_time();
    unsigned beats = 0;
    bool fatalSeen = false, linkState = gChan && gChan->up, cprDone = false;
    for (;;) {
        service();
        if (gW3Rx && gW3Backlog.count) w3Replay();
        if (gW3Rx && gW3State && linkState) {static bool told; if (!told) {told = true; gW3State(1);}}
        Aw3Op ops[16]; unsigned n = 0;
        IOLockLock(gW3Lock);
        n = gW3OpCount; memcpy(ops, gW3Ops, n * sizeof ops[0]); gW3OpCount = 0;
        IOLockUnlock(gW3Lock);
        for (unsigned i = 0; i < n; ++i) {qcom_smp2p_update(&gP2p, ops[i].entry, ops[i].mask, ops[i].value); ++gW3OpsDone;}
        if (n) kickSmp2p();
        if (!cprDone && gW3Cpr) {
            cprDone = true;
            gW2s.voltage_valid = gW3Cpr > 1; gW2s.voltage_mv = gW3Cpr > 1 ? gW3Cpr : 0;
            const int rc = aw2_step_cpr(&gQ, &gW2s);
            IOLog("AMETHYST WIFI: w3 cpr %u mV from the module: rc=%d (W2's CPR step)\n", gW2s.voltage_mv, rc);
        }
        if (!fatalSeen && (gSlave & AW1_FATAL)) {
            fatalSeen = true;
            IOLog("AMETHYST WIFI: w3 WPSS FATAL slave-kernel=%x: no restart, no shutdown\n", gSlave);
            crashReason(nullptr);
        }
        if (msSince(last) >= 60000) {
            last = mach_absolute_time();
            beats += 60;
            IOLog("AMETHYST WIFI: w3 heartbeat %u s fatal=%u slave-kernel=%x glink in/out %u/%u broken=%u module rx/tx %u/%u stalls=%u backlog=%u/%u "
                  "dropped=%u/%u smp2p=%u/%u doorbells=%u\n", beats, (gSlave & AW1_FATAL) ? 1u : 0u, gSlave, gGlink.rx_messages, gGlink.tx_messages,
                  gGlink.broken, gW3RxPackets, gW3TxPackets, gW3TxStalls, gW3BacklogReplayed, gW3Backlog.total, gW3Backlog.dropped, gW3Tx.dropped,
                  gW3OpsDone, gW3OpsRefused, gDoorbells);
        }
        IOSleep(1);
    }
}
}  // namespace

int amethyst_wifi_w1_run(const Aw1Hooks *hooks, uint64_t t0) {
    gHooks = hooks;
    IOLog("AMETHYST WIFI: w1 start (PAS %u, carveout %llx+%llx; no shutdown, no undo, no retries; votes stay on)\n", AW1_PAS, AW1_CARVEOUT, AW1_CARVEOUT_BYTES);
    Aw1Io io{};
    io.step[0] = sFirmware; io.step[1] = sGates; io.step[2] = sSleepclk; io.step[3] = sWlen; io.step[4] = sSmem; io.step[5] = sSmp2p;
    io.step[6] = sIpcc; io.step[7] = sQmp; io.step[8] = sArc; io.step[9] = sPasInit; io.step[10] = sPasSetup; io.step[11] = sPasLoad;
    io.step[12] = sPasAuth; io.step[13] = sReady; io.step[14] = sGlink; io.step[15] = sWlfw; io.step[16] = sWatch;
    io.crash = crashReason; io.log = w1Log;
    Aw1Result r;
    aw1_run(&io, &r);
    hooks->release(&gFw);   // the pieces (the metadata page is kept: the monitor may still read it)
    char wlfw[16];
    if (r.wlfw_instance >= 0) snprintf(wlfw, sizeof wlfw, "%x", r.wlfw_instance); else strlcpy(wlfw, "-", sizeof wlfw);
    IOLog("AMETHYST WIFI: w1 done verdict=%d step=%s ready_ms=%u wlfw=%s fatal=%u state=%s scm=%llx/%llx/%llx stores=%u refused=%u t=%llu ms "
          "(safe to shut down)\n", r.verdict, r.step_reached >= 0 ? aw1_names[r.step_reached] : "-", gReadyMs, wlfw, (gSlave & AW1_FATAL) ? 1u : 0u,
          r.unknown ? "DSP-STATE-UNKNOWN" : r.verdict == 1 ? "running" : "not-started", (unsigned long long)gScm[0], (unsigned long long)gScm[1],
          (unsigned long long)gScm[2], gStores, gRefused, msSince(t0));
    return r.verdict;
}

// W2 (amethyst-wifi=5): W1's steps 0..15, then vrm, s1j, the WLFW handshake to FW_READY; prints "AMETHYST WIFI: w2 done ..." and then
// services the WPSS for the rest of the boot (never returns). A failure stops the steps; nothing is undone, retried or shut down.
void amethyst_wifi_w2_run(const Aw1Hooks *hooks, uint64_t t0) {
    gHooks = hooks; gW2 = true;
    gW2s = Aw2State{}; gW2s.txn = 1; gW2s.board_id = 0xff;
    gFw.extra = &gBoards;
    IOLog("AMETHYST WIFI: w2 start (W1 to WLFW, then supplies smpb3/smpb1/smpb2 %u/%u/%u mV + S1J, WLFW QMI to FW_READY; no shutdown, no undo, "
          "no retries; serviced for the boot)\n", aw2_rail_mv[0], aw2_rail_mv[1], aw2_rail_mv[2]);
    Aw2Io io{};
    io.step[0] = sFirmware; io.step[1] = sGates; io.step[2] = sSleepclk; io.step[3] = sWlen; io.step[4] = sSmem; io.step[5] = sSmp2p;
    io.step[6] = sIpcc; io.step[7] = sQmp; io.step[8] = sArc; io.step[9] = sPasInit; io.step[10] = sPasSetup; io.step[11] = sPasLoad;
    io.step[12] = sPasAuth; io.step[13] = sReady; io.step[14] = sGlink; io.step[15] = sWlfwW2; io.step[16] = sVrm; io.step[17] = sS1j;
    io.step[18] = sIndRegister; io.step[19] = sHostCap; io.step[20] = sCap; io.step[21] = sDeviceInfo; io.step[22] = sCpr; io.step[23] = sRegdb;
    io.step[24] = sBdf; io.step[25] = sCaldata; io.step[26] = sFwReady;
    io.crash = crashReason; io.log = w1Log;
    Aw2Result r;
    aw2_run(&io, &r);
    hooks->release(&gFw);   // the pieces and the board files (the metadata page is kept)
    char cpr[16];
    if (gW2s.cpr_state == 0) snprintf(cpr, sizeof cpr, "%u", gW2s.cpr_vote); else strlcpy(cpr, gW2s.cpr_state == 1 ? "absent" : "-", sizeof cpr);
    IOLog("AMETHYST WIFI: w2 done verdict=%d step=%s board=%x bdf=%s chip=%x fw=%x cpr=%smV bar=%llx+%x rails=%u ind=%u%u%u state=%s stores=%u "
          "refused=%u t=%llu ms (servicing continues; safe to shut down)\n", r.verdict, r.step_reached >= 0 ? aw2_names[r.step_reached] : "-",
          gW2s.board_id, gW2s.board[0] ? gW2s.board : "-", gW2s.chip_id, gW2s.fw_version, cpr, (unsigned long long)gW2s.bar_addr, gW2s.bar_size,
          gRailsAcked, gCl.fw_ready, gCl.cal_done, gCl.init_done, r.unknown ? "DSP-STATE-UNKNOWN" : r.verdict == 1 ? "fw-ready" : "not-started",
          gStores, gRefused, msSince(t0));
    // nothing started in the secure world (a stop before pas-init): the thread ends here
    if (r.verdict != 1 && r.step_reached < (int)AW2_FIRST_PAS) return;
    // servicing: after a pass, and after a stop once GLINK is being opened (so the WPSS's traffic is drained); else the watch only
    serviceForever(mach_absolute_time(), r.verdict == 1 || (r.step_reached >= 14 && !(gSlave & AW1_FATAL)));
}

// W3 (amethyst-wifi=6): W1's steps to the GLINK channel (no router of ours: the module is the router), W2's rails and S1J, then the
// module thread (AmethystWifiW3.cpp) and this thread's servicing for the boot. A stop before the module prints the w3 done line here.
void amethyst_wifi_w3_run(const Aw1Hooks *hooks, uint64_t t0) {
    gHooks = hooks; gW2 = true; gW3 = true;
    gW2s = Aw2State{}; gW2s.txn = 1; gW2s.board_id = 0xff;
    gFw.extra = &gBoards;
    gW3Lock = IOLockAlloc();
    IOLog("AMETHYST WIFI: w3 start (W1 to GLINK IPCRTR with no router of ours, supplies smpb3/smpb1/smpb2 %u/%u/%u mV + S1J, then ath11k on its own "
          "thread with the WLFW session its own; no shutdown, no undo, no retries)\n", aw2_rail_mv[0], aw2_rail_mv[1], aw2_rail_mv[2]);
    Aw3Io io{};
    io.step[0] = sFirmware; io.step[1] = sGates; io.step[2] = sSleepclk; io.step[3] = sWlen; io.step[4] = sSmem; io.step[5] = sSmp2p;
    io.step[6] = sIpcc; io.step[7] = sQmp; io.step[8] = sArc; io.step[9] = sPasInit; io.step[10] = sPasSetup; io.step[11] = sPasLoad;
    io.step[12] = sPasAuth; io.step[13] = sReady; io.step[14] = sGlink; io.step[15] = sVrm; io.step[16] = sS1j;
    io.crash = crashReason; io.log = w1Log;
    Aw3Result r;
    if (!gW3Lock) {r.verdict = AW3_E_THREAD; r.step_reached = -1; r.unknown = 0;}
    else aw3_run(&io, &r);
    gFw.extra = nullptr;      // the board files stay: the module reads them during its start
    hooks->release(&gFw);     // the firmware pieces (the metadata page is kept)
    int started = -1;
    if (r.verdict == 1) started = amethyst_wifi_w3_module_start(&gW3Link, t0);
    if (r.verdict != 1 || started)
        IOLog("AMETHYST WIFI: w3 done verdict=%d step=%s rails=%u state=%s stores=%u refused=%u t=%llu ms (safe to shut down)\n",
              r.verdict != 1 ? r.verdict : AW3_E_THREAD, r.verdict != 1 && r.step_reached >= 0 ? aw3_names[r.step_reached] : "module-thread",
              gRailsAcked, r.unknown ? "DSP-STATE-UNKNOWN" : r.verdict == 1 ? "wlfw-up" : "not-started", gStores, gRefused, msSince(t0));
    else
        IOLog("AMETHYST WIFI: w3 module thread started at %llu ms (rails=%u stores=%u refused=%u); this thread services GLINK for the boot\n",
              msSince(t0), gRailsAcked, gStores, gRefused);
    if (r.verdict != 1 && r.step_reached < (int)AW3_FIRST_PAS) return;   // nothing started in the secure world
    w3ServiceForever();
}
