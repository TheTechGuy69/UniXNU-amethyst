// Touch preset (PLAN-touch-preset.md; owner decisions PLAN-gpu-G7f.md section 52): amethyst-touch=1 stands for the six touch-stage
// arguments below (today's touch5+ stack), so the command line drops them. An explicit argument always wins (any single value can still be
// overridden); otherwise, with amethyst-touch=1 exactly, the table's value is used; otherwise the argument is absent, as before.
// sheng-touch-hid=1 stays explicit (section 52 decision 1). package/AmethystHomeOnce.cpp carries the amethyst-home-touch-gate entry
// inline (it is built in another tree); check-touch-preset.c verifies that its value equals the table's.
#ifndef AMETHYST_TOUCH_PRESET_H
#define AMETHYST_TOUCH_PRESET_H
#include <stddef.h>
#include <string.h>
#ifndef AMETHYST_TOUCH_PARSE
#include <pexpert/pexpert.h>
#define AMETHYST_TOUCH_PARSE PE_parse_boot_argn
#endif

struct amethyst_touch_preset_entry {const char *name; const char *label; unsigned value;};
static const struct amethyst_touch_preset_entry amethyst_touch_preset_table[] = {
    {"amethyst-touch-snapshot", "snapshot", 2},
    {"amethyst-touch-dma-preflight", "preflight", 1},
    {"amethyst-touch-loopback", "loopback", 1},
    {"amethyst-home-touch-gate", "gate", 3},
    {"amethyst-touch-goodix", "goodix", 1},
    {"amethyst-touch-events", "events", 2},
};
#define AMETHYST_TOUCH_PRESET_COUNT (sizeof amethyst_touch_preset_table / sizeof amethyst_touch_preset_table[0])

// 1 when amethyst-touch=1 is given (any other value or absence: 0).
static inline int amethyst_touch_preset_on(void) {
    unsigned preset = 0;
    return AMETHYST_TOUCH_PARSE("amethyst-touch", &preset, sizeof preset) && preset == 1;
}

// The effective value of a touch argument: explicit first, then the preset's table, else absent (returns 0, *value untouched).
static inline int amethyst_touch_arg(const char *name, unsigned *value) {
    unsigned v = 0;
    if (AMETHYST_TOUCH_PARSE(name, &v, sizeof v)) {*value = v; return 1;}
    if (!amethyst_touch_preset_on()) return 0;
    for (size_t i = 0; i < AMETHYST_TOUCH_PRESET_COUNT; ++i)
        if (!strcmp(amethyst_touch_preset_table[i].name, name)) {*value = amethyst_touch_preset_table[i].value; return 1;}
    return 0;
}

// The preset line's text: "preset 1: snapshot 2 preflight 1 ... events 2 hid explicit (explicit: <labels>|none)"; "" when the preset is off.
static inline void amethyst_touch_preset_describe(char *out, size_t cap) {
    if (!cap) return;
    out[0] = '\0';
    if (!amethyst_touch_preset_on()) return;
    size_t at = 0;
    char ex[96]; size_t ea = 0; ex[0] = '\0';
    #define AMTP_PUT(buf, pos, size, text) do { for (const char *s_ = (text); *s_ && (pos) + 1 < (size); ++s_) (buf)[(pos)++] = *s_; (buf)[(pos)] = '\0'; } while (0)
    AMTP_PUT(out, at, cap, "preset 1:");
    for (size_t i = 0; i < AMETHYST_TOUCH_PRESET_COUNT; ++i) {
        unsigned v = 0, ev = 0;
        const int explicit_ = AMETHYST_TOUCH_PARSE(amethyst_touch_preset_table[i].name, &ev, sizeof ev);
        amethyst_touch_arg(amethyst_touch_preset_table[i].name, &v);
        char num[12]; size_t n = 0; char rev[12]; size_t r = 0;
        do { rev[r++] = (char)('0' + v % 10); v /= 10; } while (v && r < sizeof rev);
        while (r) num[n++] = rev[--r];
        num[n] = '\0';
        AMTP_PUT(out, at, cap, " ");
        AMTP_PUT(out, at, cap, amethyst_touch_preset_table[i].label);
        AMTP_PUT(out, at, cap, " ");
        AMTP_PUT(out, at, cap, num);
        if (explicit_) {
            if (ea) AMTP_PUT(ex, ea, sizeof ex, ",");
            AMTP_PUT(ex, ea, sizeof ex, amethyst_touch_preset_table[i].label);
        }
    }
    AMTP_PUT(out, at, cap, " hid explicit (explicit: ");
    AMTP_PUT(out, at, cap, ea ? ex : "none");
    AMTP_PUT(out, at, cap, ")");
    #undef AMTP_PUT
}
#endif
