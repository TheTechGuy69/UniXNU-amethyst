// diag8: VerifiedRoot RAM-only anchor proof stub. Derived from init-report.c (same entry, syscalls and helpers).
// Reads the kernel's hw.vroot_proof (amethyst-vroot-proof-sysctl.patch), draws a large banner and the per-check results every
// SMP_PERIOD s for SMP_DURATION s, then reboot(0). The probe itself runs in the kernel at bsd_init (offline-owner-root-check=1).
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

// Mirror of struct vroot_proof_report in the kernel's hw.vroot_proof sysctl.
struct vroot_proof_report {
  u32 version, present, status, sigcalls;
  u32 results[8];
  u64 blocks;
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
    /* sp */ {"     ", "     ", "     ", "     ", "     "},
  };
  static const char L[] = "VERIFDALNOTUPB ";
  for (int i = 0; L[i]; i++) if (L[i] == c) return G[i][row];
  return G[14][row];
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

static int check(const char *name, u32 got, u32 want)
{
  char l[96]; char *p = l;
  p = puts_(p, got == want ? "  PASS " : "  FAIL ");
  p = puts_(p, name); p = puts_(p, " = "); p = putdec(p, got); p = puts_(p, " (expect "); p = putdec(p, want); p = puts_(p, ")\n"); *p = 0; out(l);
  return got == want;
}

static void report(int t)
{
  char l[200]; char *p = l;
  struct vroot_proof_report r;
  u64 len = sizeof r; int e;
  i64 rc = sc(SYS_sysctlbyname, (i64)"hw.vroot_proof", 14, (i64)&r, (i64)&len, 0, 0, &e);
  p = puts_(p, "\n==== UNIXNU-VROOT t="); p = putdec(p, (u64)t); p = puts_(p, "s ====\n"); *p = 0; out(l);
  if (e || len != sizeof r) {
    banner("NO PROBE");
    p = l; p = puts_(p, "hw.vroot_proof unavailable: errno "); p = putdec(p, e ? (u64)rc : 0); p = puts_(p, " len "); p = putdec(p, len); *p++ = '\n'; *p = 0; out(l);
    return;
  }
  if (!r.present || (!r.status && !r.results[0] && !r.results[1] && !r.sigcalls)) {
    banner("NOT RUN");
    out(r.present ? "probe linked but did not run: boot-arg offline-owner-root-check=1 missing?\n" : "probe archive not linked into this kernel\n");
    return;
  }
  int ok = 1;
  ok &= check("open (our anchor, signed header+table)", r.results[0], 0);
  ok &= check("sample blocks verified", r.results[1], 4);
  ok &= check("tampered signature refused (VR_SIGNATURE)", r.results[2], 3);
  ok &= check("tampered volume UUID refused (VR_SIGNATURE)", r.results[3], 3);
  ok &= check("tampered hash table refused (VR_HASH_TABLE)", r.results[4], 4);
  ok &= check("corrupted block refused (VR_BLOCK)", r.results[5], 5);
  ok &= check("wrong anchor refused (VR_KEY)", r.results[6], 2);
  ok &= check("old generation refused (VR_FORMAT)", r.results[7], 1);
  ok &= check("signature verifications", r.sigcalls, 4);
  ok &= check("kernel status flag", r.status, 1);
  p = l; p = puts_(p, "volume blocks="); p = putdec(p, r.blocks); *p++ = '\n'; *p = 0; out(l);
  banner(ok ? "VERIFIED" : "FAILED");
  out(ok ? "UNIXNU-VROOT: VERIFIED (kernel RSA/SHA path accepted our anchor and refused every tamper)\n"
         : "UNIXNU-VROOT: FAILED (see FAIL lines above)\n");
}

int main(void)
{
  char l[200]; char *p;
  int oe = 0;
  gfd = (int)sc(SYS_open, (i64)"/dev/console", 1, 0, 0, 0, 0, &oe);
  if (oe) __asm__ volatile("brk #0");  // no console: crash init so the kernel panics visibly

  rawout("diag8 B: main reached, stack usable\n");
  out("diag8 C: global/bss write ok\n");
  out("UNIXNU DIAG8 VERIFIEDROOT RAM PROOF (RAM only, native-ufs-root=0, no partition read)\n");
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
