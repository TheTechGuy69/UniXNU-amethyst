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

// Mirror of struct armcpu_smp_report in the kernel's hw.armcpu_smp sysctl (amethyst-armcpu-smp-sysctl.patch).
struct armcpu_smp_report {
  u64 ipi_sent, ipi_taken, timer_irqs;
  u32 version, requested, running, conduit, boot_mpidr, pad;
  u32 step[8], mpidr[8], seen[8], fail[8], timer[8], sgi[8];
  i32 psci[8];
  u32 sys[8][5], boot_sys[5];
};

static char *putsdec(char *p, i64 v) { if (v < 0) { *p++ = '-'; v = -v; } return putdec(p, (u64)v); }
static char *padto(char *p, char *start, int width) { while (p - start < width) *p++ = ' '; return p; }

static const char *psci_name(i32 rc, u32 step)
{
  if (rc == 0 && step < 4) return "not issued";   // slot untouched
  switch (rc) {
    case 0: return "SUCCESS";
    case -1: return "NOT_SUPPORTED";
    case -2: return "INVALID_PARAMETERS";
    case -3: return "DENIED";
    case -4: return "ALREADY_ON";
    case -5: return "ON_PENDING";
    case -6: return "INTERNAL_FAILURE";
    case -7: return "NOT_PRESENT";
    case -8: return "DISABLED";
    case -9: return "INVALID_ADDRESS";
    case -1000: return "start thread failed";
    case -1001: return "no PSCI conduit";
    default: return "?";
  }
}

static void perf_line(int level)
{
  char name[40], l[200], key[48]; char *p = l; u64 a = 0, b = 0, c = 0, d = 0;
  static const char *const base[2] = {"hw.perflevel0.", "hw.perflevel1."};
  static const char *const names[] = {"physicalcpu", "physicalcpu_max", "logicalcpu", "logicalcpu_max", "name"};
  u64 *vals[4] = {&a, &b, &c, &d};
  int ok[4];
  for (int i = 0; i < 4; i++) {
    char *k = key; k = puts_(k, base[level]); k = puts_(k, names[i]); *k = 0;
    ok[i] = ctl_num(key, vals[i]) == 0;
  }
  { char *k = key; k = puts_(k, base[level]); k = puts_(k, names[4]); *k = 0; if (ctl_str(key, name, sizeof name)) { name[0] = '?'; name[1] = 0; } }
  p = puts_(p, "perflevel"); p = putdec(p, (u64)level); *p++ = ' '; p = puts_(p, name); p = puts_(p, ": physical ");
  if (ok[0] && ok[1]) { p = putdec(p, a); *p++ = '/'; p = putdec(p, b); } else p = puts_(p, "n/a");
  p = puts_(p, " logical ");
  if (ok[2] && ok[3]) { p = putdec(p, c); *p++ = '/'; p = putdec(p, d); } else p = puts_(p, "n/a");
  p = puts_(p, "  (active/max)\n"); *p = 0; out(l);
}

static void smp_block(int t)
{
  char l[220]; char *p = l; u64 v = 0;
  p = puts_(p, "==== SMP t="); p = putdec(p, (u64)t); p = puts_(p, "s ====\n"); *p = 0; out(l);
  p = l; p = puts_(p, "hw ncpu="); p = ctl_num("hw.ncpu", &v) ? puts_(p, "?") : putdec(p, v);
  p = puts_(p, " activecpu="); p = ctl_num("hw.activecpu", &v) ? puts_(p, "?") : putdec(p, v);
  p = puts_(p, " physical="); p = ctl_num("hw.physicalcpu", &v) ? puts_(p, "?") : putdec(p, v);
  p = puts_(p, "/"); p = ctl_num("hw.physicalcpu_max", &v) ? puts_(p, "?") : putdec(p, v);
  p = puts_(p, " logical="); p = ctl_num("hw.logicalcpu", &v) ? puts_(p, "?") : putdec(p, v);
  p = puts_(p, "/"); p = ctl_num("hw.logicalcpu_max", &v) ? puts_(p, "?") : putdec(p, v);
  *p++ = '\n'; *p = 0; out(l);
  perf_line(0);
  perf_line(1);
  struct armcpu_smp_report r;
  u64 len = sizeof r; int e;
  i64 rc = sc(SYS_sysctlbyname, (i64)"hw.armcpu_smp", 13, (i64)&r, (i64)&len, 0, 0, &e);
  if (e || len != sizeof r) {
    p = l; p = puts_(p, "hw.armcpu_smp unavailable: errno "); p = putdec(p, e ? (u64)rc : 0); p = puts_(p, " len "); p = putdec(p, len); *p++ = '\n'; *p = 0; out(l);
    return;
  }
  p = l; p = puts_(p, "armcpu requested="); p = putdec(p, r.requested); p = puts_(p, " running="); p = putdec(p, r.running);
  p = puts_(p, " conduit="); p = puts_(p, r.conduit == 1 ? "smc" : r.conduit == 2 ? "hvc" : "none");
  p = puts_(p, " boot_mpidr="); p = puthex(p, r.boot_mpidr);
  p = puts_(p, " ipi_sent="); p = putdec(p, r.ipi_sent); p = puts_(p, " ipi_taken="); p = putdec(p, r.ipi_taken);
  *p++ = '\n'; *p = 0; out(l);
  out("cpu step psci(CPU_ON)                 expect_mpidr seen_mpidr fail timer sgi   EL MIDR\n");
  for (int i = 0; i < 8; i++) {
    char *s0 = p = l;
    p = putdec(p, (u64)i); p = padto(p, s0, 4);
    char *q = p; p = putdec(p, r.step[i]); p = padto(p, q, 5);
    q = p; p = putsdec(p, r.psci[i]); *p++ = ' '; p = puts_(p, psci_name(r.psci[i], r.step[i])); p = padto(p, q, 31);
    q = p; p = puthex(p, r.mpidr[i]); p = padto(p, q, 13);
    q = p; p = puthex(p, r.seen[i]); p = padto(p, q, 11);
    q = p; p = putdec(p, r.fail[i]); p = padto(p, q, 5);
    q = p; p = putdec(p, r.timer[i]); p = padto(p, q, 6);
    q = p; p = putdec(p, r.sgi[i]); p = padto(p, q, 6);
    p = putdec(p, r.sys[i][0] >> 2 & 3); *p++ = ' '; p = puthex(p, r.sys[i][4]);
    *p++ = '\n'; *p = 0; out(l);
  }
  out("steps: 1 nub 2 registered 3 thread 4 CPU_ON issued 5 entered 6 GIC ok 7 running. fail: 1 MPIDR mismatch 2 redist 3 remote GIC 4 register\n");
}

int main(void)
{
  char l[200]; char *p;
  int oe = 0;
  gfd = (int)sc(SYS_open, (i64)"/dev/console", 1, 0, 0, 0, 0, &oe);
  if (oe) __asm__ volatile("brk #0");  // no console: crash init so the kernel panics visibly

  rawout("diag5 B: main reached, stack usable\n");   // before any global is written
  out("diag5 C: global/bss write ok\n");
  line_num("early hw.activecpu", "hw.activecpu", 0);
  out("UNIXNU DIAG6 HARDWARE REPORT\n");
  // uname fields
  line_str("uname.sysname", "kern.ostype");
  line_str("uname.nodename", "kern.hostname");
  line_str("uname.release", "kern.osrelease");
  line_str("uname.version", "kern.version");
  line_str("uname.machine", "hw.machine");
  line_str("kern.osversion", "kern.osversion");
  line_str("hw.model", "hw.model");
  line_str("hw.machine", "hw.machine");
  line_num("hw.ncpu", "hw.ncpu", 0);
  line_num("hw.activecpu", "hw.activecpu", 0);
  line_num("hw.physicalcpu", "hw.physicalcpu", 0);
  line_num("hw.nperflevels", "hw.nperflevels", 0);
  line_num("hw.perflevel0.logicalcpu", "hw.perflevel0.logicalcpu", 0);
  line_num("hw.perflevel0.physicalcpu", "hw.perflevel0.physicalcpu", 0);
  line_str("hw.perflevel0.name", "hw.perflevel0.name");
  line_num("hw.perflevel1.logicalcpu", "hw.perflevel1.logicalcpu", 0);
  line_num("hw.perflevel1.physicalcpu", "hw.perflevel1.physicalcpu", 0);
  line_str("hw.perflevel1.name", "hw.perflevel1.name");
  line_num("hw.memsize", "hw.memsize", 0);
  line_num("hw.pagesize", "hw.pagesize", 0);
  line_num("hw.cpufamily", "hw.cpufamily", 1);

  // ticks (diag5; off here)
  gLogging = 0;
  for (int i = 1; i <= TICKS; i++) {
    p = l; p = puts_(p, "tick "); p = putdec(p, (u64)i); *p++ = '\n'; *p = 0; out(l);
    sleep_s(1);
  }

  // SMP check: block at once, then every SMP_PERIOD s for SMP_DURATION s
  gLogging = 0;
  for (int t = 0; t <= SMP_DURATION; t += SMP_PERIOD) {
    if (t) sleep_s(SMP_PERIOD);
    smp_block(t);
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
