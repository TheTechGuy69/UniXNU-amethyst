// SPDX-License-Identifier: BSD-2-Clause-Patent
// gr2f-log (PLAN-min-boots.md 24): the GPU fault's own place in the log window: its last 15 blocks, which no text slot reaches. One block per step, each
// with its own checksum and this boot's id, so a stop after any step leaves the earlier ones readable, and an older boot's blocks are not taken for this
// one's. No allocation. The storage lock is only tried: a busy one leaves the block in memory, and the next call writes it. Tested by check-fault.py;
// BootLog.c does the writing, sheng/read-sheng-log.py reads it.
#ifndef AMETHYST_BOOTLOG_FAULT_H
#define AMETHYST_BOOTLOG_FAULT_H
#include <stdint.h>
#include <string.h>
enum {BlfBlocks = 15, BlfBlock = 4096, BlfRoom = BlfBlock - 64};
struct blf_header {char magic[8]; uint32_t version, step; uint64_t boot_id, ticks; uint32_t bytes, crc, zero[6];};   // 64 bytes; crc: the whole block, itself 0
struct blf_area {uint8_t block[BlfBlocks][BlfBlock] __attribute__((aligned(4096))); uint32_t waiting, written, failed;};   // a bit per step
static inline uint32_t blf_crc(const uint8_t *p, uint32_t n) {   // CRC-32 as zlib's, without a table
  uint32_t c = 0xffffffffu;
  while (n--) {c ^= *p++; for (int k = 0; k < 8; ++k) c = c >> 1 ^ (0xedb88320u & (0u - (c & 1u)));}
  return ~c;
}
// Seals one step in memory. false: no such step, or too much for one block. A step already on storage is not written again.
static inline bool blf_seal(struct blf_area *a, uint32_t step, uint64_t boot_id, uint64_t ticks, const void *data, uint32_t bytes) {
  if (step >= BlfBlocks || !data || !bytes || bytes > BlfRoom || (a->written | a->waiting) >> step & 1u) return false;
  uint8_t *b = a->block[step];
  struct blf_header *h = (struct blf_header *)(void *)b;
  memset(b, 0, BlfBlock);
  memcpy(h->magic, "AMFAULT1", 8);
  h->version = 1; h->step = step; h->boot_id = boot_id; h->ticks = ticks; h->bytes = bytes;
  memcpy(b + sizeof *h, data, bytes);
  h->crc = blf_crc(b, BlfBlock);
  a->waiting |= 1u << step;
  return true;
}
// Writes what waits, the oldest step first. try_write: 1 on storage, 0 failed, -1 the storage is busy. 0: nothing waits; -2: busy; -3: a write failed
// (that block is given up, the later ones are still tried).
static inline int blf_write(struct blf_area *a, uint64_t first, int (*try_write)(uint64_t, const void *)) {
  int rc = 0;
  for (uint32_t s = 0; s < BlfBlocks; ++s) {
    if (!(a->waiting >> s & 1u)) continue;
    const int w = try_write(first + s, a->block[s]);
    if (w < 0) return -2;
    a->waiting &= ~(1u << s);
    if (w) a->written |= 1u << s;
    else {a->failed |= 1u << s; rc = -3;}
  }
  return rc;
}
#endif
