// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host test of AmethystDigitGuide.h (W5c A6): the band stays inside its rows, every digit's pixels lie in the HID driver's column for that digit
// (HID: column = x * 10 / 32768, digit 1..9 then 0), save + draw + restore gives back the exact pixels, and the drawing is the same every time.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystDigitGuide.h"
#define W 1220u
#define H 2712u
#define CHECK(c) do {if (!(c)) {fflush(stdout); fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); return 1;}} while (0)
static unsigned hid_digit(unsigned touch_x) {unsigned col = (unsigned)((unsigned long long)touch_x * 10 / 32768); return col >= 9 ? 0 : col + 1;}
int main(void) {
    const uint64_t row_bytes = W * 4u + 64u;   // a padded stride
    uint32_t *fb = malloc(row_bytes * H), *copy = malloc(row_bytes * H), *keep = malloc(adg_band_words(W) * 4u), *first = malloc(row_bytes * H);
    CHECK(fb && copy && keep && first);
    CHECK(adg_fits(W, H, row_bytes));
    CHECK(!adg_fits(W, ADG_Y + ADG_HEIGHT - 1u, row_bytes));
    CHECK(!adg_fits(400, H, row_bytes));
    CHECK(ADG_Y >= AG5S_Y + AG5S_HEIGHT);   // never over the status band
    for (uint64_t i = 0; i < row_bytes / 4u * H; ++i) fb[i] = (uint32_t)(i * 2654435761u);
    memcpy(copy, fb, row_bytes * H);
    adg_save(fb, row_bytes, W, keep);
    adg_draw(fb, row_bytes, W);
    const uint64_t stride = row_bytes / 4u;
    for (uint32_t y = 0; y < H; ++y)
        for (uint32_t x = 0; x < stride; ++x) {
            const int inside = y >= ADG_Y && y < ADG_Y + ADG_HEIGHT && x < W;
            if (!inside) CHECK(fb[y * stride + x] == copy[y * stride + x]);
        }
    unsigned white[10] = {0};
    for (uint32_t y = ADG_Y; y < ADG_Y + ADG_HEIGHT; ++y)
        for (uint32_t x = 0; x < W; ++x) {
            const uint32_t p = fb[y * stride + x];
            CHECK(p == 0u || p == 0xffffffffu || p == 0xff808080u);
            if (p != 0xffffffffu) continue;
            const unsigned touch_x = (unsigned)(((unsigned long long)x * 2u + 1u) * 32768u / (2u * W));   // the pixel's centre on the HID axis
            const unsigned col = x * 10u / W;
            CHECK(hid_digit(touch_x) == (col == 9 ? 0 : col + 1));
            ++white[col];
        }
    // every column has a glyph; glyph "1" has 12 set cells, others more
    for (unsigned c = 0; c < 10; ++c) CHECK(white[c] >= 9u * ADG_SCALE * ADG_SCALE);
    memcpy(first, fb, row_bytes * H);
    adg_draw(fb, row_bytes, W);
    CHECK(!memcmp(first, fb, row_bytes * H));   // the same picture every time
    adg_restore(fb, row_bytes, W, keep);
    CHECK(!memcmp(fb, copy, row_bytes * H));
    free(fb); free(copy); free(keep); free(first);
    printf("PASS check-digit-guide (band rows %u-%u, 10 columns match the HID digit columns, restore exact)\n", ADG_Y, ADG_Y + ADG_HEIGHT - 1u);
    return 0;
}
