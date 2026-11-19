// SPDX-License-Identifier: MIT
// Crash report export (boot argument sheng-crash-export=<seconds>, needs sheng-log=1): every so many seconds BootLog.c's diag
// thread asks boot_diag_scan_crash() for the CrashReporter .ips files, then boot_diag_stream() streams them into a quarter of
// NativeUfs's export region (the quarter the log header does not name, so the header always names a complete set).
//
// Why: ReportCrash writes its reports to the Data volume, which on Route A / M4 is the RAM seed, so they are gone after the
// reset. The 32 MiB log window only holds the kernel message buffer, which says THAT a daemon crashed, not WHY.
//
// Directories (the top level and Retired/, no deeper): /private/var/mobile/Library/Logs/CrashReporter and
// /private/var/root/Library/Logs/CrashReporter. A file is taken when its name contains ".ips".
//
// Stream: the M2VCACH1 layout read-export.py already reads ("M2VCACH1", u32 dir length, dir, u32 count, then per file u32 path
// length, u32 mode, u32 uid, u32 gid, u64 size, path, contents; little-endian). Paths are relative: mobile/<name>,
// mobile/Retired/<name>, root/<name>, root/Retired/<name>.
//
// Bounds: at most CrashMaxFiles files, each at most CrashMaxFileBytes (larger ones are skipped and counted), and the whole
// stream within the budget BootLog.c passes (a quarter of the export region less 16 bytes). Read-only on the filesystem.
// The stream length is fixed by the scan: a file that changed size in between is cut or zero-padded to the scanned size and
// counted in boot_diag_errors, so BootLog.c's length check (stream + 16) always holds.
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/types.h>
#include <sys/vnode.h>
#include <sys/vnode_if.h>
#include <sys/uio.h>
#include <sys/dirent.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <string.h>
#include <IOKit/IOLib.h>

enum {CrashMaxFiles = 384, CrashMaxFileBytes = 2u << 20, CrashPathMax = 256, CrashRelMax = 192, CrashChunk = 64u << 10,
      CrashDirBuf = 8192};

struct crash_entry {
  uint64_t size;
  uint32_t mode, uid, gid, rel_len;
  char path[CrashPathMax];   // absolute, for vnode_open
  char rel[CrashRelMax];     // as written into the stream
};

static const struct {const char *path, *rel;} crash_dirs[] = {
  {"/private/var/mobile/Library/Logs/CrashReporter", "mobile"},
  {"/private/var/mobile/Library/Logs/CrashReporter/Retired", "mobile/Retired"},
  {"/private/var/root/Library/Logs/CrashReporter", "root"},
  {"/private/var/root/Library/Logs/CrashReporter/Retired", "root/Retired"},
};
static const char crash_stream_dir[] = "CrashReporter";

volatile uint32_t boot_diag_files, boot_diag_skipped, boot_diag_errors;
static struct crash_entry *crash_list;
static uint32_t crash_count;
static uint64_t crash_stream_bytes;

uint64_t boot_diag_scan_crash(uint64_t budget);
int boot_diag_stream(int (*emit)(const void *, uint32_t, void *), void *arg);

static int crash_name_wanted(const char *name, size_t len) {
  if (!len || name[0] == '.') return 0;
  for (size_t i = 0; i + 4 <= len; ++i) if (!memcmp(name + i, ".ips", 4)) return 1;
  return 0;
}

// Size, mode and owner of one regular file; 0 on success.
static int crash_stat(const char *path, struct crash_entry *e, vfs_context_t ctx) {
  vnode_t vp = NULLVP;
  int error = vnode_open(path, FREAD, 0, VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
  if (error) return error;
  struct vnode_attr va;
  VATTR_INIT(&va);
  VATTR_WANTED(&va, va_data_size); VATTR_WANTED(&va, va_mode); VATTR_WANTED(&va, va_uid); VATTR_WANTED(&va, va_gid);
  error = vnode_isreg(vp) ? vnode_getattr(vp, &va, ctx) : EFTYPE;
  if (!error) {
    e->size = VATTR_IS_SUPPORTED(&va, va_data_size) ? va.va_data_size : 0;
    e->mode = VATTR_IS_SUPPORTED(&va, va_mode) ? va.va_mode : 0;
    e->uid = VATTR_IS_SUPPORTED(&va, va_uid) ? va.va_uid : 0;
    e->gid = VATTR_IS_SUPPORTED(&va, va_gid) ? va.va_gid : 0;
  }
  vnode_close(vp, FREAD, ctx);
  return error;
}

// Adds the wanted files of one directory; returns the stream bytes added.
static uint64_t crash_scan_dir(unsigned d, uint64_t room, char *buf, vfs_context_t ctx) {
  vnode_t dvp = NULLVP;
  if (vnode_open(crash_dirs[d].path, FREAD, 0, 0, &dvp, ctx)) return 0;   // absent: nothing crashed there yet
  uint64_t added = 0;
  if (!vnode_isdir(dvp)) {vnode_close(dvp, FREAD, ctx); return 0;}
  uio_t uio = uio_create(1, 0, UIO_SYSSPACE, UIO_READ);
  off_t offset = 0;
  for (int eof = 0, rounds = 0; uio && !eof && rounds < 4096; ++rounds) {
    uio_reset(uio, offset, UIO_SYSSPACE, UIO_READ);
    uio_addiov(uio, (user_addr_t)(uintptr_t)buf, CrashDirBuf);
    int entries = 0;
    if (VNOP_READDIR(dvp, uio, 0, &eof, &entries, ctx)) {++boot_diag_errors; break;}
    const size_t got = CrashDirBuf - (size_t)uio_resid(uio);
    if (!got) break;
    offset = uio_offset(uio);
    for (size_t at = 0; at + offsetof(struct dirent, d_name) <= got;) {
      const struct dirent *de = (const struct dirent *)(void *)(buf + at);
      if (de->d_reclen == 0 || at + de->d_reclen > got) break;
      at += de->d_reclen;
      const size_t nlen = de->d_namlen;
      if (!de->d_ino || (de->d_type != DT_REG && de->d_type != DT_UNKNOWN) || !crash_name_wanted(de->d_name, nlen)) continue;
      if (crash_count >= CrashMaxFiles) {++boot_diag_skipped; continue;}
      struct crash_entry *e = &crash_list[crash_count];
      const size_t plen = strlen(crash_dirs[d].path), rlen = strlen(crash_dirs[d].rel);
      if (plen + 1 + nlen + 1 > sizeof e->path || rlen + 1 + nlen + 1 > sizeof e->rel) {++boot_diag_skipped; continue;}
      memcpy(e->path, crash_dirs[d].path, plen); e->path[plen] = '/';
      memcpy(e->path + plen + 1, de->d_name, nlen); e->path[plen + 1 + nlen] = 0;
      memcpy(e->rel, crash_dirs[d].rel, rlen); e->rel[rlen] = '/';
      memcpy(e->rel + rlen + 1, de->d_name, nlen); e->rel[rlen + 1 + nlen] = 0;
      e->rel_len = (uint32_t)(rlen + 1 + nlen);
      if (crash_stat(e->path, e, ctx)) {++boot_diag_errors; continue;}   // a directory named *.ips lands here too
      const uint64_t record = 24 + (uint64_t)e->rel_len + e->size;
      if (e->size > CrashMaxFileBytes || added + record > room) {++boot_diag_skipped; continue;}
      added += record;
      ++crash_count;
    }
  }
  if (uio) uio_free(uio);
  vnode_close(dvp, FREAD, ctx);
  return added;
}

// Builds the file list for the next boot_diag_stream; returns the stream length (never 0: an empty set is a valid stream).
uint64_t boot_diag_scan_crash(uint64_t budget) {
  boot_diag_files = boot_diag_skipped = boot_diag_errors = 0;
  crash_count = 0; crash_stream_bytes = 0;
  if (!crash_list) crash_list = (struct crash_entry *)IOMalloc(sizeof(struct crash_entry) * CrashMaxFiles);
  const uint64_t head = 8 + 4 + (sizeof crash_stream_dir - 1) + 4;
  if (!crash_list || budget < head) return 0;
  char *buf = (char *)IOMalloc(CrashDirBuf);
  if (!buf) return 0;
  vfs_context_t ctx = vfs_context_create(NULL);
  uint64_t total = head;
  for (unsigned d = 0; ctx && d < sizeof crash_dirs / sizeof crash_dirs[0]; ++d) total += crash_scan_dir(d, budget - total, buf, ctx);
  if (ctx) vfs_context_rele(ctx);
  IOFree(buf, CrashDirBuf);
  crash_stream_bytes = total;
  return total;
}

// Emits exactly the bytes boot_diag_scan_crash counted; returns 0 or the first emit failure.
int boot_diag_stream(int (*emit)(const void *, uint32_t, void *), void *arg) {
  if (!crash_list || !crash_stream_bytes) return -1;
  uint8_t *chunk = (uint8_t *)IOMalloc(CrashChunk);
  if (!chunk) return -2;
  int status = emit("M2VCACH1", 8, arg);
  const uint32_t dlen = sizeof crash_stream_dir - 1, count = crash_count;
  if (!status) status = emit(&dlen, 4, arg);
  if (!status) status = emit(crash_stream_dir, dlen, arg);
  if (!status) status = emit(&count, 4, arg);
  vfs_context_t ctx = vfs_context_create(NULL);
  for (uint32_t i = 0; !status && i < count; ++i) {
    const struct crash_entry *e = &crash_list[i];
    struct {uint32_t plen, mode, uid, gid; uint64_t size;} __attribute__((packed)) rec = {e->rel_len, e->mode, e->uid, e->gid, e->size};
    status = emit(&rec, sizeof rec, arg);
    if (!status) status = emit(e->rel, e->rel_len, arg);
    vnode_t vp = NULLVP;
    int readable = ctx && !status && !vnode_open(e->path, FREAD, 0, VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
    int short_read = !readable;
    for (uint64_t done = 0; !status && done < e->size;) {
      const uint32_t n = e->size - done < CrashChunk ? (uint32_t)(e->size - done) : CrashChunk;
      int resid = (int)n;
      if (readable && !vn_rdwr(UIO_READ, vp, (caddr_t)chunk, (int)n, (off_t)done, UIO_SYSSPACE, IO_NOAUTH | IO_NODELOCKED,
                               vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx))) {
        if (resid) {memset(chunk + (n - resid), 0, (size_t)resid); short_read = 1; readable = 0;}   // shrank: pad the rest
      } else {memset(chunk, 0, n); short_read = 1; readable = 0;}
      status = emit(chunk, n, arg);
      done += n;
    }
    if (vp) vnode_close(vp, FREAD, ctx);
    if (short_read) ++boot_diag_errors;
    else ++boot_diag_files;
  }
  if (ctx) vfs_context_rele(ctx);
  IOFree(chunk, CrashChunk);
  return status;
}
