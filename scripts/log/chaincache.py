"""Content-addressed cache for check-gpu-chain.py, in ~/.cache/unixnu-chain/ (outside git).

Nothing is looked up by a file name, a stage or a build number: every key is a SHA-256 over what actually goes in.
  compile: compiler version + flags + every file the translation unit includes (name and content, as the compiler itself lists them; a mutation is
           simply a changed file) -> object; compiler + link flags + object keys -> binary.
  result:  binary bytes + case arguments + environment -> (exit status, stdout, stderr). The simulator and its inputs are compiled into the binary.
Compiles run with relative paths from their own directory, so the same sources give the same bytes in any temporary directory; equal binaries from
different variants are then run once and share the result. ccache wraps the compiler too when it is installed (its directory is inside the cache).
With enabled=False nothing is read or written and nothing is shared: every compile and every case really runs."""
import hashlib, json, os, shutil, subprocess, threading
from pathlib import Path

ROOT = Path.home() / '.cache/unixnu-chain'
CAP = 3 * 10**9                  # bytes, the whole directory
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

    def evict(self):
        """Keep our own entries under the cap, removing the least recently used first. Returns (bytes kept, files removed)."""
        self.save_deps()
        limit = CAP - CCACHE_CAP
        files = []
        for kind in ('object', 'binary', 'result'):
            for p in (self.root / kind).glob('*/*'):
                try:
                    s = p.stat()
                    files.append((s.st_mtime, s.st_size, p))
                except OSError:
                    pass
        total = sum(s for _, s, _ in files)
        removed = 0
        for _, size, p in sorted(files, key=lambda f: f[0]):
            if total <= limit:
                break
            p.unlink(missing_ok=True)
            total -= size
            removed += 1
        return total, removed

    def size(self):
        return sum(p.stat().st_size for p in self.root.rglob('*') if p.is_file()) if self.root.exists() else 0

    def clear(self):
        if self.root.exists():
            shutil.rmtree(self.root)

    def summary(self):
        c = self.count
        return (f'cache {"on" if self.enabled else "off"}{" + ccache" if self.ccache and self.enabled else ""}: objects {c["object hit"]} hit / {c["object miss"]} miss, '
                f'binaries {c["binary hit"]} hit / {c["binary miss"]} miss, results {c["result hit"]} hit / {c["result miss"]} miss / {c["result shared"]} shared')
