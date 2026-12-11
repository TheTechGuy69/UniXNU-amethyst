"""One heavy chain/replay run at a time on this host: a busy check (other sessions' compilers and runners) and a lock file.

busy()  -> [(pid, command line)] of heavy processes that are not ours (not our ancestors, not our descendants).
lock()  -> context manager: flock on ~/.cache/unixnu-chain/run.lock, blocking, a message every 30 s. Re-entrant in one process, and a child
           of the holder (env CHAIN_LOCK_HOLDER = the holder's pid, an ancestor of the child) does not take it again.
admit(no_cache, wait_idle) -> the runners' entry rule: with --no-cache refuse (exit 3, print the processes) while busy() is non-empty, unless
           wait_idle (poll every 30 s); then take the lock for the rest of the process. First the disk guard (diskguard.py): refuse under
           1 GiB free, warn under 5 GiB, and a watchdog that stops the run (our descendants, then this process) if free space falls under 1 GiB."""
import fcntl, os, sys, time
import diskguard
from pathlib import Path

LOCK = Path.home() / '.cache/unixnu-chain/run.lock'
SCRIPTS = {'check-gpu-chain.py', 'chain_engine.py', 'check-gpu-replay.py', 'build-routea.sh', 'compile-gpu.py'}
SCRIPT_PREFIX = ('build-gpu-',)
COMPILERS = {'clang', 'clang++', 'ld', 'ld.lld', 'ld.bfd', 'ld.gold', 'lld', 'cc1', 'cc1plus'}
WRAPPERS = {'python', 'python3', 'bash', 'sh', 'nice', 'ionice', 'timeout', 'env', 'ccache', 'time', 'setsid'}
POLL = 30


def _stat(pid):
    """(ppid, comm) of a process, or None if it is gone."""
    try:
        raw = Path(f'/proc/{pid}/stat').read_text()
    except OSError:
        return None
    comm = raw[raw.index('(') + 1:raw.rindex(')')]
    return int(raw[raw.rindex(')') + 2:].split()[1]), comm


def _argv(pid):
    try:
        return Path(f'/proc/{pid}/cmdline').read_bytes().decode(errors='replace').split('\0')[:-1]
    except OSError:
        return []


def _ours(me):
    """Our ancestors, ourselves and our descendants."""
    table = {}
    for p in Path('/proc').iterdir():
        if p.name.isdigit():
            s = _stat(int(p.name))
            if s:
                table[int(p.name)] = s[0]
    keep, pid = set(), me
    while pid in table and pid not in keep:   # ancestors (a shell that started us names our script on its own command line)
        keep.add(pid); pid = table[pid]
    below, grow = {me}, True
    while grow:   # descendants of ours only: not the other children of our ancestors (another session shares them)
        grow = False
        for p, pp in table.items():
            if pp in below and p not in below:
                below.add(p); grow = True
    return keep | below


def _heavy(pid, comm, argv):
    if comm in COMPILERS or (argv and Path(argv[0]).name in COMPILERS):
        return True
    if comm in WRAPPERS or comm.startswith('python') or (argv and Path(argv[0]).name.startswith('python')):
        # the script is one of the first words (python3 script, nice -n 19 python3 script, bash script); not a later word (an editor or grep naming it)
        for w in argv[:6]:
            n = Path(w).name
            if n in SCRIPTS or (n.startswith(SCRIPT_PREFIX) and n.endswith('.py')):
                return True
    return False


def busy(me=None):
    me = me or os.getpid()
    ours = _ours(me)
    found = []
    for p in sorted(Path('/proc').iterdir()):
        if not p.name.isdigit() or int(p.name) in ours:
            continue
        pid = int(p.name)
        s = _stat(pid)
        if s is None:
            continue
        argv = _argv(pid)
        if _heavy(pid, s[1], argv):
            found.append((pid, ' '.join(argv)[:200] or s[1]))
    return found


_held = {'fd': None, 'depth': 0}


class lock:
    def __enter__(self):
        if _held['depth']:
            _held['depth'] += 1
            return self
        holder = os.environ.get('CHAIN_LOCK_HOLDER')
        if holder and int(holder) in _ours(os.getpid()):   # a child of the process that holds it
            _held['depth'] = 1; _held['fd'] = None
            return self
        LOCK.parent.mkdir(parents=True, exist_ok=True)
        fd = os.open(LOCK, os.O_RDWR | os.O_CREAT, 0o644)
        began = time.monotonic(); said = 0
        while True:
            try:
                fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except BlockingIOError:
                if time.monotonic() - began >= said:
                    print(f'chainlock: waiting for another chain/replay run ({LOCK}) for {said} s', file=sys.stderr, flush=True)
                    said += POLL
                time.sleep(1)
        _held['fd'], _held['depth'] = fd, 1
        os.environ['CHAIN_LOCK_HOLDER'] = str(os.getpid())
        return self

    def __exit__(self, *exc):
        _held['depth'] -= 1
        if not _held['depth'] and _held['fd'] is not None:
            fcntl.flock(_held['fd'], fcntl.LOCK_UN); os.close(_held['fd']); _held['fd'] = None
            os.environ.pop('CHAIN_LOCK_HOLDER', None)


_keep = []


def admit(no_cache, wait_idle=False, name='chain'):
    """The runners' rule. Takes the lock and keeps it until the process ends."""
    diskguard.preflight(name)
    if no_cache:
        while True:
            others = busy()
            if not others:
                break
            if not wait_idle:
                print(f'{name}: REFUSED, the host is busy (a --no-cache run is a timing proof; use --wait-idle to wait):', file=sys.stderr)
                for pid, cmd in others:
                    print(f'  pid {pid}: {cmd}', file=sys.stderr)
                raise SystemExit(3)
            print(f'{name}: host busy ({len(others)} heavy processes), waiting {POLL} s', file=sys.stderr, flush=True)
            time.sleep(POLL)
    l = lock(); l.__enter__(); _keep.append(l)   # released by the process exit
    diskguard.watch_self(name)


if __name__ == '__main__':
    others = busy()
    for pid, cmd in others:
        print(f'{pid} {cmd}')
    print('busy' if others else 'idle')
    sys.exit(3 if others else 0)
