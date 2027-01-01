// SPDX-License-Identifier: BSD-2-Clause-Patent
// Two lines of large text in a black band of the firmware framebuffer, drawn directly (independent of the kernel console, which serial=3 and the display
// driver's takeover can silence): G5d writes the access it is about to make, so a frozen or panicked screen shows the last one.
// 5x7 glyphs scaled by 8; the band is 1220 x 176 pixels at y = 320. Pure C; bounds checked; host-tested by check-gpu-g5d.c.
#ifndef AMETHYST_GPU_G5D_SCREEN_H
#define AMETHYST_GPU_G5D_SCREEN_H
#include <stdint.h>

#define AG5S_SCALE 8u
#define AG5S_COLS 25u
#define AG5S_Y 320u
#define AG5S_LINE (9u * AG5S_SCALE)                  // 7 rows and 2 of spacing
#define AG5S_HEIGHT (2u * AG5S_LINE + 4u * AG5S_SCALE)
#define AG5S_WIDTH (AG5S_COLS * 6u * AG5S_SCALE)     // 1200
// 5 columns each, bit 0 the top row.
static inline const uint8_t *ag5s_glyph(char c) {
    static const uint8_t digits[10][5] = {{0x3e,0x51,0x49,0x45,0x3e},{0x00,0x42,0x7f,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4b,0x31},
        {0x18,0x14,0x12,0x7f,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3c,0x4a,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},{0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1e}};
    static const uint8_t letters[26][5] = {{0x7e,0x11,0x11,0x11,0x7e},{0x7f,0x49,0x49,0x49,0x36},{0x3e,0x41,0x41,0x41,0x22},{0x7f,0x41,0x41,0x22,0x1c},
        {0x7f,0x49,0x49,0x49,0x41},{0x7f,0x09,0x09,0x09,0x01},{0x3e,0x41,0x49,0x49,0x7a},{0x7f,0x08,0x08,0x08,0x7f},{0x00,0x41,0x7f,0x41,0x00},{0x20,0x40,0x41,0x3f,0x01},
        {0x7f,0x08,0x14,0x22,0x41},{0x7f,0x40,0x40,0x40,0x40},{0x7f,0x02,0x0c,0x02,0x7f},{0x7f,0x04,0x08,0x10,0x7f},{0x3e,0x41,0x41,0x41,0x3e},{0x7f,0x09,0x09,0x09,0x06},
        {0x3e,0x41,0x51,0x21,0x5e},{0x7f,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7f,0x01,0x01},{0x3f,0x40,0x40,0x40,0x3f},{0x1f,0x20,0x40,0x20,0x1f},
        {0x3f,0x40,0x38,0x40,0x3f},{0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43}};
    static const uint8_t slash[5] = {0x20,0x10,0x08,0x04,0x02}, equal[5] = {0x14,0x14,0x14,0x14,0x14}, dash[5] = {0x08,0x08,0x08,0x08,0x08}, blank[5] = {0,0,0,0,0};
    if (c >= '0' && c <= '9') return digits[c - '0'];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    return c == '/' ? slash : c == '=' ? equal : c == '-' ? dash : blank;
}
// 1 if the band fits a width x height framebuffer of `bytes` bytes with `row_bytes` per row.
static inline int ag5s_fits(uint32_t width, uint32_t height, uint64_t row_bytes, uint64_t bytes) {
    return width >= AG5S_WIDTH && width <= 16384u && height >= AG5S_Y + AG5S_HEIGHT && height <= 16384u && !(row_bytes & 3u) && row_bytes >= (uint64_t)width * 4u &&
           row_bytes <= 0x40000u && bytes >= row_bytes * height;
}
static inline void ag5s_draw(volatile uint32_t *fb, uint64_t row_bytes, uint32_t width, const char *line1, const char *line2) {
    const uint64_t stride = row_bytes / 4u;
    const uint32_t x0 = (width - AG5S_WIDTH) / 2u;
    for (uint32_t y = 0; y < AG5S_HEIGHT; ++y)
        for (uint32_t x = 0; x < width; ++x) fb[(AG5S_Y + y) * stride + x] = 0u;
    for (unsigned l = 0; l < 2; ++l) {
        const char *s = l ? line2 : line1;
        for (unsigned n = 0; n < AG5S_COLS && s[n]; ++n) {
            const uint8_t *g = ag5s_glyph(s[n]);
            for (unsigned col = 0; col < 5; ++col)
                for (unsigned row = 0; row < 7; ++row) {
                    if (!(g[col] >> row & 1u)) continue;
                    for (unsigned dy = 0; dy < AG5S_SCALE; ++dy)
                        for (unsigned dx = 0; dx < AG5S_SCALE; ++dx)
                            fb[(AG5S_Y + 2u * AG5S_SCALE + l * AG5S_LINE + row * AG5S_SCALE + dy) * stride + x0 + (n * 6u + col) * AG5S_SCALE + dx] = 0xffffffffu;
                }
        }
    }
}
// g9a-nm-fix-1: the same picture without the clearing first: every pixel gets its last value once, so text drawn over the same text does not blink.
static inline int ag5s_lit(uint32_t x, uint32_t y, uint32_t x0, const char *line1, const char *line2) {
    if (y < 2u * AG5S_SCALE || x < x0) return 0;
    y -= 2u * AG5S_SCALE; x -= x0;
    const uint32_t l = y / AG5S_LINE, row = y % AG5S_LINE / AG5S_SCALE, n = x / (6u * AG5S_SCALE), col = x / AG5S_SCALE % 6u;
    if (l > 1u || row > 6u || col > 4u || n >= AG5S_COLS) return 0;
    const char *s = l ? line2 : line1;
    for (uint32_t i = 0; i <= n; ++i) if (!s[i]) return 0;
    return ag5s_glyph(s[n])[col] >> row & 1u;
}
static inline void ag5s_draw_steady(volatile uint32_t *fb, uint64_t row_bytes, uint32_t width, const char *line1, const char *line2) {
    const uint64_t stride = row_bytes / 4u;
    const uint32_t x0 = (width - AG5S_WIDTH) / 2u;
    for (uint32_t y = 0; y < AG5S_HEIGHT; ++y)
        for (uint32_t x = 0; x < width; ++x) fb[(AG5S_Y + y) * stride + x] = ag5s_lit(x, y, x0, line1, line2) ? 0xffffffffu : 0u;
}
#endif
