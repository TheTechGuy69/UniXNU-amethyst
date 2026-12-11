"""Free-space guard for builds and chain/replay runs (owner 2026-12-11: the disk filled and killed a session).

preflight(name)        before a build or gate: refuse (exit 4) when a filesystem the run writes to has less than STOP free, warn when less than WARN.
run(cmd, name)         run a build step under a watchdog: every POLL s it checks free space; below STOP it stops the step's whole process tree
                       (SIGTERM, then SIGKILL after GRACE s) and returns STOPPED_RC. Output already written (the logs) is kept.
watch_self(name)       the same watchdog for a runner that does its own work in this process (check-gpu-chain.py, check-gpu-replay.py,
                       chain_engine.py; chainlock.admit starts it): it stops our descendants, then raises SystemExit(STOPPED_RC) in the
                       main thread so temporary folders are removed on the way out.

watch PID (command line, for shell build scripts: build-routea.sh starts `diskguard.py --watch $$ --name ...` in the background):
                       the same watchdog for that process tree (not itself); exits when PID ends. The script's EXIT trap still runs (SIGTERM first).
Filesystems checked: the one holding ~/unixnu, ~/.cache and the temporary folder (tempfile.gettempdir(); /tmp is RAM on this host).
Environment (for tests): UNIXNU_DISK_WARN_GIB, UNIXNU_DISK_STOP_GIB, UNIXNU_DISK_PATHS (':'-separated), UNIXNU_DISK_POLL."""
import os, shutil, signal, sys, tempfile, threading, time, _thread
from pathlib import Path

GIB = 1 << 30
WARN = float(os.environ.get('UNIXNU_DISK_WARN_GIB', 5)) * GIB
STOP = float(os.environ.get('UNIXNU_DISK_STOP_GIB', 1)) * GIB
POLL = float(os.environ.get('UNIXNU_DISK_POLL', 3))
GRACE = 10
STOPPED_RC = 75


def paths():
    if os.environ.get('UNIXNU_DISK_PATHS'):
        return [p for p in os.environ['UNIXNU_DISK_PATHS'].split(':') if p]
    home = Path.home()
    return [str(home / 'unixnu'), str(home / '.cache'), tempfile.gettempdir()]


def lowest():
    """(free bytes, path) of the fullest filesystem among paths(); each filesystem counted once."""
    seen, low = set(), None
    for p in paths():
        q = Path(p)
        while not q.exists() and q != q.parent:
            q = q.parent
        try:
            dev = os.stat(q).st_dev
            free = shutil.disk_usage(q).free
        except OSError:
            continue
        if dev in seen:
            continue
        seen.add(dev)
        if low is None or free < low[0]:
            low = (free, str(q))
    return low or (float('inf'), '?')


def gib(n):
    return f'{n / GIB:.1f} GiB'


def preflight(name='build'):
    free, where = lowest()
    if free < STOP:
        print(f'{name}: REFUSED, only {gib(free)} free on {where} (minimum {gib(STOP)}). Free space first; nothing was started.', file=sys.stderr, flush=True)
        raise SystemExit(4)
    if free < WARN:
        print(f'{name}: WARNING, only {gib(free)} free on {where} (below {gib(WARN)}). The run is stopped if it falls under {gib(STOP)}.',
              file=sys.stderr, flush=True)
    return free


def _children():
    table = {}
    for p in Path('/proc').iterdir():
        if p.name.isdigit():
            try:
                raw = (p / 'stat').read_text()
            except OSError:
                continue
            table.setdefault(int(raw[raw.rindex(')') + 2:].split()[1]), []).append(int(p.name))
    return table


def descendants(root):
    table, out, todo = _children(), [], [root]
    while todo:
        for c in table.get(todo.pop(), []):
            out.append(c); todo.append(c)
    return out


def kill_tree(root, include_root=True):
    """SIGTERM the tree under root (and root), then SIGKILL what is left after GRACE s. Repeats the walk: a dying parent may start no more."""
    def signal_all(sig, extra=()):
        pids = (set(descendants(root)) | set(extra) | ({root} if include_root else set())) - {os.getpid()}   # never the guard itself
        for pid in pids:
            try:
                os.kill(pid, sig)
            except OSError:
                pass
        return pids
    # freeze the descendants first (not root: a shell that started root would report it as stopped), so none starts a new child between the
    # walk and the signal; root itself can start no new child while it waits for a frozen one
    frozen = set(descendants(root)) - {os.getpid()}
    for pid in frozen:
        try:
            os.kill(pid, signal.SIGSTOP)
        except OSError:
            pass
    frozen |= signal_all(signal.SIGTERM, frozen)
    for pid in frozen:                    # every frozen pid is continued, even one reparented away from root meanwhile
        try:
            os.kill(pid, signal.SIGCONT)
        except OSError:
            pass
    end = time.monotonic() + GRACE
    while time.monotonic() < end:
        if not [p for p in frozen | set(descendants(root)) if p != root and _alive(p)] and (not include_root or not _alive(root)):
            return
        time.sleep(0.5)
    signal_all(signal.SIGKILL, frozen)


def _alive(pid):
    try:
        return Path(f'/proc/{pid}/stat').read_text().split(') ')[1][0] != 'Z'
    except (OSError, IndexError):
        return False


def message(name, free, where):
    return (f'\n{name}: STOPPED, free space fell to {gib(free)} on {where} (minimum {gib(STOP)}). The job and its processes were stopped; '
            f'logs written so far are kept. Free space, then start it again.\n')


def run(cmd, name='build', shell=None, **kw):
    """subprocess.run with the watchdog. Returns the return code, or STOPPED_RC when the watchdog stopped it."""
    import subprocess
    preflight(name)
    p = subprocess.Popen(cmd, shell=isinstance(cmd, str) if shell is None else shell, **kw)
    while True:
        try:
            rc = p.wait(timeout=POLL)
            break
        except subprocess.TimeoutExpired:
            free, where = lowest()
            if free < STOP:
                print(message(name, free, where), file=sys.stderr, flush=True)
                kill_tree(p.pid)
                p.wait()
                return STOPPED_RC
        except KeyboardInterrupt:
            kill_tree(p.pid)
            p.wait()
            raise
    return rc


_watch = {'on': False}


def watch_self(name='chain'):
    """Start once per process. On low space: stop every descendant, then end the process with STOPPED_RC from the main thread."""
    if _watch['on']:
        return
    _watch['on'] = True
    me = os.getpid()

    def loop():
        while True:
            time.sleep(POLL)
            free, where = lowest()
            if free >= STOP:
                continue
            print(message(name, free, where), file=sys.stderr, flush=True)
            _watch['stopping'] = True
            kill_tree(me, include_root=False)
            _thread.interrupt_main(signal.SIGTERM)
            end = time.monotonic() + 60   # workers may start more children while the main thread unwinds: keep stopping them
            while time.monotonic() < end:
                kill_tree(me, include_root=False)
                time.sleep(1)
            os._exit(STOPPED_RC)

    def on_term(*_):
        raise SystemExit(STOPPED_RC)

    def at_exit():   # registered before the runner's own exit hooks (chaincache), so it runs after them: the code is 75 whatever the unwinding did
        if _watch.get('stopping'):
            sys.stdout.flush(); sys.stderr.flush()
            os._exit(STOPPED_RC)
    import atexit
    atexit.register(at_exit)
    if threading.current_thread() is threading.main_thread():
        signal.signal(signal.SIGTERM, on_term)
    threading.Thread(target=loop, name='diskguard', daemon=True).start()


def watch_pid(pid, name):
    while _alive(pid):
        time.sleep(POLL)
        free, where = lowest()
        if free < STOP:
            print(message(name, free, where), file=sys.stderr, flush=True)
            kill_tree(pid)
            return STOPPED_RC
    return 0


if __name__ == '__main__':
    if len(sys.argv) >= 3 and sys.argv[1] == '--watch':
        sys.exit(watch_pid(int(sys.argv[2]), sys.argv[4] if len(sys.argv) >= 5 and sys.argv[3] == '--name' else f'pid {sys.argv[2]}'))
    if len(sys.argv) >= 2 and sys.argv[1] == '--preflight':
        preflight(sys.argv[2] if len(sys.argv) >= 3 else 'build'); sys.exit(0)
    free, where = lowest()
    print(f'{gib(free)} free on {where} (warn below {gib(WARN)}, stop below {gib(STOP)})')
    sys.exit(4 if free < STOP else 1 if free < WARN else 0)
