// Host test for AmethystTouchPreset.h (PLAN-touch-preset.md): preset only, explicit only, explicit over the preset, preset 0/2 (no effect),
// unknown names, every table entry = today's touch5+ values, the describe line, and package/AmethystHomeOnce.cpp's inline gate = the table's.
// Build: cc -Wall -Wextra -Werror -I. check-touch-preset.c && ./a.out [path to AmethystHomeOnce.cpp]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char *g_args[16];
static int fake_parse(const char *name, void *out, int size) {
    size_t n = strlen(name);
    for (int i = 0; i < 16 && g_args[i]; ++i)
        if (!strncmp(g_args[i], name, n) && g_args[i][n] == '=') {unsigned v = (unsigned)strtoul(g_args[i] + n + 1, 0, 10); if (size == 4) memcpy(out, &v, 4); return 1;}
    return 0;
}
#define AMETHYST_TOUCH_PARSE(name, out, size) fake_parse((name), (out), (int)(size))
#include "AmethystTouchPreset.h"
static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)
static void set(const char *a, const char *b, const char *c) {memset(g_args, 0, sizeof g_args); g_args[0] = a; g_args[1] = b; g_args[2] = c;}
static unsigned get(const char *name, int *found) {unsigned v = 777; *found = amethyst_touch_arg(name, &v); return v;}
int main(int argc, char **argv) {
    static const struct {const char *n; unsigned v;} want[] = {{"amethyst-touch-snapshot", 2}, {"amethyst-touch-dma-preflight", 1}, {"amethyst-touch-loopback", 1},
        {"amethyst-home-touch-gate", 3}, {"amethyst-touch-goodix", 1}, {"amethyst-touch-events", 2}};
    int f;
    CHECK(AMETHYST_TOUCH_PRESET_COUNT == 6);
    for (size_t i = 0; i < 6; ++i) {
        CHECK(!strcmp(amethyst_touch_preset_table[i].name, want[i].n) && amethyst_touch_preset_table[i].value == want[i].v);
        set(0, 0, 0); unsigned v = get(want[i].n, &f); CHECK(!f && v == 777);                         // absent: as before
        set("amethyst-touch=1", 0, 0); v = get(want[i].n, &f); CHECK(f && v == want[i].v);              // preset only
        set("amethyst-touch=0", 0, 0); v = get(want[i].n, &f); CHECK(!f);                               // preset 0: no effect
        set("amethyst-touch=2", 0, 0); v = get(want[i].n, &f); CHECK(!f);                               // other preset values: no effect
    }
    set("amethyst-touch-events=1", 0, 0); unsigned v = get("amethyst-touch-events", &f); CHECK(f && v == 1);   // explicit only
    set("amethyst-touch=1", "amethyst-touch-events=1", 0); v = get("amethyst-touch-events", &f); CHECK(f && v == 1);   // explicit wins
    set("amethyst-touch-snapshot=0", "amethyst-touch=1", 0); v = get("amethyst-touch-snapshot", &f); CHECK(f && v == 0);   // explicit 0 wins too
    set("amethyst-touch=1", 0, 0); v = get("sheng-touch-hid", &f); CHECK(!f);                           // hid stays explicit
    v = get("amethyst-touch-ids", &f); CHECK(!f); v = get("amethyst-touch", &f); CHECK(f && v == 1);    // unknown names: untouched
    char line[192];
    set("amethyst-touch=1", 0, 0); amethyst_touch_preset_describe(line, sizeof line);
    CHECK(!strcmp(line, "preset 1: snapshot 2 preflight 1 loopback 1 gate 3 goodix 1 events 2 hid explicit (explicit: none)"));
    set("amethyst-touch=1", "amethyst-touch-events=1", "amethyst-home-touch-gate=2"); amethyst_touch_preset_describe(line, sizeof line);
    CHECK(!strcmp(line, "preset 1: snapshot 2 preflight 1 loopback 1 gate 2 goodix 1 events 1 hid explicit (explicit: gate,events)"));
    set(0, 0, 0); amethyst_touch_preset_describe(line, sizeof line); CHECK(line[0] == '\0');
    char tiny[8]; set("amethyst-touch=1", 0, 0); amethyst_touch_preset_describe(tiny, sizeof tiny); CHECK(strlen(tiny) == 7);
    if (argc > 1) {   // HomeOnce carries the gate inline: its value must be the table's
        FILE *fp = fopen(argv[1], "r"); CHECK(fp != NULL);
        if (fp) {static char src[1 << 20]; size_t n = fread(src, 1, sizeof src - 1, fp); src[n] = 0; fclose(fp);
            CHECK(strstr(src, "PE_parse_boot_argn(\"amethyst-touch\", &preset, sizeof(preset)) && preset == 1) {value = 3; found = true;}") != NULL);
            CHECK(strstr(src, "bool found = PE_parse_boot_argn(\"amethyst-home-touch-gate\", &value, sizeof(value));") != NULL);}
    }
    printf("%s check-touch-preset (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails != 0;
}
