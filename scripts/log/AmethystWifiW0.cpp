// SPDX-License-Identifier: BSD-2-Clause-Patent
// Wi-Fi W0a (PLAN-wifi.md sections 5, 10, 12, 19 N3a, 21): read-only detection survey of what the WCN6750 / WPSS path needs, logged as
// "AMETHYST WIFI: w0 ..." rows. Gate: amethyst-wifi=1 (absent or another value: nothing runs). It runs once, in its own thread, 60 s after
// the touch snapshot starts (the home screen is up by then), and exits.
//
// What it does, and the only stores it makes:
//  - Every MMIO window is mapped kIOMapReadOnly (a stray store faults instead of writing), except the SPMI observer, whose per-APID
//    command register is the read protocol (owner decision 12.1): one EXT_READL command store per register read, for exactly two
//    peripherals found by the read-only APID map: PMK8550 GPIO5 (ppid 0x0bc, the WCN sleep clock) and PMR735B GPIO1 (ppid 0x588, the S1J
//    enable), registers 0x08 0x40 0x41 0x42 0x44 0x46 (the read half of asteroids AsteroidsWifi.cpp pmicGpio, wifi-sleepclk=2). An
//    unknown or ambiguous APID is skipped and logged. No PMIC write command exists in this file (AmethystSpmiRead.h has none).
//  - No SMEM allocation, no TCSR mutex, no SMP2P write, no QMP send, no IPCC, no RPMh, no SCM/PAS, no TLMM write, no SMMU write.
// Sources (read halves only, ported): asteroids filipnavara/UniXNU-asteroids 699a7b7 package/QcomSmem.c (qcom_smem_partition,
// walk_uncached, qcom_smem_find) and QcomSmp2p.c (check_in, find_in, in_value), WpssProbe.cpp wlanEnable() decode (TLMM 44: config
// bit 9 output enable, in/out bit 1 level), AsteroidsWifi.cpp pmicGpio register list. BSD-2-Clause-Patent.
// N3b (amethyst-wifi=3, PLAN-wifi.md section 26): the whole W0b survey first (pins, reads, firmware, w0b done line), then the first PMIC
// writes: PMK8550 GPIO5 only (ppid 0x0bc, apid 22), through AmethystSpmiWrite.h (allow-list of 8 tuples, <= 10 write commands, read-back +
// status after each write, stop + revert on any failure, 10 s hold, revert to 80 00 00 04 00 80), on one RW page 0xc516000; final line
// "AMETHYST WIFI: n3b done ...". Store sites: 2 (the observer read command, the channel write).
// W1 (amethyst-wifi=4, PLAN-wifi.md sections 29-30): the W0b survey, then AmethystWifiW1.cpp, which this file serves with the sleep-clock
// step (an3b_set_keep: N3b's gate and 5 writes, kept) and the firmware read (wpss.b00..bNN + wpss.mdt read once, each file's size and
// SHA-256 equal to its pin before any PAS call).
// W2 (amethyst-wifi=5, PLAN-wifi.md sections 32-33): as W1, plus every pinned bdwlan.b* and regdb.bin in the firmware read (W2-3), and the
// S1J step: PMR735B GPIO1 on its RW page 0xc538000 (apid 56), through AmethystWifiW2.h aw2_s1j_run (3 tuples, <= 3 writes, only after all
// 3 rails are acknowledged, pre-state 80 01 01 04 00 80 exactly), with the same two store sites.
// Deferred to W0b (its own boot): the modem partition FAT listing, the wpss.mdt parse and the firmware SHA-256 pins (R6/R7; the owner's
// section 11 listing does not exist yet), and the host-side compile/layout checks.
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>
#include "AmethystSpmiRead.h"
#include "AmethystSpmiWrite.h"
#include <stdarg.h>
#include "AmethystWifiW0.h"
#include "AmethystWifiFwSurvey.h"
#include <libkern/crypto/sha2.h>
extern "C" int native_ufs_lun_read(unsigned lun, uint64_t lba, uint32_t blocks, void *dst) __attribute__((weak_import));
#include "QcomRpmh.h"
#include "AmethystWifiW1.h"
#include "AmethystWifiW3.h"
#include "AmethystWifiW1Glue.h"
#include "AmethystWifiW2.h"

namespace {
uint32_t gReads;        // MMIO and SPMI register reads
uint32_t gSpmiCmds;     // SPMI observer read commands
// Per pin, from the read-only APID map (surveyPmic): candidates, the picked apid and its owner; N3b's gate uses pin 0 (ppid 0x0bc).
struct PinFound {unsigned candidates; int apid, owner;} gPin[AW0_PIN_COUNT];

uint64_t msSince(uint64_t t) {uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time() - t, &ns); return ns / 1000000ull;}
uint32_t ld(uintptr_t a) {uint32_t v; __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(a) : "memory"); ++gReads; return v;}

struct RoMap {
    IOMemoryMap *map = nullptr; uintptr_t va = 0;
    bool open(uint64_t pa, uint64_t bytes) {
        IODeviceMemory *m = IODeviceMemory::withRange(pa, bytes);
        if (!m) return false;
        map = m->map(kIOMapAnywhere | kIOMapInhibitCache | kIOMapReadOnly);
        m->release();
        va = map ? map->getVirtualAddress() : 0;
        return va && map->getLength() >= bytes;
    }
    ~RoMap() {if (map) map->release();}
};

// ---- R1 SMEM (AmethystWifiW0.h aw0_smem_*: read halves of asteroids QcomSmem.c) on the read-only window
uint32_t smemRd(void *ctx, uint32_t at) {return ld(reinterpret_cast<uintptr_t>(ctx) + at);}
// A missing item is not retried; a corrupt one (a remote allocation in progress) 3 times, 10 ms apart.
int smemFindRetry(void *c, const AW0Part &p, uint16_t item, uint32_t *off, uint32_t *size) {
    int rc = aw0_smem_find(c, smemRd, &p, item, off, size);
    for (unsigned i = 0; rc == -4 && i < 3; ++i) {IOSleep(10); rc = aw0_smem_find(c, smemRd, &p, item, off, size);}
    return rc;
}

void surveySmem(int &verdict) {
    RoMap m;
    if (!m.open(AW0_SMEM_BASE, AW0_SMEM_BYTES)) {IOLog("AMETHYST WIFI: w0 smem map failed\n"); verdict = -301; return;}
    void *s = reinterpret_cast<void *>(m.va);
    AW0Part wp{}, gp{};
    uint32_t tocCount = 0;
    const int rw = aw0_smem_partition(s, smemRd, AW0_SMEM_BYTES, AW0_HOST_APPS, AW0_HOST_WPSS, &wp, &tocCount);
    const int rg = aw0_smem_partition(s, smemRd, AW0_SMEM_BYTES, AW0_HOST_GLOBAL, AW0_HOST_GLOBAL, &gp, nullptr);
    if (rw == -1) {IOLog("AMETHYST WIFI: w0 smem toc invalid\n"); if (verdict == 1) verdict = -302; return;}
    char items[160]; size_t at = 0; items[0] = 0;
    const uint16_t list[] = {478, 479, 480, 616, 617};
    uint32_t off617 = 0, size617 = 0; int rc617 = -7;
    for (uint16_t item : list) {
        uint32_t off = 0, size = 0; int rc = -2;
        if (!rw) rc = smemFindRetry(s, wp, item, &off, &size);
        if (rc == -7 && !rg) rc = smemFindRetry(s, gp, item, &off, &size);   // a global item is a finding too
        if (item == 617) {rc617 = rc; off617 = off; size617 = size;}
        int n = rc == 0 ? snprintf(items + at, sizeof items - at, " %u=%u", item, size)
                        : snprintf(items + at, sizeof items - at, " %u=%s", item, rc == -7 ? "-" : rc == -4 ? "corrupt" : "nopart");
        if (n > 0 && (size_t)n < sizeof items - at) at += (size_t)n;
    }
    IOLog("AMETHYST WIFI: w0 smem toc=v1 n=%u part apps-wpss=%s global=%s items%s\n", tocCount,
          rw == 0 ? "ok" : rw == -2 ? "missing" : "bad", rg == 0 ? "ok" : rg == -2 ? "missing" : "bad", items);
    // SMP2P item 617 (WPSS -> APPS): what a previous boot or the bootloader left (asteroids QcomSmp2p.c check_in / find_in / in_value)
    if (rc617 || size617 < 20) {IOLog("AMETHYST WIFI: w0 smp2p617 absent (WPSS never brought up its outbound state this power cycle)\n"); return;}
    const uint32_t magic = smemRd(s, off617), ver = smemRd(s, off617 + 4), pids = smemRd(s, off617 + 8), counts = smemRd(s, off617 + 12);
    const unsigned valid = counts >> 16, total = counts & 0xffff;
    const bool ok = magic == AW0_SMP2P_MAGIC && (ver & 0xff) == 1 && total <= 16 && valid <= total && 20 + 20 * valid <= size617;
    IOLog("AMETHYST WIFI: w0 smp2p617 magic=%08x ver=%x pids=%08x entries=%u/%u%s\n", magic, ver, pids, valid, total, ok ? "" : " (invalid)");
    if (!ok) return;
    for (unsigned i = 0; i < valid; ++i) {
        char name[17]; uint32_t w[4];
        for (unsigned k = 0; k < 4; ++k) w[k] = smemRd(s, off617 + 20 + 20 * i + 4 * k);
        memcpy(name, w, 16); name[16] = 0;
        for (unsigned k = 0; k < 16; ++k) if (name[k] && (name[k] < 0x20 || name[k] > 0x7e)) name[k] = '?';
        const uint32_t value = smemRd(s, off617 + 20 + 20 * i + 16);
        IOLog("AMETHYST WIFI: w0 smp2p617 entry %u %s=%08x%s\n", i, name, value,
              !strcmp(name, "slave-kernel") ? aw0_slave_kernel_text(value) : "");
    }
}

// ---- R2 cmd-db: the rails and ARCs the WPSS/WCN need (copy, then qcom_cmd_db_find)
void surveyCmdDb(int &verdict) {
    RoMap m;
    if (!m.open(AW0_CMD_DB_BASE, AW0_CMD_DB_BYTES)) {IOLog("AMETHYST WIFI: w0 cmddb map failed\n"); if (verdict == 1) verdict = -301; return;}
    uint8_t *copy = static_cast<uint8_t *>(IOMallocData(AW0_CMD_DB_BYTES));
    if (!copy) {IOLog("AMETHYST WIFI: w0 cmddb no memory\n"); return;}
    for (uint32_t i = 0; i < AW0_CMD_DB_BYTES / 4; ++i) {uint32_t w = ld(m.va + 4 * i); memcpy(copy + 4 * i, &w, 4);}
    char line[240]; size_t at = 0; line[0] = 0;
    bool haveCx = false, haveMx = false;
    for (unsigned i = 0; i < AW0_RAIL_COUNT; ++i) {
        QcomRpmhResource r{};
        const int rc = qcom_cmd_db_find(copy, AW0_CMD_DB_BYTES, aw0_rails[i], &r);
        if (!rc && !strcmp(aw0_rails[i], "cx.lvl")) haveCx = true;
        if (!rc && !strcmp(aw0_rails[i], "mx.lvl")) haveMx = true;
        int n = rc ? snprintf(line + at, sizeof line - at, " %s=-", aw0_rails[i])
                   : snprintf(line + at, sizeof line - at, " %s=%x/%u", aw0_rails[i], r.address, r.level_count);
        if (n > 0 && (size_t)n < sizeof line - at) at += (size_t)n;
    }
    IOFreeData(copy, AW0_CMD_DB_BYTES);
    IOLog("AMETHYST WIFI: w0 cmddb%s\n", line);
    if ((!haveCx || !haveMx) && verdict == 1) verdict = -303;
}

// ---- R3 AOSS QMP message RAM: magic, version, channel-up words (no send engine)
void surveyAoss(int &verdict) {
    RoMap m;
    if (!m.open(AW0_AOSS_BASE, 0x1000)) {IOLog("AMETHYST WIFI: w0 aoss map failed\n"); if (verdict == 1) verdict = -301; return;}
    IOLog("AMETHYST WIFI: w0 aoss magic=%08x ver=%08x up=%08x %08x %08x %08x\n", ld(m.va), ld(m.va + 4), ld(m.va + 0x0c), ld(m.va + 0x14),
          ld(m.va + 0x24), ld(m.va + 0x2c));
}

// ---- R4 apps SMMU: the SMRs that match WLAN streams 0x1400/0x1401, their S2CR and bank; free SMRs (plain LDR only: Gunyah)
void surveySmmu(int &verdict) {
    RoMap m;
    if (!m.open(AW0_SMMU_BASE, AW0_SMMU_BYTES)) {IOLog("AMETHYST WIFI: w0 smmu map failed\n"); if (verdict == 1) verdict = -301; return;}
    const uint32_t id0 = ld(m.va + 0x20), id1 = ld(m.va + 0x24);
    const unsigned count = id0 & 255, banks = id1 & 255, pages = 1u << (((id1 >> 28) & 7) + 1);
    if (!(id0 & (1u << 27)) || (id1 >> 31) || !count || count > 128 || !banks || banks > 128 || (pages + banks) * 4096u > AW0_SMMU_BYTES) {
        IOLog("AMETHYST WIFI: w0 smmu geometry unsupported id0=%08x id1=%08x\n", id0, id1); return;
    }
    unsigned freeSmr = 0;
    for (unsigned slot = 0; slot < count; ++slot) if (!(ld(m.va + 0x800 + 4 * slot) & 0x80000000u)) ++freeSmr;
    static const unsigned kStreams[2] = {0x1400u, 0x1401u};
    for (unsigned stream : kStreams) {
        unsigned matches = 0;
        for (unsigned slot = 0; slot < count; ++slot) {
            const uint32_t smr = ld(m.va + 0x800 + 4 * slot);
            if (!aw0_smr_matches(smr, stream)) continue;
            ++matches;
            const uint32_t s2cr = ld(m.va + 0xc00 + 4 * slot);
            const unsigned bank = s2cr & 255, type = (s2cr >> 16) & 3;
            if (type == 0 && bank < banks) {
                const uintptr_t cb = m.va + (pages + bank) * 4096u;
                IOLog("AMETHYST WIFI: w0 smmu sid=%x slot=%u smr=%08x s2cr=%08x bank=%u sctlr=%08x cbar=%08x ttbr0=%08x%08x fsr=%08x\n", stream,
                      slot, smr, s2cr, bank, ld(cb), ld(m.va + 0x1000 + 4 * bank), ld(cb + 0x24), ld(cb + 0x20), ld(cb + 0x58));
            } else {
                IOLog("AMETHYST WIFI: w0 smmu sid=%x slot=%u smr=%08x s2cr=%08x (%s)\n", stream, slot, smr, s2cr,
                      type == 1 ? "bypass" : type == 2 ? "fault" : "bank out of range");
            }
        }
        if (!matches) IOLog("AMETHYST WIFI: w0 smmu sid=%x no smr (unrouted)\n", stream);
    }
    IOLog("AMETHYST WIFI: w0 smmu id0=%08x smrs=%u banks=%u free_smr=%u\n", id0, count, banks, freeSmr);
}

// ---- R5 TLMM: WL_EN 44, SW_CTRL 45, BT_EN 53 (config +0, in/out +4)
void surveyTlmm(int &verdict) {
    char line[200]; size_t at = 0; line[0] = 0;
    static const unsigned kPins[3] = {44u, 45u, 53u};
    for (unsigned pin : kPins) {
        RoMap m;
        if (!m.open(AW0_TLMM_BASE + pin * 0x1000ull, 0x1000)) {IOLog("AMETHYST WIFI: w0 tlmm map failed pin %u\n", pin); if (verdict == 1) verdict = -301; return;}
        const uint32_t cfg = ld(m.va), io = ld(m.va + 4);
        int n = snprintf(line + at, sizeof line - at, " g%u=%08x/%08x(%s)", pin, cfg, io, aw0_tlmm_text(cfg, io));
        if (n > 0 && (size_t)n < sizeof line - at) at += (size_t)n;
    }
    IOLog("AMETHYST WIFI: w0 tlmm%s\n", line);
}

// ---- R8 SPMI: the two N3b pins (read protocol only)
uint32_t obsRead(void *ctx, unsigned off) {return ld(reinterpret_cast<uintptr_t>(ctx) + off);}
__attribute__((noinline)) void obsWrite(void *ctx, unsigned off, uint32_t value) {
    // Store site 1 of 2: the observer channel's EXT_READL command (AmethystSpmiRead.h), checked there to be a read opcode.
    ++gSpmiCmds;
    __asm__ volatile("str %w0, [%1]\n\tdsb sy" :: "r"(value), "r"(reinterpret_cast<uintptr_t>(ctx) + off) : "memory");
}
void obsDelay(void *) {IODelay(1);}
// pin_verdict 1 = both pins read, 6 registers each, rc 0 (12 commands); 0 otherwise. Never affected by the firmware part.
// APID choice as asteroids pmicGpio (699a7b7 AsteroidsWifi.cpp:414-419): of the APID-map entries with this ppid, the one whose
// ownership-table owner (cnfg 0xc42d000 + 4*apid, bits 2:0) is the apps EE 0, else the first. Every candidate is logged.
int surveyPmic(int &verdict) {
    RoMap core, cnfg;
    if (!core.open(AW0_SPMI_CORE, 0x3000) || !cnfg.open(AW0_SPMI_CNFG, 0x1000)) {IOLog("AMETHYST WIFI: w0 pmic core/cnfg map failed\n"); if (verdict == 1) verdict = -301; return 0;}
    const uint32_t version = ld(core.va), features = ld(core.va + 4);
    const unsigned count = features & 0x7ff;
    if (version < 0x70000000u || version >= 0x80000000u || !count || count > 1024) {
        IOLog("AMETHYST WIFI: w0 pmic arbiter unsupported version=%08x features=%08x: no commands\n", version, features); return 0;
    }
    IODeviceMemory *mem = IODeviceMemory::withRange(AW0_SPMI_OBSERVER, 0x8000);
    IOMemoryMap *obs = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (mem) mem->release();
    if (!obs || !obs->getVirtualAddress()) {IOLog("AMETHYST WIFI: w0 pmic observer map failed\n"); if (obs) obs->release(); if (verdict == 1) verdict = -301; return 0;}
    unsigned good = 0;
    for (unsigned k = 0; k < AW0_PIN_COUNT; ++k) {
        const AW0Pin &pin = aw0_pins[k];
        unsigned found = 0; int apid = -1, owner = -1;
        for (unsigned i = 0; i < count; ++i) {
            const uint32_t e = ld(core.va + 0x2000 + 4 * i);
            if (!e || ((e >> 8) & 0xfff) != pin.ppid) continue;
            const int o = (int)(ld(cnfg.va + 4 * i) & 7u);
            ++found;
            IOLog("AMETHYST WIFI: w0 pmic %s ppid=%03x candidate apid=%u map=%08x owner=%d\n", pin.name, pin.ppid, i, e, o);
            if (apid < 0 || (o == 0 && owner != 0)) {apid = (int)i; owner = o;}
        }
        gPin[k] = PinFound{found, apid, owner};
        if (apid < 0 || (unsigned)apid * 0x20u + 0x20u > 0x8000u) {
            IOLog("AMETHYST WIFI: w0 pmic %s ppid=%03x no apid: skipped, no commands\n", pin.name, pin.ppid); continue;
        }
        uint8_t v[6] = {}; uint32_t sts = 0; int rc = 0; unsigned done = 0;
        for (unsigned r = 0; r < 6 && !rc; ++r, ++done)
            rc = amethyst_spmi_read8(reinterpret_cast<void *>(obs->getVirtualAddress()), obsRead, obsWrite, obsDelay, (unsigned)apid, aw0_pin_regs[r], &v[r], &sts);
        char text[96];
        aw0_pin_text(v, text, sizeof text);
        IOLog("AMETHYST WIFI: w0 pmic %s ppid=%03x apid=%d owner=%d of %u rc=%d sts/mode/vin/pull/out/en=%02x %02x %02x %02x %02x %02x (%s)\n", pin.name,
              pin.ppid, apid, owner, found, rc, v[0], v[1], v[2], v[3], v[4], v[5], rc ? "read failed" : text);
        if (!rc && done == 6) ++good;
    }
    obs->release();
    const int pv = good == AW0_PIN_COUNT && gSpmiCmds == 6 * AW0_PIN_COUNT;
    IOLog("AMETHYST WIFI: w0 pin_verdict=%d pins=%u/%u spmi_read_cmds=%u\n", pv, good, (unsigned)AW0_PIN_COUNT, gSpmiCmds);
    return pv;
}

// ---- W0b firmware (AmethystWifiFwSurvey.h): LUN 4 GPT entry 6 (sde6, the firmware FAT), read-only through native_ufs_lun_read
struct Lun {
    unsigned lun; uint64_t first; uint8_t *bounce; uint64_t cacheLba; uint8_t *cache; uint32_t cmds; uint64_t t0; bool failed;
};
int lunBlocks(Lun &l, uint64_t lba, uint32_t n, void *dst) {
    uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time() - l.t0, &ns);
    if (l.failed || l.cmds >= AW0_FW_MAX_CMDS || ns > AW0_FW_MAX_NS) {l.failed = true; return -1;}
    ++l.cmds;
    if (!native_ufs_lun_read(l.lun, lba, n, dst)) {l.failed = true; return -1;}
    return 0;
}
// byte range relative to l.first (blocks of 4096); small reads through a one-block cache
int lunRead(void *c, uint64_t off, uint32_t len, void *dst) {
    Lun &l = *static_cast<Lun *>(c);
    uint8_t *out = static_cast<uint8_t *>(dst);
    while (len) {
        const uint64_t lba = l.first + off / 4096; const uint32_t in = (uint32_t)(off % 4096);
        if (!in && len >= 4096) {
            const uint32_t n = len / 4096 > AW0_FW_BOUNCE / 4096 ? AW0_FW_BOUNCE / 4096 : len / 4096;
            if (lunBlocks(l, lba, n, l.bounce)) return -1;
            memcpy(out, l.bounce, n * 4096u);
            out += n * 4096u; off += n * 4096u; len -= n * 4096u;
            continue;
        }
        if (l.cacheLba != lba) {if (lunBlocks(l, lba, 1, l.cache)) {l.cacheLba = ~0ull; return -1;} l.cacheLba = lba;}
        const uint32_t take = len < 4096 - in ? len : 4096 - in;
        memcpy(out, l.cache + in, take);
        out += take; off += take; len -= take;
    }
    return 0;
}
void shaInit(void *c) {SHA256_Init(static_cast<SHA256_CTX *>(c));}
void shaUpdate(void *c, const void *d, size_t n) {SHA256_Update(static_cast<SHA256_CTX *>(c), d, n);}
void shaFinal(void *c, uint8_t out[32]) {SHA256_Final(out, static_cast<SHA256_CTX *>(c));}
unsigned gNotes;
void fwNote(void *, const char *name, const char *what, int rc) {
    if (++gNotes <= 24) IOLog("AMETHYST WIFI: w0b fw %s: %s (%d %s)\n", name, what, rc, rc < 0 ? awf_text(rc) : "");
}

int surveyFirmware() {
    if (!&native_ufs_lun_read) {IOLog("AMETHYST WIFI: w0b fw_verdict=0 (no native_ufs_lun_read in this kernel)\n"); return 0;}
    Lun l{AW0_FW_LUN, 0, nullptr, ~0ull, nullptr, 0, mach_absolute_time(), false};
    l.bounce = static_cast<uint8_t *>(IOMallocData(AW0_FW_BOUNCE));
    l.cache = static_cast<uint8_t *>(IOMallocData(4096));
    uint8_t *cluster = static_cast<uint8_t *>(IOMallocData(AWF_MAX_CLUSTER));
    uint8_t *mdt = static_cast<uint8_t *>(IOMallocData(AWF_MDT_MAX));
    AwfEnt *table = static_cast<AwfEnt *>(IOMallocData(sizeof(AwfEnt) * AWF_MAX_ENTRIES));
    SHA256_CTX *sha = static_cast<SHA256_CTX *>(IOMallocData(sizeof(SHA256_CTX)));
    int fv = 0;
    AwfGptPart part{}; AwfVol vol{}; AwfReport rep{};
    int grc = AWF_EIO, mrc = AWF_EIO;
    if (l.bounce && l.cache && cluster && mdt && table && sha) {
        grc = awf_gpt_entry(&l, lunRead, 4096, AW0_FW_GPT_INDEX, &part);
        if (!grc && (part.last - part.first + 1) > (1ull << 20)) grc = AWF_ERANGE;   // a firmware FAT above 4 GiB is not this partition
        if (!grc) {
            l.first = part.first; l.cacheLba = ~0ull;
            mrc = awf_mount(&vol, &l, lunRead, (part.last - part.first + 1) * 4096ull);
            if (!mrc) {
                AwfHash h{sha, shaInit, shaUpdate, shaFinal};
                fv = awf_fw_survey(&vol, AW0_FW_DIR, awf_pins, AWF_PIN_COUNT, &h, table, cluster, mdt, fwNote, nullptr, &rep);
            }
        }
    }
    uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time() - l.t0, &ns);
    IOLog("AMETHYST WIFI: w0b fw part lun=%u index=%u name=%s lba=%llx..%llx gpt=%s mount=%s fat%u cluster=%u\n", AW0_FW_LUN, AW0_FW_GPT_INDEX + 1,
          grc ? "-" : part.name, part.first, part.last, awf_text(grc), grc ? "-" : awf_text(mrc), vol.type, vol.cluster);
    IOLog("AMETHYST WIFI: w0b fw_verdict=%d dir=%s entries=%u ok=%u/%u missing=%u size=%u sha=%u read=%u extras=%u mdt=%s phnum=%u files=%u hash=%d/%u "
          "ufs_reads=%u t=%llu ms%s\n", fv, awf_text(rep.dir_rc), rep.entries, rep.ok, rep.pinned, rep.missing, rep.size_bad, rep.hash_bad, rep.read_bad,
          rep.extras, awf_text(rep.mdt_rc), rep.mdt.phnum, rep.mdt.files, rep.mdt.hash_index == ~0u ? -1 : (int)rep.mdt.hash_index, rep.mdt.hash_size,
          l.cmds, ns / 1000000ull, l.failed ? " (read budget or UFS error)" : "");
    if (l.bounce) IOFreeData(l.bounce, AW0_FW_BOUNCE);
    if (l.cache) IOFreeData(l.cache, 4096);
    if (cluster) IOFreeData(cluster, AWF_MAX_CLUSTER);
    if (mdt) IOFreeData(mdt, AWF_MDT_MAX);
    if (table) IOFreeData(table, sizeof(AwfEnt) * AWF_MAX_ENTRIES);
    if (sha) IOFreeData(sha, sizeof(SHA256_CTX));
    return fv;
}

// ---- N3b (PLAN-wifi.md 26, amethyst-wifi=3): PMK8550 GPIO5 writes through AmethystSpmiWrite.h (allow-list, read-back, revert)
uint32_t chnRead(void *ctx, unsigned off) {return ld(reinterpret_cast<uintptr_t>(ctx) + off);}
__attribute__((noinline)) void chnWrite(void *ctx, unsigned off, uint32_t value) {
    // Store site 2 of 2: WDATA0 / CMD of an RW channel page: apid 22's (0xc516000) through an3b_write8's allow-list, or (W2) apid 56's
    // (0xc538000) through aw2_s1j_write8's.
    if (off != 0x00 && off != 0x10) return;
    __asm__ volatile("str %w0, [%1]\n\tdsb sy" :: "r"(value), "r"(reinterpret_cast<uintptr_t>(ctx) + off) : "memory");
}
void n3bSleep(void *, unsigned ms) {IOSleep(ms);}
void n3bLog(void *, const char *fmt, ...) {va_list ap; va_start(ap, fmt); IOLogv(fmt, ap); va_end(ap);}
struct N3bResult {int verdict, left; unsigned writes, reverts, reads, refused;};
N3bResult runN3b(int pv) {
    N3bResult r{AN3B_PRE, 0, 0, 0, 0, 0};
    if (pv != 1) {IOLog("AMETHYST WIFI: n3b pre pin_verdict=%d: the pins were not both read, no write\n", pv); return r;}
    IODeviceMemory *om = IODeviceMemory::withRange(AW0_SPMI_OBSERVER, 0x8000);
    IOMemoryMap *obs = om ? om->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (om) om->release();
    IODeviceMemory *cm = IODeviceMemory::withRange(AN3B_CHANNEL_PA, 0x1000);
    IOMemoryMap *chn = cm ? cm->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (cm) cm->release();
    if (obs && obs->getVirtualAddress() && chn && chn->getVirtualAddress() && chn->getLength() >= 0x1000) {
        An3bIo io{reinterpret_cast<void *>(obs->getVirtualAddress()), obsRead, obsWrite, reinterpret_cast<void *>(chn->getVirtualAddress()), chnRead,
                  chnWrite, obsDelay, n3bSleep, n3bLog, nullptr, 0, 0, 0, 0, 0};
        r.verdict = an3b_run(&io, gPin[0].candidates, gPin[0].apid, gPin[0].owner, &r.left);
        r.writes = io.writes; r.reverts = io.reverts; r.reads = io.reads; r.refused = io.refused;
    } else {
        IOLog("AMETHYST WIFI: n3b observer/channel map failed: no write\n");
    }
    if (obs) obs->release();
    if (chn) chn->release();
    return r;
}

// ---- W1 hooks (AmethystWifiW1Glue.h)
int w1Sleepclk() {
    IODeviceMemory *om = IODeviceMemory::withRange(AW0_SPMI_OBSERVER, 0x8000);
    IOMemoryMap *obs = om ? om->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (om) om->release();
    IODeviceMemory *cm = IODeviceMemory::withRange(AN3B_CHANNEL_PA, 0x1000);
    IOMemoryMap *chn = cm ? cm->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (cm) cm->release();
    int rc = AN3B_PRE;
    if (obs && obs->getVirtualAddress() && chn && chn->getVirtualAddress() && chn->getLength() >= 0x1000) {
        An3bIo io{reinterpret_cast<void *>(obs->getVirtualAddress()), obsRead, obsWrite, reinterpret_cast<void *>(chn->getVirtualAddress()), chnRead,
                  chnWrite, obsDelay, n3bSleep, n3bLog, nullptr, 0, 0, 0, 0, 1};
        rc = an3b_set_keep(&io, gPin[0].candidates, gPin[0].apid, gPin[0].owner);
        IOLog("AMETHYST WIFI: w1 sleepclk rc=%d writes=%u read_cmds=%u refused=%u\n", rc, io.writes, io.reads, io.refused);
    } else {
        IOLog("AMETHYST WIFI: w1 sleepclk observer/channel map failed: no write\n");
    }
    if (obs) obs->release();
    if (chn) chn->release();
    return rc;
}
const AwfPin *pinOf(const char *name) {for (unsigned i = 0; i < AWF_PIN_COUNT; ++i) if (awf_ieq(awf_pins[i].name, name)) return &awf_pins[i]; return nullptr;}
void w1Release(Aw1Fw *fw) {
    for (unsigned i = 0; i < AW1_MAX_PIECES; ++i) if (fw->piece[i]) {IOFreeData(fw->piece[i], fw->size[i]); fw->piece[i] = nullptr;}
    if (Aw2Files *x = fw->extra)
        for (unsigned i = 0; i < x->count; ++i) if (x->file[i].data) {IOFreeData(x->file[i].data, x->file[i].size); x->file[i].data = nullptr;}
}
// Reads one file whole into a new buffer of its pinned size and checks its SHA-256. 0, or negative.
int w1ReadPinned(const AwfVol &v, const AwfEnt *table, unsigned n, const char *name, uint8_t *cluster, SHA256_CTX *sha, uint8_t **out, uint32_t *size) {
    *out = nullptr; *size = 0;
    const AwfEnt *e = awf_entry(table, n, name);
    const AwfPin *p = pinOf(name);
    if (!e || !p || e->size != p->size || !p->size) {IOLog("AMETHYST WIFI: w1 firmware %s: %s\n", name, !e ? "absent" : !p ? "NOT PINNED" : "SIZE != PIN"); return -2;}
    uint8_t *buf = static_cast<uint8_t *>(IOMallocData(p->size));
    if (!buf) return -12;
    AwfCopy k{buf, 0, p->size};
    const int rc = awf_read_file(&v, e, p->size, cluster, awf_copy_cb, &k);
    uint8_t digest[32];
    SHA256_Init(sha); SHA256_Update(sha, buf, p->size); SHA256_Final(digest, sha);
    if (rc || k.at != p->size || !aw1_sha_eq(digest, p->sha256)) {
        IOLog("AMETHYST WIFI: w1 firmware %s: %s (%d)\n", name, rc || k.at != p->size ? "READ FAILED" : "SHA-256 != PIN", rc);
        IOFreeData(buf, p->size);
        return rc ? rc : -3;
    }
    *out = buf; *size = p->size;
    return 0;
}
// W1-3: one open of image/qca6750 on LUN 4 GPT entry 6, no retries. wpss.mdt is read and checked too (its start must be wpss.b00).
int w1Firmware(Aw1Fw *fw) {
    Aw2Files *const extra = fw->extra;
    memset(fw, 0, sizeof *fw);
    fw->extra = extra;
    if (extra) memset(extra, 0, sizeof *extra);
    if (!&native_ufs_lun_read) return -19;
    Lun l{AW0_FW_LUN, 0, nullptr, ~0ull, nullptr, 0, mach_absolute_time(), false};
    l.bounce = static_cast<uint8_t *>(IOMallocData(AW0_FW_BOUNCE));
    l.cache = static_cast<uint8_t *>(IOMallocData(4096));
    uint8_t *cluster = static_cast<uint8_t *>(IOMallocData(AWF_MAX_CLUSTER));
    AwfEnt *table = static_cast<AwfEnt *>(IOMallocData(sizeof(AwfEnt) * AWF_MAX_ENTRIES));
    SHA256_CTX *sha = static_cast<SHA256_CTX *>(IOMallocData(sizeof(SHA256_CTX)));
    uint8_t *mdt = nullptr; uint32_t mdtSize = 0;
    int rc = l.bounce && l.cache && cluster && table && sha ? 0 : -12;
    AwfGptPart part{}; AwfVol vol{}; uint32_t dir = 0;
    AwfCollect k{table, 0, AWF_MAX_ENTRIES, 0};
    if (!rc) rc = awf_gpt_entry(&l, lunRead, 4096, AW0_FW_GPT_INDEX, &part);
    if (!rc && (part.last - part.first + 1) > (1ull << 20)) rc = AWF_ERANGE;
    if (!rc) {l.first = part.first; l.cacheLba = ~0ull; rc = awf_mount(&vol, &l, lunRead, (part.last - part.first + 1) * 4096ull);}
    if (!rc) rc = awf_open_dir(&vol, AW0_FW_DIR, &dir);
    if (!rc) rc = awf_dir_walk(&vol, dir, awf_collect_cb, &k);
    if (!rc && k.overflow) rc = AWF_EDIR;
    if (rc) IOLog("AMETHYST WIFI: w1 firmware volume/dir: %d %s\n", rc, awf_text(rc));
    // piece 0 (wpss.b00: the ELF and program headers) gives the layout
    if (!rc) rc = w1ReadPinned(vol, table, k.count, "wpss.b00", cluster, sha, &fw->piece[0], &fw->size[0]);
    if (!rc) {fw->files = fw->hashed = 1; rc = qcom_mdt_split(&fw->split, fw->piece[0], fw->size[0]) ? -20 : 0;}
    if (!rc && (fw->split.count > AW1_MAX_PIECES || fw->split.piece[0].size != fw->size[0])) rc = -21;
    if (!rc) {
        fw->count = fw->split.count;
        uint64_t psz[AW1_MAX_PIECES]; int64_t fsz[AW1_MAX_PIECES], pinsz[AW1_MAX_PIECES];
        for (unsigned i = 0; i < fw->count; ++i) {
            char name[16] = "wpss.b";
            name[6] = (char)('0' + i / 10); name[7] = (char)('0' + i % 10); name[8] = 0;
            const AwfEnt *e = awf_entry(table, k.count, name);
            const AwfPin *p = pinOf(name);
            psz[i] = fw->split.piece[i].size; fsz[i] = e ? (int64_t)e->size : -1; pinsz[i] = p ? (int64_t)p->size : -1;
        }
        const int bad = aw1_pieces_ok(psz, fsz, pinsz, fw->count);
        if (bad) {IOLog("AMETHYST WIFI: w1 firmware pieces vs files/pins: bad index %d\n", -bad - 1); rc = -22;}
        for (unsigned i = 1; !rc && i < fw->count; ++i) {
            if (!psz[i]) continue;
            char name[16] = "wpss.b";
            name[6] = (char)('0' + i / 10); name[7] = (char)('0' + i % 10); name[8] = 0;
            rc = w1ReadPinned(vol, table, k.count, name, cluster, sha, &fw->piece[i], &fw->size[i]);
            if (!rc) {++fw->files; ++fw->hashed; fw->bytes += fw->size[i];}
        }
        fw->bytes += fw->size[0];
    }
    if (!rc) rc = w1ReadPinned(vol, table, k.count, "wpss.mdt", cluster, sha, &mdt, &mdtSize);
    if (!rc) {++fw->files; ++fw->hashed; if (mdtSize < fw->size[0] || memcmp(mdt, fw->piece[0], fw->size[0])) {IOLog("AMETHYST WIFI: w1 firmware wpss.mdt does not start with wpss.b00\n"); rc = -23;}}
    if (mdt) IOFreeData(mdt, mdtSize);
    // W2-3: every pinned board file (bdwlan.b*, W2b: + bdwlan.elf) and regdb.bin, each read whole once and equal to its pin; one missing or wrong stops here
    for (unsigned i = 0; !rc && extra && i < AWF_PIN_COUNT; ++i) {
        const char *name = awf_pins[i].name;
        if (strncmp(name, "bdwlan.b", 8) && strcmp(name, "regdb.bin") && strcmp(name, "bdwlan.elf")) continue;   // W2b: + bdwlan.elf (board id 0xFF)
        if (extra->count >= AW2_MAX_FILES || strlen(name) >= sizeof extra->file[0].name) {rc = -24; break;}
        Aw2File &f = extra->file[extra->count];
        strlcpy(f.name, name, sizeof f.name);
        rc = w1ReadPinned(vol, table, k.count, name, cluster, sha, &f.data, &f.size);
        if (!rc) {++extra->count; ++extra->hashed; extra->bytes += f.size;}
    }
    IOLog("AMETHYST WIFI: w1 firmware read rc=%d ufs_reads=%u t=%llu ms%s\n", rc, l.cmds, msSince(l.t0), l.failed ? " (read budget or UFS error)" : "");
    if (l.bounce) IOFreeData(l.bounce, AW0_FW_BOUNCE);
    if (l.cache) IOFreeData(l.cache, 4096);
    if (cluster) IOFreeData(cluster, AWF_MAX_CLUSTER);
    if (table) IOFreeData(table, sizeof(AwfEnt) * AWF_MAX_ENTRIES);
    if (sha) IOFreeData(sha, sizeof(SHA256_CTX));
    if (rc) w1Release(fw);
    return rc;
}
// ---- W2 S1J (PLAN-wifi.md 32-33): PMR735B GPIO1, apid 56; the APID-map word and owner are read again (read-only) for the gate
int s1jRead8(void *io, uint8_t reg, uint8_t *v) {
    Aw2S1jIo *x = static_cast<Aw2S1jIo *>(io);
    uint32_t sts = 0;
    return amethyst_spmi_read8(x->obs, x->obs_read, x->obs_write, obsDelay, AW2_S1J_APID, reg, v, &sts);
}
int w2S1j(unsigned acked) {
    if (acked != AW2_RAILS) {IOLog("AMETHYST WIFI: w2 s1j not touched: %u of %u rails acknowledged\n", acked, AW2_RAILS); return -11;}
    const int apid = gPin[1].apid;
    uint32_t map = 0; int owner = -1;
    {
        RoMap core, cnfg;
        if (apid >= 0 && apid < 1024 && core.open(AW0_SPMI_CORE, 0x3000) && cnfg.open(AW0_SPMI_CNFG, 0x1000)) {
            map = ld(core.va + 0x2000 + 4 * (unsigned)apid);
            owner = (int)(ld(cnfg.va + 4 * (unsigned)apid) & 7u);
        }
    }
    IODeviceMemory *om = IODeviceMemory::withRange(AW0_SPMI_OBSERVER, 0x8000);
    IOMemoryMap *obs = om ? om->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (om) om->release();
    IODeviceMemory *cm = IODeviceMemory::withRange(AW2_S1J_CHANNEL_PA, 0x1000);
    IOMemoryMap *chn = cm ? cm->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (cm) cm->release();
    int rc = -1;
    if (obs && obs->getVirtualAddress() && chn && chn->getVirtualAddress() && chn->getLength() >= 0x1000) {
        Aw2S1jIo io{reinterpret_cast<void *>(obs->getVirtualAddress()), obsRead, obsWrite, reinterpret_cast<void *>(chn->getVirtualAddress()), chnRead,
                    chnWrite, obsDelay, n3bLog, nullptr, 0, 0, 0, s1jRead8};
        rc = aw2_s1j_run(&io, acked, apid, owner, map);
        IOLog("AMETHYST WIFI: w2 s1j writes=%u read_cmds=%u refused=%u\n", io.writes, io.reads, io.refused);
    } else {
        IOLog("AMETHYST WIFI: w2 s1j observer/channel map failed: no write\n");
    }
    if (obs) obs->release();
    if (chn) chn->release();
    return rc;
}
const Aw1Hooks gW1Hooks = {w1Sleepclk, w1Firmware, w1Release, w2S1j};

unsigned gMode;
void worker(void *, wait_result_t) {
    IOSleep(AW0_DELAY_MS);
    const uint64_t t0 = mach_absolute_time();
    IOLog("AMETHYST WIFI: w0 start mode=%u (%s; %s; %s)\n", gMode,
          gMode == 7 ? "the W0b survey, then W3 to the self-test scan, then W4: en0, the supplicant's control socket and launch service, join from Settings, 300 s hold" :
          gMode == 6 ? "the W0b survey, then W3: W1 to GLINK, supplies + S1J, then ath11k (its own WLFW session), self-test scan, 300 s soak" :
          gMode == 5 ? "the W0b survey, then W2: W1 to WLFW, supplies + S1J, WLFW QMI to FW_READY, serviced" :
          gMode == 4 ? "the W0b survey, then W1: WPSS start (PAS 6), GLINK/QRTR, 60 s watch" :
          gMode == 3 ? "the W0b survey, then N3b: PMK8550 GPIO5 writes + read-back + 10 s hold + revert" : "read-only detection; no PMIC write",
          gMode >= 4 ? "firmware load + WPSS boot after the survey" : "no firmware load, no WPSS boot",
          gMode >= 2 ? "pins first, then the hardware reads, then the firmware FAT" : "hardware reads, then pins");
    const bool b = gMode >= 2;
    int verdict = 1, pv = 0, fv = -1;
    if (b) pv = surveyPmic(verdict);
    surveySmem(verdict);
    surveyCmdDb(verdict);
    surveyAoss(verdict);
    surveySmmu(verdict);
    surveyTlmm(verdict);
    if (!b) pv = surveyPmic(verdict);
    if (!pv && verdict == 1) verdict = -304;     // a pin not read is a negative hardware verdict (W0a scored it 1)
    uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time() - t0, &ns);
    IOLog("AMETHYST WIFI: w0 verdict=%d pin_verdict=%d reads=%u mmio_stores=0 spmi_read_cmds=%u t=%llu ms\n", verdict, pv, gReads, gSpmiCmds, ns / 1000000ull);
    if (b) fv = surveyFirmware();
    if (b) IOLog("AMETHYST WIFI: w0b done pin_verdict=%d fw_verdict=%d (separate: N3b is decided on pin_verdict alone)\n", pv, fv);
    if (gMode == 4) {
        if (pv != 1 || fv != 1) {
            IOLog("AMETHYST WIFI: w1 not started: pin_verdict=%d fw_verdict=%d (both must be 1)\n", pv, fv);
            IOLog("AMETHYST WIFI: w1 done verdict=-420 step=survey ready_ms=0 wlfw=- fatal=0 state=not-started t=%llu ms (safe to shut down)\n",
                  msSince(t0));
        } else {
            amethyst_wifi_w1_run(&gW1Hooks, t0);
        }
    }
    if (gMode == 5) {
        if (pv != 1 || fv != 1) {
            IOLog("AMETHYST WIFI: w2 not started: pin_verdict=%d fw_verdict=%d (both must be 1)\n", pv, fv);
            IOLog("AMETHYST WIFI: w2 done verdict=-520 step=survey state=not-started t=%llu ms (safe to shut down)\n", msSince(t0));
        } else {
            amethyst_wifi_w2_run(&gW1Hooks, t0);   // services the WPSS for the boot after a start
        }
    }
    if (gMode == 6 || gMode == 7) {   // 7 = W4: W3's path; AmethystWifiW3.cpp's thread continues into W4 after its scan
        if (pv != 1 || fv != 1) {
            IOLog("AMETHYST WIFI: w3 not started: pin_verdict=%d fw_verdict=%d (both must be 1)\n", pv, fv);
            IOLog("AMETHYST WIFI: w3 done verdict=%d step=survey state=not-started t=%llu ms (safe to shut down)\n", AW3_E_PINS, msSince(t0));
        } else {
            amethyst_wifi_w3_run(&gW1Hooks, t0);   // services GLINK for the boot after a start
        }
    }
    if (gMode == 3) {
        const N3bResult r = runN3b(pv);
        absolutetime_to_nanoseconds(mach_absolute_time() - t0, &ns);
        IOLog("AMETHYST WIFI: n3b verdict=%d writes=%u reverts=%u read_cmds=%u refused=%u left=%s\n", r.verdict, r.writes, r.reverts, r.reads,
              r.refused, r.left ? "SET" : "as-found");
        IOLog("AMETHYST WIFI: n3b done verdict=%d pin_verdict=%d fw_verdict=%d left=%s spmi_cmds=%u t=%llu ms (safe to shut down)\n", r.verdict, pv, fv,
              r.left ? "SET" : "as-found", gSpmiCmds + r.writes, ns / 1000000ull);
    }
    thread_terminate(current_thread());
}
}  // namespace

extern "C" void amethyst_wifi_w0_start(void) {
    unsigned mode = 0;
    if (!PE_parse_boot_argn("amethyst-wifi", &mode, sizeof mode) || (mode < 1 || mode > 7)) return;
    static bool started = false;
    if (__atomic_exchange_n(&started, true, __ATOMIC_ACQ_REL)) return;
    gMode = mode;
    thread_t thread = nullptr;
    if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS) {thread_set_thread_name(thread, "amethyst-wifi-w0"); thread_deallocate(thread);}
    else IOLog("AMETHYST WIFI: w0 thread start failed\n");
}
