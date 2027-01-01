#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Runs a GPU archive builder and says whether it worked. The exit code is the builder's; nothing can hide it (2026-12-30: a job whose last command was
"df" reported success although a check had stopped the builder, and the old archive was still there).
First preflight.py: would it compile and link? If not, the build does not start.
usage: run-archive.py [--no-reuse] [--serial] <builder.py> <log file>
Reuse: when nothing that goes into the outputs changed since the last run in which every check passed (archive_inputs.py), nothing is built; changed files that only
tests read are named, their tests are the gate's business. --no-reuse: milestones, or a doubt.
Two halves at the same time: the checks that need nothing from the build, and the build with the chain test. When the PC's used RAM reaches 12 GB (MAX_RAM) the checks half is
stopped and starts again, alone, after the build half. --serial: one after the other, as before.
Success = the builder returned 0 (both halves) AND wrote the archive in this run. Only then <archive>.ok names the builder and the archive's hash and inputs.json exists;
an image script must compare the .ok file. On any failure both are gone, so an old archive cannot pass for the new one."""
import hashlib, os, signal, subprocess, sys, time
from pathlib import Path
KIT = Path(__file__).resolve().parent
ARCHIVE = Path(os.environ.get('AMETHYST_ARCHIVE') or KIT / 'gpu-w3-build/libAmethystGpuW3.a')
MAX_RAM = float(os.environ.get('AMETHYST_MAX_RAM_GB', 12)) * 1e9
def used_ram():
    m = {l.split(':')[0]: int(l.split()[1]) * 1024 for l in open('/proc/meminfo')}; return m['MemTotal'] - m['MemAvailable']
def start(builder, log, lane):
    env = dict(os.environ); env.pop('AMETHYST_LANE', None)
    if lane: env['AMETHYST_LANE'] = lane
    with open(log, 'w') as f: return subprocess.Popen([sys.executable, str(builder)], stdout=f, stderr=subprocess.STDOUT, env=env, start_new_session=True)
def stop(p):
    if p.poll() is None:
        try: os.killpg(p.pid, signal.SIGTERM); p.wait(10)
        except subprocess.TimeoutExpired: os.killpg(p.pid, signal.SIGKILL); p.wait()
def run(builder, log, halves):
    """(exit code, peak RAM, what happened)."""
    peak, note = used_ram(), ''
    if not halves:
        p = start(builder, log, None)
        try:
            while p.poll() is None: peak = max(peak, used_ram()); time.sleep(0.5)
        finally: stop(p)
        return p.returncode, peak, 'one after the other'
    side = log.with_name(log.stem + '-checks' + log.suffix); build = start(builder, log, 'build'); checks = start(builder, side, 'checks')
    try:
        while build.poll() is None or checks.poll() is None:
            now = used_ram(); peak = max(peak, now)
            if now >= MAX_RAM and build.poll() is None and checks.poll() is None and not note:
                stop(checks); note = f'{now / 1e9:.1f} GB of RAM used: the checks half ran again alone after the build half'
            if (build.poll() or 0) and checks.poll() is None: stop(checks); break          # a failure ends both
            if not note and (checks.poll() or 0) and build.poll() is None: stop(build); break
            time.sleep(0.5)
        if note and build.returncode == 0:
            checks = start(builder, side, 'checks')
            while checks.poll() is None: peak = max(peak, used_ram()); time.sleep(0.5)
    finally: stop(build); stop(checks)
    if not note and build.returncode and build.returncode != -signal.SIGTERM: log.write_text('==== the checks half ====\n' + side.read_text(errors='replace') + '==== the build half ====\n' + log.read_text(errors='replace'))   # what failed comes last
    elif not note: log.write_text(log.read_text(errors='replace') + '==== the checks half ====\n' + side.read_text(errors='replace'))
    elif build.returncode == 0: log.write_text(log.read_text(errors='replace') + '==== the checks half, alone ====\n' + side.read_text(errors='replace'))
    bad = [x.returncode for x in (checks, build) if x.returncode and x.returncode != -signal.SIGTERM] or [x.returncode for x in (checks, build) if x.returncode]
    return (bad[0] if bad else 0), peak, note or 'two halves at the same time'
def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]; opts = {a for a in sys.argv[1:] if a.startswith('--')}
    if len(args) != 2 or opts - {'--no-reuse', '--serial'}: raise SystemExit(__doc__)
    builder, log = Path(args[0]).resolve(), Path(args[1]).expanduser().resolve(); ok = Path(str(ARCHIVE) + '.ok'); real = 'AMETHYST_ARCHIVE' not in os.environ
    pre = KIT / 'preflight.py' if real else os.environ.get('AMETHYST_TEST_PREFLIGHT')   # a test names its own, a real build cannot
    if real:
        sys.path.insert(0, str(KIT)); import archive_inputs as ai
        if '--no-reuse' not in opts:
            what, why = ai.decide(builder)
            if what == 'reuse':
                sha = hashlib.sha256(ARCHIVE.read_bytes()).hexdigest(); ok.write_text(f'{builder.name} {sha}\n')
                print(f'ARCHIVE REUSED: nothing in it changed since every check passed; sha256 {sha}')
                if why: print(f'{len(why)} files that only tests read changed; their tests must still run (unixnu_build.py gate):\n  ' + '\n  '.join(why))
                return 0
            print(f'ARCHIVE REBUILD, {len(why)} reasons:\n  ' + '\n  '.join(why[:40]) + ('\n  ...' if len(why) > 40 else ''), flush=True)
    ok.unlink(missing_ok=True)   # before anything can fail: an old archive cannot pass
    if pre and subprocess.run([sys.executable, str(pre), '--pinned', '--builder', builder.name]).returncode not in (0, 2):   # seconds instead of minutes (owner 2027-01-01)
        print(f'{"!" * 70}\nARCHIVE BUILD NOT STARTED: {builder.name}: preflight says it would fail (above). Nothing was built.\n{"!" * 70}', file=sys.stderr, flush=True); return 1
    if real:
        ai.COMMANDS.parent.mkdir(exist_ok=True); ai.NOT_GOOD.write_text(f'{builder.name}, started {time.strftime("%Y-%m-%d %H:%M:%S")}: not finished, or a check failed. Never reuse what is here; only a full run that passes removes this file.\n')
        ai.RECORD.unlink(missing_ok=True); ai.COMMANDS.unlink(missing_ok=True); os.environ['AMETHYST_COMMANDS'] = str(ai.COMMANDS)
    before = ARCHIVE.stat().st_mtime_ns if ARCHIVE.is_file() else 0; t = time.time()
    rc, peak, how = run(builder, log, (real or 'AMETHYST_TEST_HALVES' in os.environ) and '--serial' not in opts and "AMETHYST_LANE" in builder.read_text())
    why = f'the builder stopped with exit code {rc}' if rc else 'the builder wrote no archive' if not ARCHIVE.is_file() or ARCHIVE.stat().st_mtime_ns == before else ''
    if why:
        tail = '\n'.join(log.read_text(errors='replace').splitlines()[-6:])
        print(f'{"!" * 70}\nARCHIVE BUILD FAILED: {builder.name}: {why}\nThe archive on disk is NOT from this run. Log: {log}\n{"!" * 70}\n{tail}', file=sys.stderr, flush=True)
        return rc if 0 < rc < 256 else 1
    if real:
        ai.NOT_GOOD.unlink(missing_ok=True)
        try: ai.save(builder, t)
        except ai.CannotTell as e: ai.RECORD.unlink(missing_ok=True); print(f'note: no reuse next time: {e}')
        import preflight; preflight.save(builder)
    sha = hashlib.sha256(ARCHIVE.read_bytes()).hexdigest(); ok.write_text(f'{builder.name} {sha}\n')
    print(f'ARCHIVE BUILD OK: {builder.name}, {time.time() - t:.0f} s, {how}, peak RAM of the PC {peak / 1e9:.1f} GB, sha256 {sha}', flush=True); return 0
if __name__ == '__main__':
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))   # stopped from outside: the 'finally' above ends both halves
    sys.exit(main())
