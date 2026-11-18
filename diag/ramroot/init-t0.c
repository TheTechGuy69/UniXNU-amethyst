// diag9 = T0: read-only UFS readiness report stub. Derived from init-vroot.c (same entry, syscalls, banner code).
// Reads the kernel's hw.ufs_t0 (amethyst-ufs-t0-sysctl.patch) filled by ShengUfs under native-ufs-probe=20 (RootReadiness.h:
// READ CAPACITY, GPT primary+backup, first 8 blocks of userdata). Draws a large banner and the numbers every 5 s for 120 s, then reboot(0).
// The stub itself reads no device and writes nothing.
// Original header of init-report.c follows.
// Static, freestanding arm64 Darwin init stub v3 (diag5, "hardware report"). No dyld, no libc: raw BSD syscalls through svc #0x80.
// Order: A (asm, no stack) / B (stack) / C (bss) ladder, early hw.activecpu, hardware report, then (diag7) an SMP block every 5 s for 120 s:
// hw cpu counts, perflevel0/1 active/max, and per-CPU ArmCpu bring-up rows read from the kernel's hw.armcpu_smp sysctl, then reboot(0).
// The diag5 tick loop is kept behind TICKS (0 here); the diag5/6 memory test was removed (see git history).
typedef unsigned long u64;
typedef long i64;
typedef unsigned int u32;
typedef int i32;
typedef unsigned char u8;

#define SYS_exit 1
#define SYS_write 4
#define SYS_open 5
#define SYS_reboot 55
#define SYS_munmap 73
#define SYS_select 93
#define SYS_mmap 197
#define SYS_sysctlbyname 274

// Knobs.
#define TICKS 0
#define HOLD_BEFORE_REBOOT 10
#define SMP_PERIOD 5
#define SMP_DURATION 120

static i64 sc(i64 n, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f, int *err)
{
  register i64 x0 __asm__("x0") = a;
  register i64 x1 __asm__("x1") = b;
  register i64 x2 __asm__("x2") = c;
  register i64 x3 __asm__("x3") = d;
  register i64 x4 __asm__("x4") = e;
  register i64 x5 __asm__("x5") = f;
  register i64 x16 __asm__("x16") = n;
  int cf;
  __asm__ volatile("svc #0x80\n\tcset %w[cf], cs"
                   : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), [cf] "=&r"(cf)
                   : "r"(x16)
                   : "memory", "cc");
  if (err) *err = cf;
  return x0;
}

// The compiler may emit these even with -ffreestanding.
void *memset(void *d, int c, u64 n) { u8 *p = d; while (n--) *p++ = (u8)c; return d; }
void *memcpy(void *d, const void *s, u64 n) { u8 *p = d; const u8 *q = s; while (n--) *p++ = *q++; return d; }

static int gfd = -1;
static char gLog[6144];
static u64 gLogLen;
static int gLogging = 1;

static u64 slen(const char *s) { u64 n = 0; while (s[n]) n++; return n; }

static void rawout(const char *s) { sc(SYS_write, gfd, (i64)s, (i64)slen(s), 0, 0, 0, 0); }

static void out(const char *s)
{
  u64 n = slen(s);
  if (gLogging) {
    for (u64 i = 0; i < n && gLogLen < sizeof gLog - 1; i++) gLog[gLogLen++] = s[i];
  }
  sc(SYS_write, gfd, (i64)s, (i64)n, 0, 0, 0, 0);
}

static char *putdec(char *p, u64 v)
{
  char t[24]; int n = 0;
  do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
  while (n) *p++ = t[--n];
  return p;
}
static char *puthex(char *p, u64 v)
{
  *p++ = '0'; *p++ = 'x';
  int started = 0;
  for (int s = 60; s >= 0; s -= 4) {
    int d = (int)((v >> s) & 15);
    if (d || started || s == 0) { *p++ = (char)(d < 10 ? '0' + d : 'a' + d - 10); started = 1; }
  }
  return p;
}
static char *puts_(char *p, const char *s) { while (*s) *p++ = *s++; return p; }

static void sleep_s(i64 s)
{
  i64 tv[2] = {s, 0};
  sc(SYS_select, 0, 0, 0, 0, (i64)tv, 0, 0);
}

// sysctlbyname helpers. Return 0 on success, else the errno.
static int ctl_str(const char *name, char *buf, u64 cap)
{
  u64 len = cap - 1; int e;
  i64 r = sc(SYS_sysctlbyname, (i64)name, (i64)slen(name), (i64)buf, (i64)&len, 0, 0, &e);
  if (e) return (int)r;
  buf[len < cap ? len : cap - 1] = 0;
  return 0;
}
static int ctl_num(const char *name, u64 *val)
{
  u64 buf = 0, len = 8; int e;
  i64 r = sc(SYS_sysctlbyname, (i64)name, (i64)slen(name), (i64)&buf, (i64)&len, 0, 0, &e);
  if (e) return (int)r;
  *val = (len == 4) ? (u64)(u32)buf : buf;
  return 0;
}


static void line_str(const char *label, const char *name)
{
  char v[320], l[420]; char *p = l;
  p = puts_(p, label); *p++ = '=';
  int e = ctl_str(name, v, sizeof v);
  if (e) { p = puts_(p, "n/a (errno "); p = putdec(p, (u64)e); *p++ = ')'; }
  else p = puts_(p, v);
  *p++ = '\n'; *p = 0; out(l);
}
static void line_num(const char *label, const char *name, int hex)
{
  char l[160]; char *p = l; u64 v = 0;
  p = puts_(p, label); *p++ = '=';
  int e = ctl_num(name, &v);
  if (e) { p = puts_(p, "n/a (errno "); p = putdec(p, (u64)e); *p++ = ')'; }
  else p = hex ? puthex(p, v) : putdec(p, v);
  *p++ = '\n'; *p = 0; out(l);
}

// Mirror of struct UfsT0Report (drivers/ShengUfs/RootReadiness.h), 256 bytes in hw.ufs_t0.
struct ufs_t0 {
  u32 version, stage, flags, readErrors, sectorSize, partCount, entryCount, lastScsi, lastSense, udRead, udNonZero;
  u32 crc[4];
  u32 head[4];
  u64 capLast, firstUsable, lastUsable, backupHdr, udFirst, udLast, lastUsed, freeAfterUd, freeAfterLast;
  char why[64];
};

// 5x5 block letters for the words VERIFIED, FAILED, NOT RUN, NO PROBE.
static const char *glyph(char c, int row)
{
  static const char *const G[][5] = {
    /* V */ {"#   #", "#   #", "#   #", " # # ", "  #  "},
    /* E */ {"#####", "#    ", "#### ", "#    ", "#####"},
    /* R */ {"#### ", "#   #", "#### ", "#  # ", "#   #"},
    /* I */ {"#####", "  #  ", "  #  ", "  #  ", "#####"},
    /* F */ {"#####", "#    ", "#### ", "#    ", "#    "},
    /* D */ {"#### ", "#   #", "#   #", "#   #", "#### "},
    /* A */ {" ### ", "#   #", "#####", "#   #", "#   #"},
    /* L */ {"#    ", "#    ", "#    ", "#    ", "#####"},
    /* N */ {"#   #", "##  #", "# # #", "#  ##", "#   #"},
    /* O */ {" ### ", "#   #", "#   #", "#   #", " ### "},
    /* T */ {"#####", "  #  ", "  #  ", "  #  ", "  #  "},
    /* U */ {"#   #", "#   #", "#   #", "#   #", " ### "},
    /* P */ {"#### ", "#   #", "#### ", "#    ", "#    "},
    /* B */ {"#### ", "#   #", "#### ", "#   #", "#### "},
    /* K */ {"#   #", "#  # ", "###  ", "#  # ", "#   #"},
    /* sp */ {"     ", "     ", "     ", "     ", "     "},
  };
  static const char L[] = "VERIFDALNOTUPBK ";
  for (int i = 0; L[i]; i++) if (L[i] == c) return G[i][row];
  return G[15][row];
}

static void banner(const char *word)
{
  char l[160];
  for (int row = 0; row < 5; row++) {
    char *p = l;
    for (const char *w = word; *w; w++) { p = puts_(p, glyph(*w, row)); *p++ = ' '; *p++ = ' '; }
    *p++ = '\n'; *p = 0; out(l);
  }
}

static char *putgib(char *p, u64 bytes)
{
  p = putdec(p, bytes >> 30); *p++ = '.'; *p++ = (char)('0' + (((bytes & 0x3fffffffULL) * 10) >> 30)); return puts_(p, " GiB");
}
static char *line(char *p, const char *s, u64 v) { p = puts_(p, s); return putdec(p, v); }

static void report(int t)
{
  char l[300]; char *p = l;
  struct ufs_t0 r;
  u32 w[64];
  u64 len = sizeof w; int e;
  i64 rc = sc(SYS_sysctlbyname, (i64)"hw.ufs_t0", 9, (i64)w, (i64)&len, 0, 0, &e);
  p = puts_(p, "\n==== UNIXNU-T0 t="); p = putdec(p, (u64)t); p = puts_(p, "s ====\n"); *p = 0; out(l);
  if (e || len != sizeof w) {
    banner("NO PROBE");
    p = l; p = puts_(p, "hw.ufs_t0 unavailable: errno "); p = putdec(p, e ? (u64)rc : 0); p = puts_(p, " len "); p = putdec(p, len); *p++ = '\n'; *p = 0; out(l);
    return;
  }
  for (u64 i = 0; i < sizeof r; i++) ((u8 *)&r)[i] = ((u8 *)w)[i];
  if (r.version != 1 || r.stage == 0) {
    banner("NOT RUN");
    out("T0 did not run (needs boot-arg native-ufs-probe=20 and the T0 kernel)\n");
    return;
  }
  int ok = r.stage == 3 && r.flags == 63 && r.readErrors == 0;
  banner(r.stage < 3 ? "NOT RUN" : ok ? "READ OK" : "READ FAIL");
  p = l; p = puts_(p, "stage "); p = putdec(p, r.stage); p = puts_(p, r.stage == 3 ? " (finished)" : r.stage == 2 ? " (UFS up, test unfinished)" : " (UFS bring-up not finished)"); *p++ = '\n'; *p = 0; out(l);
  p = l; p = line(p, "DISK: ", r.capLast + 1); p = line(p, " sectors x ", r.sectorSize); p = puts_(p, " B = "); p = putgib(p, (r.capLast + 1) * r.sectorSize); *p++ = '\n'; *p = 0; out(l);
  p = l; p = puts_(p, "GPT: primary "); p = puts_(p, r.flags & 2 ? "OK" : "BAD"); p = puts_(p, "  backup "); p = puts_(p, r.flags & 4 ? "OK" : "BAD");
  p = puts_(p, "  copies "); p = puts_(p, r.flags & 8 ? "identical" : "DIFFER"); *p++ = '\n'; *p = 0; out(l);
  p = l; p = line(p, "PARTITIONS: ", r.partCount); p = line(p, " used of ", r.entryCount); p = line(p, " slots; usable LBA ", r.firstUsable); p = line(p, "..", r.lastUsable); *p++ = '\n'; *p = 0; out(l);
  p = l; p = puts_(p, "USERDATA: "); p = r.flags & 16 ? line(p, "start LBA ", r.udFirst) : puts_(p, "NOT FOUND"); 
  if (r.flags & 16) { p = line(p, " end LBA ", r.udLast); p = line(p, " size ", r.udLast - r.udFirst + 1); p = puts_(p, " sectors = "); p = putgib(p, (r.udLast - r.udFirst + 1) * r.sectorSize); }
  *p++ = '\n'; *p = 0; out(l);
  p = l; p = line(p, "LAST USED LBA: ", r.lastUsed); p = line(p, "  FREE AFTER USERDATA: ", r.freeAfterUd); p = puts_(p, " sectors");
  p = line(p, "  FREE AFTER LAST USED (to usable end): ", r.freeAfterLast); p = puts_(p, " sectors"); *p++ = '\n'; *p = 0; out(l);
  p = l; p = line(p, "USERDATA READ: ", r.udRead); p = line(p, " of 8 blocks ok, non-zero blocks ", r.udNonZero); p = puts_(p, ", first 16 B ");
  for (int i = 0; i < 4; i++) { p = puthex(p, r.head[i]); *p++ = ' '; } *p++ = '\n'; *p = 0; out(l);
  p = l; p = line(p, "READ ERRORS: ", r.readErrors); p = puts_(p, "  last scsi "); p = puthex(p, r.lastScsi); p = puts_(p, " sense "); p = puthex(p, r.lastSense);
  p = puts_(p, r.why[0] ? "  first problem: " : "  no problem recorded"); if (r.why[0]) { r.why[63] = 0; p = puts_(p, r.why); } *p++ = '\n'; *p = 0; out(l);
  out(ok ? "UNIXNU-T0: READ OK (read only; nothing was written to the phone)\n" : "UNIXNU-T0: READ FAIL or incomplete (see lines above; nothing was written)\n");
}

int main(void)
{
  char l[200]; char *p;
  int oe = 0;
  gfd = (int)sc(SYS_open, (i64)"/dev/console", 1, 0, 0, 0, 0, &oe);
  if (oe) __asm__ volatile("brk #0");  // no console: crash init so the kernel panics visibly

  rawout("diag9 B: main reached, stack usable\n");
  out("diag9 C: global/bss write ok\n");
  out("UNIXNU DIAG9 T0 UFS READ-ONLY READINESS (RAM root, native-ufs-root=0, reads only, writes nothing)\n");
  line_str("kern.osversion", "kern.osversion");
  line_num("hw.activecpu", "hw.activecpu", 0);
  gLogging = 0;
  for (int t = 0; t <= SMP_DURATION; t += SMP_PERIOD) {
    if (t) sleep_s(SMP_PERIOD);
    report(t);
  }
  out("rebooting in 10 s, calling reboot(0)\n");
  sleep_s(HOLD_BEFORE_REBOOT);
  int re = 0;
  i64 r = sc(SYS_reboot, 0, 0, 0, 0, 0, 0, &re);
  p = l; p = puts_(p, "reboot returned errno "); p = putdec(p, re ? (u64)r : 0); *p++ = '\n'; *p = 0; out(l);
  for (;;) sleep_s(1);
}

// Entry. The kernel points SP at the argc slot, which is only pointer (8 byte) aligned; crt1 and dyld realign it, and so must we,
// or the first SP-based store takes an EL0 SP-alignment fault (delivered as SIGBUS). Stage A prints from registers and an
// in-text string only: no stack, no globals.
__attribute__((naked, used)) void start(void)
{
  __asm__ volatile(
    "mov x0, sp\n\t"
    "and sp, x0, #0xfffffffffffffff0\n\t"
    "mov x29, #0\n\t"
    "adr x0, 20f\n\t"
    "mov x1, #1\n\t"
    "mov x2, #0\n\t"
    "mov x16, #5\n\t"
    "svc #0x80\n\t"
    "b.cs 90f\n\t"
    "mov x19, x0\n\t"
    "mov x0, x19\n\t"
    "adr x1, 21f\n\t"
    "mov x2, #33\n\t"
    "mov x16, #4\n\t"
    "svc #0x80\n\t"
    "b 30f\n\t"
    "20: .asciz \"/dev/console\"\n\t"
    "21: .ascii \"diag5 A: entry, sp realigned, ok\\n\"\n\t"
    ".balign 4\n\t"
    "30: bl _main\n\t"
    "mov x16, #1\n\t"
    "svc #0x80\n\t"
    "90: brk #0\n\t"
    "1: b 1b");
}
