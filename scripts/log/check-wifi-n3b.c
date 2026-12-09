// Host test for AmethystSpmiWrite.h (N3b, PLAN-wifi.md section 26) on a model SPMI arbiter: one PMIC5 GPIO register file behind
// apid 22's observer channel (reads) and RW channel (writes). Fault injection: write never done (timeout), each error bit, a write the
// PMIC ignores (read-back mismatch) at every step, the status register changing during the hold, a revert write that fails, the wrong
// pre state, two candidates, another owner, another apid; the allow-list and the 10-write cap refuse before any store.
// Build: cc -Wall -Wextra -Werror -fsanitize=address,undefined -I. check-wifi-n3b.c && ./a.out
// build-gpu-n3b.py also compiles it against mutated copies of the header; each must fail.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "AmethystSpmiWrite.h"

static int fails;
#define CHECK(c) do { if (!(c)) {printf("FAIL line %d: %s\n", __LINE__, #c); ++fails;} } while (0)

// ---- model
static uint8_t regs[256];
static uint32_t obs_status, obs_rdata, chn_status, chn_wdata;
static unsigned stores, chn_stores, writes_applied, write_no;
static int f_timeout_at, f_error_at, f_ignore_at, f_sts_change_after_set, f_revert_fail_at, f_obs_dead, f_sts_drop_at, f_clobber;
static unsigned sleeps_ms;
static uint8_t obs_base[0x8000], chn_base[0x1000];   // identity only: the model keys on the pointer
static void reset_model(void) {
    memset(regs, 0, sizeof regs);
    regs[0x08] = 0x80; regs[0x40] = 0x00; regs[0x41] = 0x00; regs[0x42] = 0x04; regs[0x44] = 0x00; regs[0x46] = 0x80;
    obs_status = obs_rdata = chn_status = chn_wdata = 0; stores = chn_stores = writes_applied = write_no = 0; sleeps_ms = 0;
    f_timeout_at = f_error_at = f_ignore_at = f_sts_change_after_set = f_revert_fail_at = f_obs_dead = f_sts_drop_at = f_clobber = 0;
}
static uint32_t obs_read(void *c, unsigned off) {
    if (c != obs_base) return 0xdeadbeef;
    if (off == AN3B_APID * 0x20 + 8) return obs_status;
    if (off == AN3B_APID * 0x20 + 0x18) return obs_rdata;
    return 0;
}
static void obs_write(void *c, unsigned off, uint32_t v) {
    ++stores;
    if (c != obs_base || off != AN3B_APID * 0x20 || (v >> 27) != 1 || f_obs_dead) {obs_status = 0; return;}
    obs_rdata = regs[(v >> 4) & 0xff]; obs_status = 1;
}
static uint32_t chn_read(void *c, unsigned off) {return c == chn_base && off == 8 ? chn_status : 0xdeadbeef;}
static void chn_write(void *c, unsigned off, uint32_t v) {
    ++stores; ++chn_stores;
    if (c != chn_base) return;
    if (off == 0x10) {chn_wdata = v; return;}
    if (off != 0) return;
    ++write_no;
    const uint8_t reg = (v >> 4) & 0xff;
    if ((v >> 27) != 0 || (v & 7)) {chn_status = 1 | 2; return;}
    if ((int)write_no == f_timeout_at) {chn_status = 0; return;}
    if ((int)write_no == f_error_at) {chn_status = 1 | 4; return;}   // denied
    if ((int)write_no == f_revert_fail_at) {chn_status = 1 | 8; return;}
    if ((int)write_no != f_ignore_at) {regs[reg] = (uint8_t)chn_wdata; ++writes_applied;}
    if ((int)write_no == f_sts_drop_at) regs[0x08] = 0x00;          // the GPIO reports a fault after this write
    if (f_clobber && write_no == 4) regs[0x40] = 0x00;               // write 4 (0x44) silently undoes write 1 (0x40)
    chn_status = 1;
}
static void delay(void *c) {(void)c;}
static void sleep_ms(void *c, unsigned ms) {(void)c; sleeps_ms += ms; if (f_sts_change_after_set) regs[0x08] = 0x00;}
static char lastlog[8192];
static void logx(void *c, const char *fmt, ...) {
    (void)c; va_list ap; va_start(ap, fmt);
    size_t n = strlen(lastlog);
    vsnprintf(lastlog + n, sizeof lastlog - n, fmt, ap); va_end(ap);
}
static An3bIo io_new(void) {
    An3bIo io = {obs_base, obs_read, obs_write, chn_base, chn_read, chn_write, delay, sleep_ms, logx, 0, 0, 0, 0, 0, 0};
    lastlog[0] = 0;
    return io;
}
static int pre_state(void) {return regs[0x08] == 0x80 && regs[0x40] == 0 && regs[0x41] == 0 && regs[0x42] == 4 && regs[0x44] == 0 && regs[0x46] == 0x80;}

int main(void) {
    int left = -1, v;
    An3bIo io;

    // 1. happy path: 5 writes, set state, 10 s hold, 5 reverts, pre state, 10 write commands, no refusal
    reset_model(); io = io_new();
    v = an3b_run(&io, 1, 22, 0, &left);
    CHECK(v == AN3B_OK); CHECK(left == 0); CHECK(pre_state()); CHECK(io.writes == 10); CHECK(io.refused == 0); CHECK(io.reverts == 5);
    CHECK(writes_applied == 10); CHECK(sleeps_ms == AN3B_HOLD_MS);
    CHECK(strstr(lastlog, "n3b set 80 01 00 05 02 80 = expected") != NULL);
    CHECK(strstr(lastlog, "n3b reverted 80 00 00 04 00 80 = pre state") != NULL);
    CHECK(strstr(lastlog, "n3b write 1 reg=40 value=01") && strstr(lastlog, "n3b write 5 reg=46 value=80"));
    CHECK(strstr(lastlog, "n3b revert 1 reg=46 value=80") && strstr(lastlog, "n3b revert 5 reg=40 value=00"));
    CHECK(io.reads == 6 + 5 * 2 + 6 + 2 + 5 * 2 + 6);

    // 2. pre-state gates: no store on the channel
    reset_model(); regs[0x42] = 0x05; io = io_new();
    v = an3b_run(&io, 1, 22, 0, &left); CHECK(v == AN3B_PRE); CHECK(chn_stores == 0); CHECK(io.writes == 0);
    reset_model(); io = io_new(); v = an3b_run(&io, 2, 22, 0, &left); CHECK(v == AN3B_PRE); CHECK(stores == 0);
    reset_model(); io = io_new(); v = an3b_run(&io, 1, 22, 4, &left); CHECK(v == AN3B_PRE); CHECK(stores == 0);
    reset_model(); io = io_new(); v = an3b_run(&io, 1, 56, 0, &left); CHECK(v == AN3B_PRE); CHECK(stores == 0);
    reset_model(); f_obs_dead = 1; io = io_new(); v = an3b_run(&io, 1, 22, 0, &left); CHECK(v == AN3B_PRE); CHECK(chn_stores == 0);

    // 3. a failure at each forward step k: stops, reverts exactly writes 1..k (newest first), ends in the pre state
    for (int k = 1; k <= 5; ++k) {
        for (int kind = 0; kind < 3; ++kind) {
            if (kind == 2 && (k == 2 || k == 5)) continue;   // an ignored no-op write (0x41=00, 0x46=80) reads back right: not detectable
            reset_model(); io = io_new();
            if (kind == 0) f_timeout_at = k; else if (kind == 1) f_error_at = k; else f_ignore_at = k;
            v = an3b_run(&io, 1, 22, 0, &left);
            CHECK(v == (kind == 0 ? AN3B_TIMEOUT : kind == 1 ? AN3B_STATUS : AN3B_READBACK));
            CHECK(io.writes == (unsigned)(2 * k)); CHECK(io.reverts == (unsigned)k); CHECK(left == 0); CHECK(pre_state());
            CHECK(sleeps_ms == 0);   // no hold after a failure
            if (k < 5) {char want[64]; snprintf(want, sizeof want, "n3b write %d ", k + 1); CHECK(strstr(lastlog, want) == NULL);}
        }
    }
    // the failing step's own log line names the failure
    reset_model(); f_error_at = 3; io = io_new(); an3b_run(&io, 1, 22, 0, &left); CHECK(strstr(lastlog, "n3b write 3 reg=42 value=05 cmd_status=00000005") != NULL);
    CHECK(strstr(lastlog, "STATUS-ERROR") != NULL);

    // 3b. status register 0x08 drops after write 3: stop at write 3 (MISMATCH), revert 3..1
    reset_model(); f_sts_drop_at = 3; io = io_new();
    v = an3b_run(&io, 1, 22, 0, &left);
    CHECK(v == AN3B_READBACK); CHECK(io.writes == 6); CHECK(strstr(lastlog, "n3b write 3 reg=42 value=05 cmd_status=00000001 readback=05 sts=00 MISMATCH") != NULL);
    CHECK(strstr(lastlog, "n3b write 4 ") == NULL); CHECK(sleeps_ms == 0);
    // 3c. a later write undoes an earlier one: every read-back is right, only the set-state read catches it; all five reverted
    reset_model(); f_clobber = 1; io = io_new();
    v = an3b_run(&io, 1, 22, 0, &left);
    CHECK(v == AN3B_READBACK); CHECK(strstr(lastlog, "n3b set 80 00 00 05 02 80 MISMATCH") != NULL); CHECK(io.reverts == 5); CHECK(sleeps_ms == 0);
    CHECK(pre_state()); CHECK(left == 0);

    // 4. status changes during the hold: verdict -314, still reverted
    reset_model(); f_sts_change_after_set = 1; io = io_new();
    v = an3b_run(&io, 1, 22, 0, &left);
    CHECK(v == AN3B_HOLD); CHECK(io.reverts == 5); CHECK(strstr(lastlog, "CHANGED") != NULL);

    // 5. a revert that fails: every other revert still tried, verdict -315, left set reported
    reset_model(); f_revert_fail_at = 7; io = io_new();   // write 7 = revert 2 (0x44=00)
    v = an3b_run(&io, 1, 22, 0, &left);
    CHECK(v == AN3B_REVERT); CHECK(left == 1); CHECK(io.writes == 10); CHECK(io.reverts == 5);
    CHECK(strstr(lastlog, "NOT the pre state") != NULL); CHECK(regs[0x40] == 0 && regs[0x42] == 4 && regs[0x44] == 2);

    // 6. allow-list: nothing outside it reaches the channel; the 10-write cap
    reset_model(); io = io_new();
    uint32_t st = 0;
    CHECK(an3b_write8(&io, 0x588, 56, 0x44, 0x80, &st) == AN3B_REFUSED);   // S1J: never
    CHECK(an3b_write8(&io, 0x0bc, 23, 0x40, 0x01, &st) == AN3B_REFUSED);
    CHECK(an3b_write8(&io, 0x0bc, 22, 0x45, 0x00, &st) == AN3B_REFUSED);
    CHECK(an3b_write8(&io, 0x0bc, 22, 0x40, 0x02, &st) == AN3B_REFUSED);
    CHECK(an3b_write8(&io, 0x0bc, 22, 0x08, 0x80, &st) == AN3B_REFUSED);
    CHECK(chn_stores == 0); CHECK(io.refused == 5); CHECK(io.writes == 0);
    for (int i = 0; i < 10; ++i) CHECK(an3b_write8(&io, 0x0bc, 22, 0x41, 0x00, &st) == 0);
    CHECK(an3b_write8(&io, 0x0bc, 22, 0x41, 0x00, &st) == AN3B_REFUSED);
    CHECK(chn_stores == 20); CHECK(io.writes == 10);
    CHECK(AN3B_ALLOW_COUNT <= AN3B_MAX_WRITES);
    for (unsigned i = 0; i < AN3B_ALLOW_COUNT; ++i) CHECK(an3b_allow[i].ppid == 0x0bc && an3b_allow[i].apid == 22);
    CHECK(AN3B_CHANNEL_PA == 0xc516000ull);

    // 7. the command word is EXT_WRITEL, one byte
    reset_model(); io = io_new();
    CHECK(an3b_write8(&io, 0x0bc, 22, 0x44, 0x02, &st) == 0); CHECK(regs[0x44] == 2);

    // 8. W1 keep mode (an3b_set_keep, owner W1-1): 5 forward writes, no hold, no revert, the set state left; revert tuples refused; cap 5
    reset_model(); io = io_new();
    v = an3b_set_keep(&io, 1, 22, 0);
    CHECK(v == 0); CHECK(io.keep == 1); CHECK(io.writes == 5); CHECK(io.reverts == 0); CHECK(sleeps_ms == 0); CHECK(writes_applied == 5);
    CHECK(regs[0x40] == 1 && regs[0x41] == 0 && regs[0x42] == 5 && regs[0x44] == 2 && regs[0x46] == 0x80);
    CHECK(strstr(lastlog, "w1 sleepclk set 80 01 00 05 02 80 = expected (kept for the boot)") != NULL);
    CHECK(strstr(lastlog, "w1 sleepclk write 1 reg=40 value=01") && strstr(lastlog, "w1 sleepclk write 5 reg=46 value=80"));
    CHECK(strstr(lastlog, "revert") == NULL);
    CHECK(an3b_write8(&io, 0x0bc, 22, 0x44, 0x00, &st) == AN3B_REFUSED);   // a revert tuple: refused in keep mode
    CHECK(an3b_write8(&io, 0x0bc, 22, 0x40, 0x00, &st) == AN3B_REFUSED);
    CHECK(an3b_write8(&io, 0x0bc, 22, 0x41, 0x00, &st) == AN3B_REFUSED);   // forward, but past the cap of 5
    CHECK(io.writes == 5);
    reset_model(); io = io_new(); io.keep = 1;
    CHECK(an3b_write8(&io, 0x0bc, 22, 0x42, 0x04, &st) == AN3B_REFUSED); CHECK(chn_stores == 0);
    // keep-mode gates: wrong apid / owner / candidates / pre state: no store
    reset_model(); io = io_new(); CHECK(an3b_set_keep(&io, 2, 22, 0) == AN3B_PRE); CHECK(stores == 0);
    reset_model(); io = io_new(); CHECK(an3b_set_keep(&io, 1, 22, 4) == AN3B_PRE); CHECK(stores == 0);
    reset_model(); io = io_new(); CHECK(an3b_set_keep(&io, 1, 56, 0) == AN3B_PRE); CHECK(stores == 0);
    reset_model(); regs[0x40] = 1; io = io_new(); CHECK(an3b_set_keep(&io, 1, 22, 0) == AN3B_PRE); CHECK(chn_stores == 0);
    // a keep-mode step failure stops there: no later write, no revert
    reset_model(); f_timeout_at = 3; io = io_new(); v = an3b_set_keep(&io, 1, 22, 0);
    CHECK(v == AN3B_TIMEOUT); CHECK(io.writes == 3); CHECK(io.reverts == 0); CHECK(strstr(lastlog, "w1 sleepclk write 4 ") == NULL);
    reset_model(); f_clobber = 1; io = io_new(); v = an3b_set_keep(&io, 1, 22, 0); CHECK(v == AN3B_READBACK); CHECK(strstr(lastlog, "MISMATCH") != NULL);

    if (fails) {printf("check-wifi-n3b: %d failures\n", fails); return 1;}
    printf("PASS check-wifi-n3b: happy path (10 writes, hold, reverts), 5 pre gates, 13 step failures reverted, status drop, clobber caught by the set read, hold change, revert failure, allow-list + cap; W1 keep mode (5 writes kept, revert tuples refused, cap 5, 4 gates, stop without revert)\n");
    return 0;
}
