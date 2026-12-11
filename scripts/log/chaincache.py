"""Content-addressed cache for check-gpu-chain.py, in ~/.cache/unixnu-chain/ (outside git).

Nothing is looked up by a file name, a stage or a build number: every key is a SHA-256 over what actually goes in.
  compile: compiler version + flags + every file the translation unit includes (name and content, as the compiler itself lists them; a mutation is
           simply a changed file) -> object; compiler + link flags + object keys -> binary.
  result:  binary bytes + case arguments + environment -> (exit status, stdout, stderr). The simulator and its inputs are compiled into the binary.
Compiles run with relative paths from their own directory, so the same sources give the same bytes in any temporary directory; equal binaries from
different variants are then run once and share the result. ccache wraps the compiler too when it is installed (its directory is inside the cache).
With enabled=False nothing is read or written and nothing is shared: every compile and every case really runs.

Pruning (owner 2026-12-11, the disk filled): every cached run writes runs/<stage>.json, the keys it used (stage = $UNIXNU_STAGE, set by
unixnu_build.py test; 'unstaged' otherwise). evict() runs at the end of every cached run, PASS or FAIL (atexit), and also from the command line
(python3 chaincache.py --prune). It removes entries older than MAX_AGE_DAYS, then the least recently used, until the directory is under CAP;
the entries of the latest run of the KEEP_STAGES most recently run stages are removed only if those alone are over the cap."""
import atexit, hashlib, json, os, shutil, subprocess, threading, time
from pathlib import Path

ROOT = Path.home() / '.cache/unixnu-chain'
CAP = int(float(os.environ.get('UNIXNU_CHAIN_CACHE_GB', 3)) * 10**9)   # bytes, the whole directory
KEEP_STAGES = 2                  # stages whose latest run's entries are kept first
MAX_AGE_DAYS = 10                # entries not used for this long are removed whatever the size
CCACHE_CAP = 10**9               # of which ccache's share, when ccache is installed
VERSION = '1'                    # change to drop every entry made by an older rule


def digest(*parts):
    h = hashlib.sha256()
    for p in parts:
        b = p if isinstance(p, bytes) else str(p).encode()
        h.update(len(b).to_bytes(8, 'little'))
        h.update(b)
    return h.hexdigest()


class Cache:
    def __init__(self, enabled, root=ROOT):
        self.enabled, self.root = enabled, Path(root)
        self.ccache = shutil.which('ccache')
        self.lock = threading.Lock()
        self.flights = {}
        self.compilers = {}
        self.deps = {}                # object file name -> the project files its translation unit includes (testselect.py maps changed files to tests with it)
        self.count = {k: 0 for k in ('object hit', 'object miss', 'binary hit', 'binary miss', 'result hit', 'result miss', 'result shared')}
        self.used = set()             # 'kind/key' of every entry this run read or wrote (runs/<stage>.json)
        self.evicted = False
        if enabled:
            atexit.register(self._at_exit)

    def _at_exit(self):
        if not self.evicted:
            try:
                self.evict()
            except Exception as e:   # never turn a run's result into a different failure
                print(f'chaincache: prune at exit failed: {e}')

    def note(self, what):
        with self.lock:
            self.count[what] += 1

    def compiler(self, name):
        """The compiler's identity: its version text and the bytes of the program itself."""
        with self.lock:
            if name not in self.compilers:
                version = subprocess.run([name, '--version'], capture_output=True, text=True, check=True).stdout
                program = hashlib.sha256(Path(shutil.which(name)).resolve().read_bytes()).hexdigest()
                self.compilers[name] = digest(VERSION, name, version, program)
            return self.compilers[name]

    def entry(self, kind, key):
        return self.root / kind / key[:2] / key

    def load(self, kind, key):
        if not self.enabled:
            return None
        path = self.entry(kind, key)
        try:
            data = path.read_bytes()
            os.utime(path)       # eviction removes the least recently used first
            with self.lock:
                self.used.add(f'{kind}/{key}')
            return data
        except OSError:
            return None

    def save(self, kind, key, data):
        if not self.enabled:
            return
        path = self.entry(kind, key)
        path.parent.mkdir(parents=True, exist_ok=True)
        tmp = path.with_name(f'{path.name}.{os.getpid()}.{threading.get_ident()}.tmp')
        tmp.write_bytes(data)
        os.replace(tmp, path)
        with self.lock:
            self.used.add(f'{kind}/{key}')

    def run(self, cmd, cwd):
        env = dict(os.environ)
        if self.ccache:
            env.update(CCACHE_DIR=str(self.root / 'ccache'), CCACHE_MAXSIZE=f'{CCACHE_CAP // 10**6}M', CCACHE_COMPILERCHECK='content', CCACHE_NOHASHDIR='1')
            if not self.enabled:
                env['CCACHE_DISABLE'] = '1'
        r = subprocess.run([str(c) for c in cmd], cwd=cwd, env=env, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit(f'FAILED: {" ".join(map(str, cmd))}\n{r.stdout[-4000:]}{r.stderr[-6000:]}')
        return r.stdout

    def object(self, compiler, source, flags, cwd, out):
        """Compile `source` (relative to cwd) to `out`; returns (out, key)."""
        listing = self.run([compiler, *flags, '-M', '-MT', 'x', source], cwd)
        files = listing.split(':', 1)[1].replace('\\\n', ' ').split()
        # the dependency list, kept beside the object as <name>.d (make format, as -MMD -MF writes it; the listing the key is made from is the same
        # preprocessor run, so the cache key and the compile command do not change) and in deps.json for testselect.py
        Path(out).with_suffix('.d').write_text(listing)
        with self.lock:
            self.deps.setdefault(Path(out).name, set()).update(f for f in files if not f.startswith('/usr/'))
        parts = [self.compiler(compiler), '\0'.join(flags), source]
        for f in sorted(set(files)):
            parts += [f, hashlib.sha256((Path(cwd) / f).read_bytes()).hexdigest()]
        key = digest(*parts)
        data = self.load('object', key)
        if data is not None:
            Path(out).write_bytes(data)
            self.note('object hit')
        else:
            wrapper = [self.ccache] if self.ccache else []
            self.run([*wrapper, compiler, *flags, '-c', source, '-o', out], cwd)
            self.save('object', key, Path(out).read_bytes())
            self.note('object miss')
        return Path(out), key

    def binary(self, compiler, objects, flags, cwd, out):
        """Link `objects` [(path relative to cwd, key)] to `out`; returns (out, sha256 of the binary's bytes)."""
        key = digest(self.compiler(compiler), '\0'.join(flags), *[k for _, k in objects])
        data = self.load('binary', key)
        if data is not None:
            Path(out).write_bytes(data)
            os.chmod(out, 0o755)
            self.note('binary hit')
        else:
            self.run([compiler, *flags, *[p for p, _ in objects], '-o', out], cwd)
            data = Path(out).read_bytes()
            self.save('binary', key, data)
            self.note('binary miss')
        return Path(out), hashlib.sha256(data).hexdigest()

    def result(self, binary, sha, case, env):
        """Run one case of a binary, or reuse the result of the same bytes with the same case and environment: (status, stdout, stderr)."""
        def execute():
            r = subprocess.run([str(binary), *case], capture_output=True, text=True, errors='replace', env=env)
            return r.returncode, r.stdout, r.stderr
        if not self.enabled:
            self.note('result miss')
            return execute()
        key = digest(VERSION, sha, json.dumps(list(case)), json.dumps(env, sort_keys=True))
        with self.lock:
            flight = self.flights.get(key)
            if flight is None:
                flight = self.flights[key] = {'lock': threading.Lock(), 'value': None}
        with flight['lock']:
            if flight['value'] is not None:
                self.note('result shared')
                return flight['value']
            data = self.load('result', key)
            if data is not None:
                flight['value'] = tuple(json.loads(data))
                self.note('result hit')
            else:
                flight['value'] = execute()
                # a signal (negative status) may be the host's doing (out of memory, interrupted): never kept
                if flight['value'][0] >= 0:
                    self.save('result', key, json.dumps(flight['value']).encode())
                self.note('result miss')
            return flight['value']

    def save_deps(self):
        """Merge this run's dependency lists into deps.json (names only; no cache entry depends on it)."""
        if not self.enabled or not self.deps:
            return
        path = self.root / 'deps.json'
        try:
            known = json.loads(path.read_text())
        except (OSError, ValueError):
            known = {}
        for name, files in self.deps.items():
            known[name] = sorted(set(known.get(name, [])) | {os.path.normpath(f) for f in files})
        self.root.mkdir(parents=True, exist_ok=True)
        tmp = path.with_name(f'deps.{os.getpid()}.tmp')
        tmp.write_text(json.dumps(known, indent=0, sort_keys=True))
        os.replace(tmp, path)

    def save_run(self):
        """runs/<stage>.json: this run's entries (the stage's latest run replaces its earlier one)."""
        if not self.enabled or not self.used:
            return
        stage = ''.join(c if c.isalnum() or c in '-_.' else '_' for c in os.environ.get('UNIXNU_STAGE', '') or 'unstaged')
        runs = self.root / 'runs'
        runs.mkdir(parents=True, exist_ok=True)
        tmp = runs / f'{stage}.{os.getpid()}.tmp'
        tmp.write_text(json.dumps({'stage': stage, 'time': time.time(), 'keys': sorted(self.used)}))
        os.replace(tmp, runs / f'{stage}.json')

    def evict(self):
        """Prune under the cap (see the module text). Returns (bytes kept, files removed)."""
        self.evicted = True
        self.save_deps()
        self.save_run()
        return prune(self.root)

    def size(self):
        return sum(p.stat().st_size for p in self.root.rglob('*') if p.is_file()) if self.root.exists() else 0

    def clear(self):
        if self.root.exists():
            shutil.rmtree(self.root)

    def summary(self):
        c = self.count
        return (f'cache {"on" if self.enabled else "off"}{" + ccache" if self.ccache and self.enabled else ""}: objects {c["object hit"]} hit / {c["object miss"]} miss, '
                f'binaries {c["binary hit"]} hit / {c["binary miss"]} miss, results {c["result hit"]} hit / {c["result miss"]} miss / {c["result shared"]} shared')


def prune(root=ROOT, cap=None, now=None, verbose=False):
    """Remove old entries, then least recently used ones, keeping the latest run of the KEEP_STAGES most recent stages longest. (bytes kept, removed)."""
    root = Path(root)
    cap = CAP if cap is None else cap
    now = time.time() if now is None else now
    limit = cap - CCACHE_CAP
    manifests = []
    for m in (root / 'runs').glob('*.json'):
        try:
            d = json.loads(m.read_text())
            manifests.append((d['time'], d['stage'], set(d['keys'])))
        except (OSError, ValueError, KeyError):
            m.unlink(missing_ok=True)
    manifests.sort(reverse=True)
    keep = set().union(*[k for _, _, k in manifests[:KEEP_STAGES]]) if manifests else set()
    for t, stage, _ in manifests[KEEP_STAGES:]:
        if now - t > MAX_AGE_DAYS * 86400:
            (root / 'runs' / f'{stage}.json').unlink(missing_ok=True)
    files = []
    for kind in ('object', 'binary', 'result'):
        for p in (root / kind).glob('*/*'):
            try:
                st = p.stat()
            except OSError:
                continue
            if p.name.endswith('.tmp') and now - st.st_mtime > 3600:   # left by a killed run
                p.unlink(missing_ok=True)
                continue
            files.append((f'{kind}/{p.name}' in keep, st.st_mtime, st.st_size, p))
    total = sum(f[2] for f in files)
    removed = 0
    # order: not kept and too old, then not kept by age, then kept by age
    for kept, mtime, size, p in sorted(files, key=lambda f: (f[0], f[1])):
        too_old = not kept and now - mtime > MAX_AGE_DAYS * 86400
        if total <= limit and not too_old:
            if not kept:
                continue
            break
        p.unlink(missing_ok=True)
        total -= size
        removed += 1
    for kind in ('object', 'binary', 'result'):
        for d in (root / kind).glob('*'):
            try:
                d.rmdir()   # only when empty
            except OSError:
                pass
    if verbose:
        print(f'chaincache: kept {total / 1e9:.2f} GB of entries (cap {limit / 1e9:.2f} GB + ccache {CCACHE_CAP / 1e9:.1f} GB), removed {removed} files; '
              f'protected: latest run of {", ".join(s for _, s, _ in manifests[:KEEP_STAGES]) or "no stage yet"}')
    return total, removed


if __name__ == '__main__':
    import argparse
    ap = argparse.ArgumentParser(description='Prune ~/.cache/unixnu-chain (the chain/replay cache) to its cap.')
    ap.add_argument('--prune', action='store_true', help='prune now (also trims ccache to its share)')
    ap.add_argument('--cap-gb', type=float, help=f'cap for this prune (default {CAP / 1e9:g} GB, env UNIXNU_CHAIN_CACHE_GB)')
    a = ap.parse_args()
    if not a.prune:
        ap.print_help(); raise SystemExit(0)
    import fcntl
    ROOT.mkdir(parents=True, exist_ok=True)
    fd = os.open(ROOT / 'run.lock', os.O_RDWR | os.O_CREAT, 0o644)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)   # never under a running chain/replay
    except BlockingIOError:
        raise SystemExit('chaincache: a chain/replay run holds the lock; prune after it ends')
    prune(ROOT, None if a.cap_gb is None else int(a.cap_gb * 10**9), verbose=True)
    if shutil.which('ccache') and (ROOT / 'ccache').exists():
        subprocess.run(['ccache', '--max-size', f'{CCACHE_CAP // 10**6}M', '--cleanup'], env=dict(os.environ, CCACHE_DIR=str(ROOT / 'ccache')),
                       capture_output=True)
    print(f'chaincache: directory now {sum(p.stat().st_size for p in ROOT.rglob("*") if p.is_file()) / 1e9:.2f} GB')
