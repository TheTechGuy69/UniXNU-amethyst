// SPDX-License-Identifier: BSD-2-Clause-Patent
// GPU stage G5c (PLAN-gpu-G5.md section 5): mode 16, sheng-gpu-power=16. The SQE (command processor) microcode into the GPU context's SQE buffer and
// back. RAM ONLY: no device register is written by this stage. Runs after G5b's context, still inside G4f's held window; then release and power-down.
// gen80300_sqe.fw (sha256 046f5aea...): bytes 4.. are copied (adreno_fw_create_bo skips the first dword).
// The buffer is the kit's ordinary cacheable kernel allocation, mapped read-only to the GPU. The copy goes through that same CPU mapping (no second,
// write-combined alias as upstream made), then the lines are cleaned AND invalidated to the point of coherency, so the read-back comes from memory.
// Host-tested by check-gpu-g5c.c and, through the real probe, check-gpu-chain.cpp.
#ifndef AMETHYST_GPU_G5C_H
#define AMETHYST_GPU_G5C_H
#include <stddef.h>
#include <stdint.h>

#define AG5D_FILE_BYTES 85844u
#define AG5D_SKIP 4u
#define AG5D_BYTES (AG5D_FILE_BYTES - AG5D_SKIP)   // 85,840
static const uint8_t ag5d_sha256[32] = {0x04, 0x6f, 0x5a, 0xea, 0x37, 0xfd, 0x8e, 0xc0, 0x9a, 0xf2, 0x47, 0xed, 0xb0, 0x7b, 0x92, 0x66,
                                        0xbf, 0xec, 0xdb, 0xf6, 0x22, 0x0e, 0xd5, 0xb2, 0xb5, 0x6e, 0xd9, 0x88, 0xfc, 0x6f, 0x5d, 0x5f};
static const char ag5d_sha256_hex[] = "046f5aea37fd8ec09af247edb07b9266bfecdbf6220ed5b2b56ed988fc6f5d5f";

struct ag5d_result {
    unsigned ran, hash_ok, copied, differ, tail_nonzero, clean_failed, too_small;
    uint32_t file_word0, word[3];
    const void *cpu;          // the buffer's CPU mapping, for the log and the tests
};
struct ag5d_io {
    void *cookie;
    void (*sha256)(void *, const uint8_t *bytes, size_t length, uint8_t digest[32]);
    int (*clean_invalidate)(void *, void *mapping, size_t bytes);   // 0 on success
};
// buffer: the CPU mapping (page aligned) of `capacity` bytes, zeroed by its allocator. Nothing is written unless the firmware hash matches.
static inline void ag5d_load(const struct ag5d_io *io, volatile uint8_t *buffer, size_t capacity, const uint8_t *fw, size_t fw_bytes, struct ag5d_result *r) {
    r->ran = 1;
    r->cpu = (const void *)buffer;
    if (!buffer || fw_bytes != AG5D_FILE_BYTES || capacity < AG5D_BYTES) {r->too_small = 1; return;}
    uint8_t digest[32];
    io->sha256(io->cookie, fw, fw_bytes, digest);
    for (unsigned i = 0; i < 32; ++i) if (digest[i] != ag5d_sha256[i]) return;
    r->hash_ok = 1;
    r->file_word0 = (uint32_t)fw[0] | (uint32_t)fw[1] << 8 | (uint32_t)fw[2] << 16 | (uint32_t)fw[3] << 24;
    for (size_t i = 0; i < AG5D_BYTES; ++i) buffer[i] = fw[AG5D_SKIP + i];
    r->copied = AG5D_BYTES;
    if (io->clean_invalidate(io->cookie, (void *)buffer, (capacity + 4095u) & ~(size_t)4095u)) {r->clean_failed = 1; return;}
    for (size_t i = 0; i < AG5D_BYTES; ++i) r->differ += buffer[i] != fw[AG5D_SKIP + i];
    for (size_t i = AG5D_BYTES; i < capacity; ++i) r->tail_nonzero += buffer[i] != 0;
    const volatile uint32_t *w = (const volatile uint32_t *)buffer;
    r->word[0] = w[0]; r->word[1] = w[1]; r->word[2] = w[2];
}
// ---- verdict, after the earlier stages' verdicts were 1 ----
// 1 PASS; -75 not run; -76 firmware hash or size; -77 cache maintenance failed; -78 read-back differs (or the rest of the buffer is not 0); -79 buffer unusable.
static inline int ag5d_verdict(const struct ag5d_result *r) {
    if (!r->ran) return -75;
    if (r->too_small) return -79;
    if (!r->hash_ok) return -76;
    if (r->clean_failed) return -77;
    if (r->copied != AG5D_BYTES || r->differ || r->tail_nonzero) return -78;
    return 1;
}
#endif
