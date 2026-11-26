// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test for G5c (AmethystGpuG5c.h): the real pinned firmware, the copy (without its first dword), the clean-and-invalidate, the read-back.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG5c.h"
#include "ShengSqeFirmware.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
extern void check_g4d_sha256(const uint8_t *bytes, size_t length, uint8_t digest[32]);
static unsigned cleans, fail_clean; static size_t clean_bytes; static void *clean_at; static int flip = -1;
static void sha(void *c, const uint8_t *b, size_t n, uint8_t d[32]) {(void)c; check_g4d_sha256(b, n, d);}
static int clean(void *c, void *m, size_t n) {(void)c; ++cleans; clean_at = m; clean_bytes = n; if (flip >= 0) ((uint8_t *)m)[flip] ^= 1; return fail_clean;}
static const struct ag5d_io kIo = {0, sha, clean};
static uint8_t buffer[0x20000] __attribute__((aligned(4096)));
static uint8_t fw[sizeof sheng_sqe_firmware];
static struct ag5d_result run(const uint8_t *image, size_t bytes, size_t capacity) {
    struct ag5d_result r; memset(&r, 0, sizeof r); memset(buffer, 0, sizeof buffer); cleans = 0;
    ag5d_load(&kIo, buffer, capacity, image, bytes, &r);
    return r;
}
static int untouched(void) {for (size_t i = 0; i < sizeof buffer; ++i) if (buffer[i]) return 0; return 1;}
int main(void) {
    CHECK(sizeof sheng_sqe_firmware == AG5D_FILE_BYTES && AG5D_BYTES == 85840u);
    uint8_t d[32]; check_g4d_sha256(sheng_sqe_firmware, sizeof sheng_sqe_firmware, d); CHECK(!memcmp(d, ag5d_sha256, 32));
    char hex[65]; for (unsigned i = 0; i < 32; ++i) sprintf(hex + 2 * i, "%02x", ag5d_sha256[i]); CHECK(!strcmp(hex, ag5d_sha256_hex));
    memcpy(fw, sheng_sqe_firmware, sizeof fw);
    struct ag5d_result r = run(sheng_sqe_firmware, sizeof sheng_sqe_firmware, sizeof buffer);
    CHECK(r.ran && r.hash_ok && r.copied == 85840 && !r.differ && !r.tail_nonzero && !r.clean_failed && ag5d_verdict(&r) == 1);
    CHECK(!memcmp(buffer, fw + 4, 85840) && cleans == 1 && clean_at == buffer && clean_bytes == 0x20000);
    // a wrong image: nothing is written
    fw[5000] ^= 1; r = run(fw, sizeof fw, sizeof buffer); CHECK(!r.hash_ok && !r.copied && untouched() && !cleans && ag5d_verdict(&r) == -76); fw[5000] ^= 1;
    r = run(sheng_sqe_firmware, sizeof fw - 4, sizeof buffer); CHECK(r.too_small && untouched() && ag5d_verdict(&r) == -79);
    r = run(sheng_sqe_firmware, sizeof fw, 85839); CHECK(r.too_small && untouched() && ag5d_verdict(&r) == -79);
    // a byte that is different in memory, in the image and after it
    for (int at = 0; at < 85840; at += 8576) {flip = at; r = run(sheng_sqe_firmware, sizeof fw, sizeof buffer); CHECK(r.differ == 1 && ag5d_verdict(&r) == -78);}
    flip = 85840; r = run(sheng_sqe_firmware, sizeof fw, sizeof buffer); CHECK(!r.differ && r.tail_nonzero == 1 && ag5d_verdict(&r) == -78);
    flip = -1; fail_clean = 1; r = run(sheng_sqe_firmware, sizeof fw, sizeof buffer); CHECK(r.clean_failed && ag5d_verdict(&r) == -77);
    memset(&r, 0, sizeof r); CHECK(ag5d_verdict(&r) == -75);
    printf("PASS check-gpu-g5c: sha256 046f5aea..., 85840 bytes from offset 4, cleaned and invalidated before the read-back; wrong image writes nothing; verdicts\n");
    return 0;
}
