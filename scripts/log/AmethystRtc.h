// SPDX-License-Identifier: BSD-2-Clause-Patent
// RTC (PLAN-gpu-G6.md sections 7, 14): amethyst-rtc=1. Read the PMIC RTC (SID 0, peripheral 0x61) over the SPMI arbiter's OBSERVER channel and log the
// raw counter. Separately, amethyst-epoch=<UTC seconds> (stamped by boot-stamped.py; it already includes the estimated time from the stamp to this
// thread) sets the wall clock once: the kernel's own uptime counts from power-on, not from the boot, so it cannot supply that part. Neither needs the
// other. Independent of the GPU stages: its own thread, result and verdict.
// On this phone TWO entries of the arbiter's table name peripheral 0x061 (G6b log: matches=2), so the control byte is read through the first; only if
// that read ends in an SPMI error is the second tried, and the time is read through whichever answered.
// The only device store is a read command (EXT_READL, opcode 1) on one of those two observer channels, behind ag_rtc_allow: three exact values in a
// fixed order, at most six stores. No SPMI write opcode exists in this code, and the arbiter's write channels are never mapped.
// Register facts: Linux rtc-pm8xxx.c (pmk8350_regs) and spmi-pmic-arb.c (v7: PPID table at core + 0x2000 + 4n, observer at 0x20 * APID, fmt_cmd_v2).
// Host-tested by check-rtc.c.
#ifndef AMETHYST_RTC_H
#define AMETHYST_RTC_H
#include <stdint.h>
#include "AmethystSpmiRead.h"   // G8c: the one SPMI lock (buttons, Wi-Fi writes, these reads)

#define ART_CORE_PHYS 0x0c400000ull
#define ART_CORE_BYTES 0x3000u
#define ART_OBS_PHYS 0x0c440000ull          // EE0's observer channels
#define ART_OBS_BYTES 0x8000u
#define ART_PPID 0x061u                     // SID 0, peripheral 0x61 (DT pmk8550 rtc@6100)
#define ART_CMD_CONTROL 0x08000460u         // read 1 byte at 0x6146
#define ART_CMD_TIME 0x08000483u            // read 4 bytes at 0x6148
#define ART_CMD_LSB 0x08000480u             // read 1 byte at 0x6148
#define ART_ENABLE_BIT 0x80u
#define ART_STATUS_DONE 1u
#define ART_STATUS_ERRORS 14u               // failure, denied, dropped
#define ART_POLLS 1000u
#define ART_MAX_STORES 6u
#define ART_MAX_APIDS 2u

#define ART_WALL_MIN 1767225600ull          // 2026-01-01 00:00:00 UTC
#define ART_WALL_MAX 2082758400ull          // 2036-01-01 00:00:00 UTC

// 0 with *wall = the stamped time; -157 when it is outside 2026-2035.
static inline int art_wall(uint64_t epoch, uint64_t *wall) {
    *wall = 0;
    if (epoch < ART_WALL_MIN || epoch >= ART_WALL_MAX) return -157;
    *wall = epoch;
    return 0;
}

// For an unstamped image (amethyst-epoch=0000000000): wall = offset + the counter just read. The counter restarts when the PMIC loses power (seen
// 2026-11-28: 7366 after a forced reboot), so a counter below `floor`, the counter of the stamped boot the offset was learned from, is refused (-158);
// that cannot catch a restart once the counter has counted past the floor again. Both come from amethyst-rtc-offset=OOOOOOOOOO-FFFFFFFFFF
// (exactly 10 + 1 + 10 characters, so a host tool can fill the image's placeholder in place: scripts/log/rtc-learn.py, boot-stamped.py --offset).
#define ART_OFFSET_TEXT 21u
// 0 parsed; 1 not that exact shape; 2 the all-zero placeholder (nothing learned yet).
static inline int art_parse_offset(const char *s, uint64_t *offset, uint32_t *floor) {
    uint64_t o = 0, f = 0;
    for (unsigned i = 0; i < ART_OFFSET_TEXT; ++i) {
        const char c = s[i];
        if (i == 10) {if (c != '-') return 1; continue;}
        if (c < '0' || c > '9') return 1;
        if (i < 10) o = o * 10u + (uint64_t)(c - '0'); else f = f * 10u + (uint64_t)(c - '0');
    }
    if (s[ART_OFFSET_TEXT] || f > 0xffffffffull) return 1;
    *offset = o; *floor = (uint32_t)f;
    return o || f ? 0 : 2;
}
static inline int art_offset_wall(uint64_t offset, uint32_t floor, uint32_t counter, uint64_t *wall) {
    *wall = 0;
    if (counter < floor) return -158;
    if (offset >= ART_WALL_MAX) return -157;
    return art_wall(offset + counter, wall);
}

struct art_io {
    void *cookie;
    uint32_t (*core_read)(void *, unsigned offset);          // read-only mapping
    uint32_t (*obs_read)(void *, unsigned offset);
    void (*obs_write)(void *, unsigned offset, uint32_t value);
    void (*delay)(void *);                                   // 1 us
};
struct art_result {
    unsigned ran, failed, stores, refused, status, polls, retried, apid_matches;
    uint32_t version, count, apid, control, raw, lsb;
    uint32_t apids[ART_MAX_APIDS], first_status;
    unsigned channel_index, step;           // which match is in use, and the next command in its fixed order
};
enum {ART_OK, ART_MAP, ART_STATUS, ART_TIMEOUT, ART_DISABLED, ART_UNSTABLE, ART_REFUSED, ART_BUSY};

// 1: the store may be made: the next command of the fixed order, on the channel of the match in use.
static inline int ag_rtc_allow(struct art_result *r, unsigned offset, uint32_t value) {
    static const uint32_t want[5] = {ART_CMD_CONTROL, ART_CMD_TIME, ART_CMD_LSB, ART_CMD_TIME, ART_CMD_LSB};
    if (r->refused || !r->apid_matches || r->apid_matches > ART_MAX_APIDS || r->channel_index >= r->apid_matches || r->stores >= ART_MAX_STORES ||
        r->step >= 5u || offset != r->apids[r->channel_index] * 0x20u || value != want[r->step]) {++r->refused; return 0;}
    ++r->stores;
    ++r->step;
    return 1;
}
// One read command of `length` (1 or 4) bytes; 0, or the ART_ failure.
static inline unsigned art_command(const struct art_io *io, struct art_result *r, uint32_t command, uint32_t *value) {
    const unsigned channel = r->apid * 0x20u;
    // G8c (PLAN-gpu-G8.md §13.19): every H1 boot read control=01 (-155): the RTC command ran while the button thread polled the PMIC. The
    // command now runs under the shared SPMI lock, from the store to the last status poll; a lock still busy after the bounded wait is
    // ART_BUSY (-160): no command issued, no value guessed.
    if (amethyst_spmi_lock(io->cookie, io->delay)) return ART_BUSY;
    if (!ag_rtc_allow(r, channel, command)) {amethyst_spmi_unlock(); return ART_REFUSED;}
    io->obs_write(io->cookie, channel, command);
    for (unsigned i = 0; i < ART_POLLS; ++i) {
        r->status = io->obs_read(io->cookie, channel + 8u);
        r->polls = i + 1u;
        if (r->status & ART_STATUS_DONE) {
            if (r->status & ART_STATUS_ERRORS) {amethyst_spmi_unlock(); return ART_STATUS;}
            const uint32_t data = io->obs_read(io->cookie, channel + 0x18u);
            amethyst_spmi_unlock();
            *value = (command & 7u) == 3u ? data : data & 0xffu;
            return ART_OK;
        }
        io->delay(io->cookie);
    }
    amethyst_spmi_unlock();
    return ART_TIMEOUT;
}
static inline unsigned art_sequence(const struct art_io *io, struct art_result *r) {
    r->version = io->core_read(io->cookie, 0);
    r->count = io->core_read(io->cookie, 4) & 2047u;
    if (r->version < 0x70000000u || r->version >= 0x80000000u || !r->count || r->count > 1024u) return ART_MAP;
    for (uint32_t i = 0; i < r->count; ++i) {
        const uint32_t m = io->core_read(io->cookie, 0x2000u + 4u * i);
        if (m && ((m >> 8) & 4095u) == ART_PPID) {
            if (r->apid_matches < ART_MAX_APIDS) r->apids[r->apid_matches] = i;
            ++r->apid_matches;
        }
    }
    if (!r->apid_matches || r->apid_matches > ART_MAX_APIDS) return ART_MAP;
    unsigned e = ART_MAP;
    for (unsigned k = 0; k < r->apid_matches; ++k) {
        r->channel_index = k;
        r->step = 0;
        r->apid = r->apids[k];
        e = art_command(io, r, ART_CMD_CONTROL, &r->control);
        if (e != ART_STATUS || k + 1u >= r->apid_matches) break;      // only an SPMI error moves on; a timeout does not
        r->first_status = r->status;
    }
    if (e) return e;
    if (!(r->control & ART_ENABLE_BIT)) return ART_DISABLED;
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        e = art_command(io, r, ART_CMD_TIME, &r->raw);
        if (!e) e = art_command(io, r, ART_CMD_LSB, &r->lsb);
        if (e) return e;
        if (r->lsb >= (r->raw & 0xffu)) return ART_OK;      // no carry between the two reads
        if (!attempt) r->retried = 1;
    }
    return ART_UNSTABLE;
}
static inline void art_run(const struct art_io *io, struct art_result *r) {
    r->ran = 1;
    r->failed = art_sequence(io, r);
}
// 1 PASS; -150 not run; -151 guard refused; -152 map, version or APID; -153 SPMI status; -154 timeout; -155 RTC disabled; -156 unstable;
// -160 the SPMI lock stayed busy (G8c; read=-160, not the clock field's clock=-160).
static inline int art_verdict(const struct art_result *r) {
    if (!r->ran) return -150;
    if (r->refused) return -151;
    switch (r->failed) {
    case ART_OK: return r->stores == r->channel_index + (r->retried ? 5u : 3u) ? 1 : -150;
    case ART_MAP: return -152;
    case ART_STATUS: return -153;
    case ART_TIMEOUT: return -154;
    case ART_DISABLED: return -155;
    case ART_UNSTABLE: return -156;
    case ART_BUSY: return -160;
    default: return -151;
    }
}
#endif
