// SPDX-License-Identifier: BSD-2-Clause-Patent
// W5c A6 (owner overnight 2026-12-23, amethyst-webkit-lc bit 4096): the digit guide. While volume up is held (HID 0005 digit keys), a black band
// with 1 2 3 4 5 6 7 8 9 0, each centred over one of the 10 columns the HID driver types digits from (column = x * 10 / width, left to right);
// on release the pixels that were under the band come back. The guide is the same every time: it never shows which digit was tapped.
// Pure drawing; the GPU probe's guide thread (AmethystGpuCxProbe.cpp) calls it. Host test: check-digit-guide.c.
#ifndef AMETHYST_DIGIT_GUIDE_H
#define AMETHYST_DIGIT_GUIDE_H
#include "AmethystGpuG5dScreen.h"
#define ADG_SCALE 8u
#define ADG_Y (AG5S_Y + AG5S_HEIGHT + 24u)            // just under the status band (portrait panel rows)
#define ADG_HEIGHT (11u * ADG_SCALE)                  // 7 glyph rows + 2 above + 2 below
#define ADG_COLUMNS 10u
static inline int adg_fits(uint32_t width, uint32_t height, uint64_t row_bytes) {
    return width >= ADG_COLUMNS * 6u * ADG_SCALE && row_bytes >= 4ull * width && height >= ADG_Y + ADG_HEIGHT;
}
static inline uint64_t adg_band_words(uint32_t width) {return (uint64_t)width * ADG_HEIGHT;}
static inline void adg_save(const volatile uint32_t *fb, uint64_t row_bytes, uint32_t width, uint32_t *keep) {
    const uint64_t stride = row_bytes / 4u;
    for (uint32_t y = 0; y < ADG_HEIGHT; ++y)
        for (uint32_t x = 0; x < width; ++x) keep[(uint64_t)y * width + x] = fb[(ADG_Y + y) * stride + x];
}
static inline void adg_restore(volatile uint32_t *fb, uint64_t row_bytes, uint32_t width, const uint32_t *keep) {
    const uint64_t stride = row_bytes / 4u;
    for (uint32_t y = 0; y < ADG_HEIGHT; ++y)
        for (uint32_t x = 0; x < width; ++x) fb[(ADG_Y + y) * stride + x] = keep[(uint64_t)y * width + x];
}
// Column c covers x in [c * width / 10, (c + 1) * width / 10): the HID driver's x * 10 / 32768 on the same left-to-right axis.
static inline void adg_draw(volatile uint32_t *fb, uint64_t row_bytes, uint32_t width) {
    static const char kDigits[ADG_COLUMNS] = {'1', '2', '3', '4', '5', '6', '7', '8', '9', '0'};
    const uint64_t stride = row_bytes / 4u;
    for (uint32_t y = 0; y < ADG_HEIGHT; ++y)
        for (uint32_t x = 0; x < width; ++x) fb[(ADG_Y + y) * stride + x] = 0u;
    for (unsigned c = 0; c < ADG_COLUMNS; ++c) {
        const uint32_t left = c * width / ADG_COLUMNS, right = (c + 1u) * width / ADG_COLUMNS;
        const uint32_t x0 = left + (right - left - 5u * ADG_SCALE) / 2u;
        if (c) for (uint32_t y = 0; y < ADG_HEIGHT; ++y) fb[(ADG_Y + y) * stride + left] = 0xff808080u;   // a grey line between columns
        const uint8_t *g = ag5s_glyph(kDigits[c]);
        for (unsigned col = 0; col < 5; ++col)
            for (unsigned row = 0; row < 7; ++row) {
                if (!(g[col] >> row & 1u)) continue;
                for (unsigned dy = 0; dy < ADG_SCALE; ++dy)
                    for (unsigned dx = 0; dx < ADG_SCALE; ++dx)
                        fb[(ADG_Y + 2u * ADG_SCALE + row * ADG_SCALE + dy) * stride + x0 + col * ADG_SCALE + dx] = 0xffffffffu;
            }
    }
}
#endif
