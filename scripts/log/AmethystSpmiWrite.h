// SPDX-License-Identifier: BSD-2-Clause-Patent
// N3b (PLAN-wifi.md section 26): the first SPMI writes, PMK8550 GPIO5 (ppid 0x0bc, apid 22, the WCN sleep clock) only.
// Pure C over callbacks so the host test (check-wifi-n3b.c) drives the same code against a model arbiter.
//
// Write protocol (asteroids 699a7b7 BootResetCore.h br_write8; mainline spmi-pmic-arb v7): the RW channel of an APID is
// chnls 0xc500000 + 0x1000 * apid; store WDATA0 (+0x10) = value, then CMD (+0x00) = EXT_WRITEL(0) << 27 | reg << 4 | 0 (one byte),
// then poll STATUS (+0x08): bit 0 done, bits 1..3 failed/denied/dropped. The caller maps exactly that one page (offsets here are
// relative to it). Read-back through the observer channel (AmethystSpmiRead.h, proven by W0a/W0b).
//
// Gates (owner, 2026-12-09):
//  - every write goes through an3b_write8, which refuses (before any store) a tuple not in an3b_allow and any write past AN3B_MAX_WRITES;
//  - the pre-write state must read exactly 80 00 00 04 00 80 (sts mode vin pull out en), else no write;
//  - after each write: read-back of the register and status 0x08 (must be 80); a mismatch, an error bit or a timeout stops the
//    forward writes and reverts exactly the writes made, in reverse order;
//  - set state 80 01 00 05 02 80, hold 10 s (0x08 read at 1 s and 10 s), revert all five in reverse order, final read = the pre state.
#ifndef AMETHYST_SPMI_WRITE_H
#define AMETHYST_SPMI_WRITE_H
#include <stdint.h>
#include "AmethystSpmiRead.h"

#define AN3B_PPID 0x0bcu
#define AN3B_APID 22u
#define AN3B_CHNLS 0x0c500000ull
#define AN3B_CHANNEL_PA (AN3B_CHNLS + 0x1000ull * AN3B_APID)   /* 0xc516000: the only page written */
#define AN3B_MAX_WRITES 10u
#define AN3B_HOLD_MS 10000u
#define AN3B_POLLS 1000u

enum {AN3B_OK = 1, AN3B_PRE = -310, AN3B_STATUS = -311, AN3B_TIMEOUT = -312, AN3B_READBACK = -313, AN3B_HOLD = -314, AN3B_REVERT = -315,
      AN3B_REFUSED = -316, AN3B_READ = -317};

typedef struct {unsigned ppid, apid; uint8_t reg, value;} An3bTuple;
// Forward (asteroids sleepClock order 0x40 0x41 0x42 0x44 0x46) and revert (reverse order, back to W0b's values). 8 distinct tuples.
static const An3bTuple an3b_forward[5] = {{0x0bc, 22, 0x40, 0x01}, {0x0bc, 22, 0x41, 0x00}, {0x0bc, 22, 0x42, 0x05}, {0x0bc, 22, 0x44, 0x02},
                                          {0x0bc, 22, 0x46, 0x80}};
static const An3bTuple an3b_allow[8] = {{0x0bc, 22, 0x40, 0x01}, {0x0bc, 22, 0x41, 0x00}, {0x0bc, 22, 0x42, 0x05}, {0x0bc, 22, 0x44, 0x02},
                                        {0x0bc, 22, 0x46, 0x80}, {0x0bc, 22, 0x44, 0x00}, {0x0bc, 22, 0x42, 0x04}, {0x0bc, 22, 0x40, 0x00}};
#define AN3B_ALLOW_COUNT (sizeof an3b_allow / sizeof an3b_allow[0])
// registers in aw0_pin_regs order: 0x08 0x40 0x41 0x42 0x44 0x46
static const uint8_t an3b_regs[6] = {0x08, 0x40, 0x41, 0x42, 0x44, 0x46};
static const uint8_t an3b_pre[6] = {0x80, 0x00, 0x00, 0x04, 0x00, 0x80};
static const uint8_t an3b_set[6] = {0x80, 0x01, 0x00, 0x05, 0x02, 0x80};

typedef struct {
    void *obs;                 // observer base (EE 0), for amethyst_spmi_read8
    uint32_t (*obs_read)(void *, unsigned);
    void (*obs_write)(void *, unsigned, uint32_t);
    void *chn;                 // the apid's RW channel page (AN3B_CHANNEL_PA)
    uint32_t (*chn_read)(void *, unsigned);
    void (*chn_write)(void *, unsigned, uint32_t);
    void (*delay_us)(void *);  // one poll step
    void (*sleep_ms)(void *, unsigned);
    void (*log)(void *, const char *fmt, ...);
    void *ctx;
    // counters (results)
    unsigned writes, refused, reads, reverts;
    // W1 (PLAN-wifi.md 29-30, owner W1-1): keep = 1 narrows the allow-list to the 5 forward tuples and the cap to 5 writes (the revert
    // tuples become refused), and an3b_set_keep sets the clock with no hold and no revert. 0 (N3b, the default) leaves N3b unchanged.
    unsigned keep;
} An3bIo;

static inline int an3b_allowed(unsigned ppid, unsigned apid, uint8_t reg, uint8_t value, unsigned keep) {
    for (unsigned i = 0; i < (keep ? 5u : AN3B_ALLOW_COUNT); ++i)
        if (an3b_allow[i].ppid == ppid && an3b_allow[i].apid == apid && an3b_allow[i].reg == reg && an3b_allow[i].value == value) return 1;
    return 0;
}

// One write command. 0 done; AN3B_REFUSED (no store made), AN3B_STATUS (error bits), AN3B_TIMEOUT.
static inline int an3b_write8(An3bIo *io, unsigned ppid, unsigned apid, uint8_t reg, uint8_t value, uint32_t *status) {
    *status = 0;
    if (!an3b_allowed(ppid, apid, reg, value, io->keep) || io->writes >= (io->keep ? 5u : AN3B_MAX_WRITES)) {++io->refused; return AN3B_REFUSED;}
    ++io->writes;
    // H1b: the shared SPMI lock (AmethystSpmiRead.h); busy -> AN3B_TIMEOUT with no command issued (the caller reverts as for a timeout)
    if (amethyst_spmi_lock(io->ctx, io->delay_us)) return AN3B_TIMEOUT;
    int rc = AN3B_TIMEOUT;
    io->chn_write(io->chn, 0x10, value);                       // WDATA0
    io->chn_write(io->chn, 0x00, (0u << 27) | ((uint32_t)reg << 4) | 0u);               // CMD: EXT_WRITEL, 1 byte
    for (unsigned i = 0; i < AN3B_POLLS; ++i) {
        *status = io->chn_read(io->chn, 0x08);
        if (*status & 1u) {rc = (*status & 0xeu) ? AN3B_STATUS : 0; break;}
        io->delay_us(io->ctx);
    }
    amethyst_spmi_unlock();
    return rc;
}
static inline int an3b_read(An3bIo *io, uint8_t reg, uint8_t *v) {
    uint32_t sts = 0;
    ++io->reads;
    return amethyst_spmi_read8(io->obs, io->obs_read, io->obs_write, io->delay_us, AN3B_APID, reg, v, &sts);
}
static inline int an3b_read6(An3bIo *io, uint8_t v[6]) {
    for (unsigned i = 0; i < 6; ++i) if (an3b_read(io, an3b_regs[i], &v[i])) return AN3B_READ;
    return 0;
}
static inline int an3b_eq6(const uint8_t a[6], const uint8_t b[6]) {for (unsigned i = 0; i < 6; ++i) if (a[i] != b[i]) return 0; return 1;}
static inline uint8_t an3b_pre_of(uint8_t reg) {for (unsigned i = 0; i < 6; ++i) if (an3b_regs[i] == reg) return an3b_pre[i]; return 0xff;}

// Writes + read-back + status of one step. 0 ok, or the verdict code. tag: "write" or "revert".
static inline int an3b_step(An3bIo *io, const char *tag, unsigned n, uint8_t reg, uint8_t value) {
    uint32_t cmd = 0; uint8_t back = 0, st = 0;
    int rc = an3b_write8(io, AN3B_PPID, AN3B_APID, reg, value, &cmd);
    int rb = rc ? -1 : an3b_read(io, reg, &back);
    int rs = rc ? -1 : an3b_read(io, 0x08, &st);
    int verdict = rc ? rc : rb ? AN3B_READ : rs ? AN3B_READ : back != value ? AN3B_READBACK : st != 0x80 ? AN3B_READBACK : 0;
    io->log(io->ctx, "AMETHYST WIFI: %s %s %u reg=%02x value=%02x cmd_status=%08x readback=%02x sts=%02x %s\n", io->keep ? "w1 sleepclk" : "n3b", tag, n, reg, value, cmd, back, st,
            verdict == 0 ? "ok" : verdict == AN3B_REFUSED ? "REFUSED" : verdict == AN3B_STATUS ? "STATUS-ERROR" :
            verdict == AN3B_TIMEOUT ? "TIMEOUT" : verdict == AN3B_READ ? "READ-FAILED" : "MISMATCH");
    return verdict;
}

// The whole N3b sequence. candidates/owner/apid: from the read-only APID map of ppid 0x0bc. Returns the verdict (1 or negative);
// *left_set = 1 when the final state is not the pre state (the revert did not restore it).
static inline int an3b_run(An3bIo *io, unsigned candidates, int apid, int owner, int *left_set) {
    uint8_t v[6] = {0};
    *left_set = 0;
    if (candidates != 1 || apid != (int)AN3B_APID || owner != 0) {
        io->log(io->ctx, "AMETHYST WIFI: n3b pre ppid=%03x candidates=%u apid=%d owner=%d: not the one apid owned by EE 0, no write\n", AN3B_PPID,
                candidates, apid, owner);
        return AN3B_PRE;
    }
    int rc = an3b_read6(io, v);
    io->log(io->ctx, "AMETHYST WIFI: n3b pre ppid=%03x apid=%u owner=0 sts/mode/vin/pull/out/en=%02x %02x %02x %02x %02x %02x %s\n", AN3B_PPID, AN3B_APID,
            v[0], v[1], v[2], v[3], v[4], v[5], rc ? "READ-FAILED, no write" : an3b_eq6(v, an3b_pre) ? "= expected, writing" : "NOT 80 00 00 04 00 80, no write");
    if (rc || !an3b_eq6(v, an3b_pre)) return AN3B_PRE;
    int verdict = AN3B_OK;
    unsigned done = 0;
    for (; done < 5; ++done) {
        rc = an3b_step(io, "write", done + 1, an3b_forward[done].reg, an3b_forward[done].value);
        if (rc) {verdict = rc; ++done; break;}   // the failed write may have landed: revert it too
    }
    if (verdict == AN3B_OK) {
        rc = an3b_read6(io, v);
        io->log(io->ctx, "AMETHYST WIFI: n3b set %02x %02x %02x %02x %02x %02x %s\n", v[0], v[1], v[2], v[3], v[4], v[5],
                rc ? "READ-FAILED" : an3b_eq6(v, an3b_set) ? "= expected" : "MISMATCH");
        if (rc || !an3b_eq6(v, an3b_set)) verdict = AN3B_READBACK;
    }
    if (verdict == AN3B_OK) {
        uint8_t s1 = 0, s10 = 0;
        io->sleep_ms(io->ctx, 1000);
        int r1 = an3b_read(io, 0x08, &s1);
        io->sleep_ms(io->ctx, AN3B_HOLD_MS - 1000);
        int r10 = an3b_read(io, 0x08, &s10);
        const int ok = !r1 && !r10 && s1 == 0x80 && s10 == 0x80;
        io->log(io->ctx, "AMETHYST WIFI: n3b hold %u ms sts@1s=%02x sts@10s=%02x %s\n", AN3B_HOLD_MS, s1, s10, ok ? "ok" : "CHANGED");
        if (!ok) verdict = AN3B_HOLD;
    }
    // Revert: every write made, newest first, back to the pre value. Each is tried even if an earlier revert failed.
    unsigned bad = 0;
    for (unsigned k = done; k-- > 0;) {
        const uint8_t reg = an3b_forward[k].reg;
        ++io->reverts;
        if (an3b_step(io, "revert", done - k, reg, an3b_pre_of(reg))) ++bad;
    }
    rc = an3b_read6(io, v);
    *left_set = rc || !an3b_eq6(v, an3b_pre);
    io->log(io->ctx, "AMETHYST WIFI: n3b reverted %02x %02x %02x %02x %02x %02x %s\n", v[0], v[1], v[2], v[3], v[4], v[5],
            rc ? "READ-FAILED" : *left_set ? "NOT the pre state" : "= pre state");
    if ((bad || *left_set) && verdict == AN3B_OK) verdict = AN3B_REVERT;
    return verdict;
}
// W1 step "sleepclk" (owner W1-1: kept set for the boot): the N3b gate (one apid 22 owned by EE 0, pre state 80 00 00 04 00 80), the 5
// forward writes each with read-back + status, the set read. A failure stops (W1's rule: nothing undone; the log names the step).
// 0 set, or the N3b verdict code. Sets io->keep.
static inline int an3b_set_keep(An3bIo *io, unsigned candidates, int apid, int owner) {
    uint8_t v[6] = {0};
    io->keep = 1;
    if (candidates != 1 || apid != (int)AN3B_APID || owner != 0) {
        io->log(io->ctx, "AMETHYST WIFI: w1 sleepclk pre ppid=%03x candidates=%u apid=%d owner=%d: not the one apid owned by EE 0, no write\n",
                AN3B_PPID, candidates, apid, owner);
        return AN3B_PRE;
    }
    int rc = an3b_read6(io, v);
    const int pre = !rc && an3b_eq6(v, an3b_pre);
    io->log(io->ctx, "AMETHYST WIFI: w1 sleepclk pre %02x %02x %02x %02x %02x %02x %s\n", v[0], v[1], v[2], v[3], v[4], v[5],
            rc ? "READ-FAILED, no write" : pre ? "= expected, writing" : "NOT 80 00 00 04 00 80, no write");
    if (!pre) return AN3B_PRE;
    for (unsigned k = 0; k < 5; ++k)
        if ((rc = an3b_step(io, "write", k + 1, an3b_forward[k].reg, an3b_forward[k].value))) return rc;
    rc = an3b_read6(io, v);
    const int set = !rc && an3b_eq6(v, an3b_set);
    io->log(io->ctx, "AMETHYST WIFI: w1 sleepclk set %02x %02x %02x %02x %02x %02x %s (kept for the boot)\n", v[0], v[1], v[2], v[3], v[4], v[5],
            rc ? "READ-FAILED" : set ? "= expected" : "MISMATCH");
    return set ? 0 : rc ? AN3B_READ : AN3B_READBACK;
}
#endif
