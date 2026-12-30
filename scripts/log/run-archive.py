#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Runs a GPU archive builder and says whether it worked. The exit code is the builder's; nothing can hide it (2026-12-30: a job whose last command was
"df" reported success although a check had stopped the builder, and the old archive was still there).
usage: run-archive.py <builder.py> <log file>
Success = the builder returned 0 AND wrote the archive in this run. Only then <archive>.ok names the builder, its source state and the archive's hash;
an image script must compare it. On any failure the .ok file is gone, so an old archive cannot pass for the new one."""
import hashlib, os, subprocess, sys, time
from pathlib import Path
KIT = Path(__file__).resolve().parent
ARCHIVE = Path(os.environ.get('AMETHYST_ARCHIVE') or KIT / 'gpu-w3-build/libAmethystGpuW3.a')
def main():
    if len(sys.argv) != 3: raise SystemExit(__doc__)
    builder, log = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).expanduser(); ok = Path(str(ARCHIVE) + '.ok')
    ok.unlink(missing_ok=True); before = ARCHIVE.stat().st_mtime_ns if ARCHIVE.is_file() else 0; t = time.time()
    with open(log, 'w') as f: rc = subprocess.run([sys.executable, str(builder)], stdout=f, stderr=subprocess.STDOUT).returncode
    why = f'the builder stopped with exit code {rc}' if rc else 'the builder wrote no archive' if not ARCHIVE.is_file() or ARCHIVE.stat().st_mtime_ns == before else ''
    if why:
        tail = '\n'.join(log.read_text(errors='replace').splitlines()[-6:])
        print(f'{"!" * 70}\nARCHIVE BUILD FAILED: {builder.name}: {why}\nThe archive on disk is NOT from this run. Log: {log}\n{"!" * 70}\n{tail}', file=sys.stderr, flush=True)
        return rc if 0 < rc < 256 else 1
    sha = hashlib.sha256(ARCHIVE.read_bytes()).hexdigest(); ok.write_text(f'{builder.name} {sha}\n')
    print(f'ARCHIVE BUILD OK: {builder.name}, {time.time() - t:.0f} s, sha256 {sha}', flush=True); return 0
if __name__ == '__main__': sys.exit(main())
