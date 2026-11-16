// Static, freestanding arm64 Darwin init stub v3 (diag5, "hardware report"). No dyld, no libc: raw BSD syscalls through svc #0x80.
// Order: A (asm, no stack) / B (stack) / C (bss) ladder, early hw.activecpu, hardware report, 30 ticks, memory test (64 MiB steps, capped),
// summary, final hw.activecpu, hw.activecpu every 5 s for 120 s (SMP check), reboot(0).
typedef unsigned long u64;
typedef long i64;
typedef unsigned int u32;
typedef unsigned char u8;

#define SYS_exit 1
#define SYS_write 4
#define SYS_open 5
#define SYS_reboot 55
#define SYS_munmap 73
#define SYS_select 93
#define SYS_mmap 197
#define SYS_sysctlbyname 274

// Test knobs. MEM_MARGIN keeps this much of vm.page_free_count untouched so the test cannot starve the kernel.
#define MEM_STEP (64UL << 20)
#define MEM_MARGIN (256UL << 20)
#define MEM_CEILING (16UL << 30)
#define TICKS 30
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

  // ticks (not part of the repeated summary)
  gLogging = 0;
  for (int i = 1; i <= TICKS; i++) {
    p = l; p = puts_(p, "tick "); p = putdec(p, (u64)i); *p++ = '\n'; *p = 0; out(l);
    sleep_s(1);
  }

  gLogging = 1;
  // memory test: one anonymous mapping of growing size, every page touched, then unmapped
  u64 page = 4096, v = 0;
  if (!ctl_num("hw.pagesize", &v) && v >= 4096 && v <= 65536) page = v;
  u64 freepages = 0, cap = MEM_CEILING;
  const char *why = "ceiling";
  if (ctl_num("vm.page_free_count", &freepages) || freepages * page <= MEM_MARGIN) {
    cap = 0; why = "vm.page_free_count unavailable or too small";
  } else if (freepages * page - MEM_MARGIN < cap) {
    cap = freepages * page - MEM_MARGIN; why = "free memory minus margin";
  }
  p = l; p = puts_(p, "vm.page_free_count="); p = putdec(p, freepages);
  p = puts_(p, " free_MiB="); p = putdec(p, freepages * page >> 20);
  p = puts_(p, " test_cap_MiB="); p = putdec(p, cap >> 20); p = puts_(p, " ("); p = puts_(p, why); p = puts_(p, ")\n"); *p = 0; out(l);
  u64 best = 0;
  gLogging = 0;
  const char *stop = "cap reached";
  for (u64 sz = MEM_STEP; sz <= cap; sz += MEM_STEP) {
    p = l; p = puts_(p, "mem try "); p = putdec(p, sz >> 20); p = puts_(p, " MiB\n"); *p = 0; out(l);
    int me = 0;
    i64 a = sc(SYS_mmap, 0, (i64)sz, 3, 0x1002 /* MAP_ANON|MAP_PRIVATE */, -1, 0, &me);
    if (me) {
      p = l; p = puts_(p, "mem mmap failed errno "); p = putdec(p, (u64)a); *p++ = '\n'; *p = 0; out(l);
      stop = "mmap failed"; break;
    }
    volatile u8 *m = (volatile u8 *)a;
    for (u64 o = 0; o < sz; o += page) m[o] = 1;
    sc(SYS_munmap, a, (i64)sz, 0, 0, 0, 0, 0);
    best = sz;
  }
  gLogging = 1;
  p = l; p = puts_(p, "MEM MAX OK "); p = putdec(p, best >> 20); p = puts_(p, " MiB (stopped: "); p = puts_(p, stop); p = puts_(p, ")\n"); *p = 0; out(l);

  // the report has scrolled away by now: print it again, hold, then reboot
  gLogging = 0;
  out("---- REPORT AGAIN ----\n");
  gLog[gLogLen] = 0;
  out(gLog);
  line_num("final hw.activecpu", "hw.activecpu", 0);
  line_num("final hw.ncpu", "hw.ncpu", 0);
  gLogging = 0;
  for (int t = SMP_PERIOD; t <= SMP_DURATION; t += SMP_PERIOD) {
    sleep_s(SMP_PERIOD);
    u64 n = 0; p = l; p = puts_(p, "smp t="); p = putdec(p, (u64)t); p = puts_(p, "s hw.activecpu=");
    if (ctl_num("hw.activecpu", &n)) p = puts_(p, "n/a"); else p = putdec(p, n);
    *p++ = '\n'; *p = 0; out(l);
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
