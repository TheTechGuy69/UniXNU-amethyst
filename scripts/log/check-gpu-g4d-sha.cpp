// Host-test shim: the kernel's NativeAdrenoSha256 behind a C symbol (check-gpu-g4d.c).
#include "NativeAdrenoSha256.h"
extern "C" void check_g4d_sha256(const uint8_t *bytes, size_t length, uint8_t digest[32]) {NativeAdrenoSha256::hash(bytes, length, digest);}
