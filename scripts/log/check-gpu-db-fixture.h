// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host tests only (check-gpu-chain.cpp, check-gpu-g4e.c).
#include <stdint.h>
#include <string.h>
// The AOP command DB, in the format of upstream's ShengGmuGen8HostTests.c fixture, with 16-entry rails, so that the parser and the startup builder
// give the facts V39 / the G4a log recorded (checked through the probe's own V39 mask: 1fff).
static void db_put16(uint8_t *db, unsigned at, uint32_t v) {db[at] = (uint8_t)v; db[at + 1] = (uint8_t)(v >> 8);}
static void db_put32(uint8_t *db, unsigned at, uint32_t v) {db_put16(db, at, v & 0xffff); db_put16(db, at + 2, v >> 16);}
static void seed_command_db(uint8_t *db) {
    memset(db, 0, 0x20000);
    db_put32(db, 0, 1); db_put32(db, 4, 0x0c0330db);
    db_put16(db, 8, 3); db_put16(db, 10, 0); db_put16(db, 12, 0x100); db_put16(db, 14, 3);        // ARC: entries at 144, aux at 400
    db_put16(db, 24, 5); db_put16(db, 26, 72); db_put16(db, 28, 0x200); db_put16(db, 30, 4);      // BCM: entries at 216, aux at 656
    static const char *const names[7] = {"gfx.lvl", "mx.lvl", "cx.lvl", "SH0", "MC0", "ACV", "CN0"};
    static const uint32_t addresses[7] = {0x30000, 0x30010, 0x30020, 0x50004, 0x50000, 0x50068, 0x50030};   // SH0, MC0, ACV, CN0 as in the G4e log
    static const uint16_t rails[3][16] = {{0, 56, 64, 128, 192, 224, 256, 320, 384, 416, 432},
                                          {0, 48, 56, 64, 128, 192, 224, 256, 288, 320, 352, 384, 400, 416, 432},
                                          {0, 48, 64, 128, 192}};
    for (unsigned i = 0; i < 7; ++i) {
        const unsigned entry = i < 3 ? 144 + 24 * i : 216 + 24 * (i - 3);
        memcpy(db + entry, names[i], strlen(names[i])); db_put32(db, entry + 16, addresses[i]);
        if (i < 3) {db_put16(db, entry + 20, 32); db_put16(db, entry + 22, 32 * i); for (unsigned j = 0; j < 16; ++j) db_put16(db, 400 + 32 * i + 2 * j, rails[i][j]);}
        else if (i < 6) {db_put16(db, entry + 20, 8); db_put16(db, entry + 22, 8 * (i - 3));
                         // unit and width that reproduce every row of the G4e bandwidth table; distinct VCDs (wait mask 7)
                         db_put32(db, 656 + 8 * (i - 3), i == 3 ? 2100000u : i == 4 ? 800000u : 1u); db_put16(db, 656 + 8 * (i - 3) + 4, i == 3 ? 16u : i == 4 ? 4u : 1u);
                         db[656 + 8 * (i - 3) + 6] = (uint8_t)(i - 3);}
        else {db_put16(db, entry + 20, 0); db_put16(db, entry + 22, 24);}
    }
}
