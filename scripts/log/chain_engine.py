#!/usr/bin/env python3
"""The mutant engine of check-gpu-chain: one schema binary for the mutants whose change sits in a free function (mutant_schema.py), a separate compile
for the rest, and every mutant stops at the case that first kills it.

check-gpu-chain.py delegates its mutant phase to new_phase() / old_phase() here. As a program this file runs the engine on any runner:

  chain_engine.py [--src DIR] [-j N] [--no-cache] [--clear-cache] [--wait-idle] [--tier full|fast] [--engine new|old]

--src DIR   the scripts/log folder (default: this one) whose check-gpu-chain.py, FAULTS, MODES and MUTANTS are used, WITHOUT running that file's main():
            its text is executed minus the final main() call. A runner with post_checks() (this commit and later) runs its own main(), which calls
            the engine; an older one (db9221b, a496eb9, 10a66a7: no engine in it) has its main() run unchanged with MUTANTS emptied for the real-program
            part (every case, every post-check), and the engine then does the mutant phase.
--tier      full: every mutant (required before boot-cmd / milestone). fast: the cases and mutants testselect.py picks (it says what and why).
--engine    new (default) or old: today's loop, one compile per mutant and every case, kept for timing comparisons.

Output of the mutant phase, per mutant, in list order:  `mutant caught (<name>): case <case>; <why>`  or  `mutant NOT caught (<name>)`.
A mutant runs the cases in this order until one fails: the one that killed it last time (~/.cache/unixnu-chain/killers.json, by mutant name and the hash of its
old/new; used with --no-cache too: it only orders the cases), then every MODE, then the FAULTS in list order. Only TIMING lines differ between a cold, a warm and a --no-cache
run, except that a stale killers.json can make a different (still failing) case the one named."""
import argparse, contextlib, hashlib, io, json, os, re, shutil, subprocess, sys, tempfile, time, types
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import chaincache, chainlock, mutant_schema

KILLERS = chaincache.ROOT / 'killers.json'


# ------------------------------------------------------------ loading a runner without running it
def load_runner(src):
    """The runner's module with its final main() call left out: MODES, FAULTS, MUTANTS, headers, must_replace, cg, SAN, POOL, Gate, main..."""
    path = Path(src).resolve() / 'check-gpu-chain.py'
    text = path.read_text()
    stripped = re.sub(r'\nmain\(\)[ \t]*\n?\Z', '\n', text)
    if stripped == text:
        raise SystemExit(f'chain_engine: {path} does not end with a top-level main() call')
    mod = types.ModuleType('check_gpu_chain_runner')
    mod.__file__ = str(path)
    sys.path.insert(0, str(path.parent))
    exec(compile(stripped, str(path), 'exec'), mod.__dict__)
    return mod


# ------------------------------------------------------------ what the runner's main() builds before its mutants (the same, for a runner we do not run)
def sources(R, fence):
    """The files a chain.o is made of, {name: text}, the probe with its barriers as host fences."""
    K = R.KIT
    out = {}
    for p in [*K.glob('Amethyst*.h'), K / 'GpuPowerBoard.h', K / 'GpuPowerMode.h', K / 'check-gpu-db-fixture.h', K / 'check-gpu-chain.cpp', K / 'AmethystGpuCxProbe.cpp']:
        text = p.read_text()
        out[p.name] = fence(text) if p.name == 'AmethystGpuCxProbe.cpp' else text
    return out


def prepare(R, work, cache, jobs):
    """check-gpu-chain.py's setup for a runner we do not run: headers, the objects no mutant changes, build() and modes() as its main() has them."""
    inc = work / 'inc'; R.headers(inc)
    cg = R.cg
    flags = [*R.SAN, *R.POOL, '-ffile-compilation-dir=.']
    kit = work / 'kit'; kit.mkdir()
    for p in [*R.KIT.glob('*.h'), *R.KIT.glob('*.c')]:
        shutil.copyfile(p, kit / p.name)
    gen = work / 'gen'; gen.mkdir()
    incs = [str(x) for x in ('-I', cg.ADRENO, '-I', cg.SMMU4K, '-I', cg.SOC, '-I', cg.GEN, '-I', cg.HFI, '-I', cg.PM4)]
    fence = lambda s: re.sub(r'__asm__ volatile\("d[ms]b [a-z]*" ?::: ?"memory"\)', '__atomic_thread_fence(__ATOMIC_SEQ_CST)', s)
    objs = []

    def obj(compiler, src, *extra):
        o = f'{Path(src).stem}.o'
        _, key = cache.object(compiler, str(src), [*extra, *flags, '-I', 'inc', *incs, '-I', 'kit'], work, work / o)
        objs.append((f'../{o}', key))
    for n in ('ArmSmmu4K', 'ArmSmmu4KContext', 'ArmSmmu4KProgram', 'ArmSmmu4KLive', 'ArmSmmu4KStreams', 'ArmSmmu4KAudit'):
        obj('clang', cg.SMMU4K / f'{n}.c', '-std=c11')
    obj('clang', cg.PM4 / 'AdrenoPM4.c', '-std=c11')
    hfi = (cg.HFI / 'AdrenoHfi.c').read_text().replace('#if !defined(__aarch64__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__', '#if 0')
    (gen / 'AdrenoHfiHost.c').write_text(fence(hfi))
    for src in ('gen/AdrenoHfiHost.c', 'kit/ShengGmuVotes.c', cg.SOC / 'ShengGmuCommandDb.c', cg.HFI / 'AdrenoHfiVotes.c',
                cg.HFI / 'AdrenoHfiStartup.c', cg.SOC / 'ShengGmu.c', cg.HFI / 'AdrenoFirmware.c'):
        obj('clang', src, '-std=c11')
    for n in ('NativeAdrenoMemory', 'NativeAdrenoSha256', 'NativeAdrenoSmmuMemory', 'NativeAdrenoVm', 'NativeAdrenoGmuMemory', 'NativeAdrenoSmmuContext',
              'NativeAdrenoGmuContext', 'NativeAdrenoGpuContext', 'NativeAdrenoRing', 'NativeAdrenoCpInit', 'NativeAdrenoPwrup',
              'NativeAdrenoSubmit', 'NativeAdrenoTimer', 'NativeAdrenoUserClient', 'NativeAdrenoProfile'):
        (gen / f'{n}.cpp').write_text(fence((cg.ADRENO / f'{n}.cpp').read_text()))
        obj('clang++', f'gen/{n}.cpp', '-std=c++23', '-include', 'chain_host.h')

    def build(tag, mutant=None):
        d = work / tag; d.mkdir()
        for name, text in sources(R, fence).items():
            if mutant and mutant[1] == name:
                text = R.must_replace(text, mutant[2], mutant[3], mutant[0])
            (d / name).write_text(text)
        compiled = cache.object('clang++', 'check-gpu-chain.cpp', ['-std=c++23', '-Wno-format', *flags, '-I', '.', '-I', '../inc', *incs, '-I', '../kit'], d, d / 'chain.o')
        return cache.binary('clang++', [('chain.o', compiled[1]), *objs], R.SAN, d, d / 'chain')

    env = {'ASAN_OPTIONS': 'detect_leaks=0', 'PATH': '/usr/bin'}

    def modes(built, pool=None, faults=None):
        exe, sha = built
        out, failed = [], []
        cases = [(m,) for m in R.MODES] + (R.FAULTS if faults is None else faults)

        def one(case):
            status, stdout, stderr = cache.result(exe, sha, case, env)
            return status, stdout, stderr[:8000]
        for (m, *fault), (status, stdout, stderr) in zip(cases, pool.map(one, cases) if pool else map(one, cases)):
            if status:
                failed.append((' '.join([m, *fault]), stderr))
            else:
                out.append(stdout.strip())
        return out, failed
    return SimpleNamespace(work=work, cache=cache, jobs=jobs, flags=flags, incs=incs, fence=fence, objs=objs, build=build, modes=modes, env=env,
                           faults=None, select=None, plain_out=None)


# ------------------------------------------------------------ the mutants
def why_of(stderr):
    """The line that says what failed (as the runner always did), without addresses and process numbers."""
    why = next((l for l in stderr.splitlines() if l.startswith('mode ') or 'check-gpu-chain.cpp:' in l), None)
    if why is None:   # a sanitizer or a crash
        why = re.sub(r'==\d+==|0x[0-9a-f]+|/tmp/[^ )]+', '#', stderr[:200])
    return why


def mutant_key(m):
    return f'{m[0]}|{hashlib.sha256(chr(0).join((m[1], m[2], m[3])).encode()).hexdigest()}'


def new_phase(R, c):
    """The schema engine. c: work, cache, gate, jobs, pool, build, modes, flags, incs, fence, objs, env, faults, select, plain_out (the real program's
    stdout per case, for the equivalence guard). Prints the mutant lines; returns (uncaught names, ran count, stats)."""
    t0 = time.monotonic()
    work, cache = c.work, c.cache
    muts = R.MUTANTS
    chosen = set(range(len(muts))) if c.select is None else set(c.select)
    faults = R.FAULTS if c.faults is None else c.faults
    cases = [(m,) for m in R.MODES] + list(faults)
    names = [' '.join(x) for x in cases]
    texts = sources(R, c.fence)
    cflags = ['-std=c++23', '-Wno-format', *c.flags, '-I', '.', '-I', '../inc', *c.incs, '-I', '../kit']
    ast_dir, sd = work / 'ast', work / 'schema'
    ast_dir.mkdir(); sd.mkdir()
    sch = mutant_schema.schematize(texts, muts, cflags, 'check-gpu-chain.cpp', 'check-gpu-chain.cpp', ast_dir, sd, cache=cache)
    shutil.rmtree(ast_dir, ignore_errors=True)
    t_schema = time.monotonic() - t0
    compiled = cache.object('clang++', 'check-gpu-chain.cpp', [*cflags, '-include', 'chain_mutant.h'], sd, sd / 'chain.o')
    exe, sha = cache.binary('clang++', [('chain.o', compiled[1]), *c.objs], R.SAN, sd, sd / 'chain')
    # CHAIN_MUTANT=0 must be the real program, byte for byte, in every case
    plain = c.plain_out
    env0 = dict(c.env, CHAIN_MUTANT='0')

    def one0(case):
        status, stdout, stderr = cache.result(exe, sha, case, env0)
        return status, stdout.strip(), stderr[:3000]
    for case, (status, stdout, stderr), want in zip(cases, c.pool.map(one0, cases), plain):
        if status or stdout != want:
            raise SystemExit(f'FAIL check-gpu-chain: the mutant schema with CHAIN_MUTANT=0 differs from the real program in case {" ".join(case)}\n'
                             f'--- schema ---\n{stdout[:1500]}\n--- real ---\n{want[:1500]}\n{stderr}')
    t_guard = time.monotonic() - t0 - t_schema
    # The kill history only orders the cases (the last killer first); a mutant still counts as caught only by a case that really fails in this run,
    # so it is read and written with --no-cache too (it is not a cached result).
    try:
        history = json.loads(KILLERS.read_text())
    except (OSError, ValueError):
        history = {}

    def task(item):
        i, mutant = item
        n = i + 1
        killer = history.get(mutant_key(mutant))
        order = ([cases[names.index(killer)]] if killer in names else []) + [x for x in cases if ' '.join(x) != killer]
        with c.gate:
            if n in sch['schematized']:
                binary, env = (exe, sha), dict(c.env, CHAIN_MUTANT=str(n))
            else:
                binary, env = c.build(f'mutant{i}', mutant), c.env
            try:
                for case in order:
                    status, stdout, stderr = cache.result(binary[0], binary[1], case, env)
                    if status:
                        return ' '.join(case), why_of(stderr[:8000])
            finally:
                shutil.rmtree(work / f'mutant{i}', ignore_errors=True)
        return None
    todo = [(i, m) for i, m in enumerate(muts) if i in chosen]
    fb = sch['fallback']
    reasons = {}
    for i, _ in todo:
        if i + 1 in fb:
            r = re.sub(r'function \w+: ', 'function: ', fb[i + 1]); r = re.sub(r' \(.*', '', r)
            reasons[r] = reasons.get(r, 0) + 1
    nsch = sum(1 for i, _ in todo if i + 1 in sch['schematized'])
    print(f'ENGINE check-gpu-chain: {len(todo)} mutants: {nsch} schematized (one compile, CHAIN_MUTANT), {len(todo) - nsch} fallback (a compile each)')
    for r, k in sorted(reasons.items()):
        print(f'ENGINE fallback: {k} x {r}')
    sys.stdout.flush()
    uncaught, killed = [], {}
    for (i, mutant), res in zip(todo, c.pool.map(task, todo)):   # in list order
        if res is None:
            uncaught.append(mutant[0])
            print(f'mutant NOT caught ({mutant[0]})', flush=True)
            continue
        killed[mutant_key(mutant)] = res[0]
        print(f'mutant caught ({mutant[0]}): case {res[0]}; {res[1]}', flush=True)
    history.update(killed)
    KILLERS.parent.mkdir(parents=True, exist_ok=True)
    tmp = KILLERS.with_name(f'killers.{os.getpid()}.tmp')
    tmp.write_text(json.dumps(history, indent=0, sort_keys=True))
    os.replace(tmp, KILLERS)
    stats = dict(killers={mutant_key(m).split('|')[0]: killed.get(mutant_key(m)) for _, m in todo}, total=len(todo), schematized=nsch, fallback=len(todo) - nsch, seconds=time.monotonic() - t0, schema_s=t_schema, guard_s=t_guard)
    return uncaught, len(todo), stats


def old_phase(R, c):
    """Today's loop: every mutant compiled alone, every case run."""
    muts = R.MUTANTS
    chosen = set(range(len(muts))) if c.select is None else set(c.select)

    def mutate(item):
        i, mutant = item
        with c.gate:
            failed = c.modes(c.build(f'mutant{i}', mutant), faults=c.faults)[1]
            shutil.rmtree(c.work / f'mutant{i}')
        return failed
    t0 = time.monotonic()
    todo = [(i, m) for i, m in enumerate(muts) if i in chosen]
    uncaught = []
    for (i, mutant), failed in zip(todo, c.pool.map(mutate, todo)):   # map yields in list order
        if not failed:
            uncaught.append(mutant[0])
            print(f'mutant NOT caught ({mutant[0]})', flush=True)
            continue
        print(f'mutant caught ({mutant[0]}): modes {",".join(m for m, _ in failed)} fail; {why_of(failed[0][1])}', flush=True)
    return uncaught, len(todo), dict(total=len(todo), seconds=time.monotonic() - t0, killers={})


# ------------------------------------------------------------ as a program
def run_old_runner(R, opt):
    """A runner without the engine: its own main() for the real-program part (MUTANTS emptied), then our mutant phase."""
    began = time.monotonic()
    R.MUTANTS_ALL = R.MUTANTS
    R.MUTANTS = []
    argv = [sys.argv[0], '-j', str(opt.j)] + (['--no-cache'] if opt.no_cache else [])
    saved, sys.argv = sys.argv, argv
    buf = io.StringIO()
    try:
        with contextlib.redirect_stdout(buf):
            R.main()
    except SystemExit as e:
        sys.stdout.write(buf.getvalue())
        raise SystemExit(e.code)
    finally:
        sys.argv = saved
    lines = buf.getvalue().splitlines()
    print('\n'.join(l for l in lines if not l.startswith(('TIMING', 'PASS check-gpu-chain:'))), flush=True)
    R.MUTANTS = R.MUTANTS_ALL
    cache = chaincache.Cache(not opt.no_cache)
    with tempfile.TemporaryDirectory() as t, ThreadPoolExecutor(max_workers=opt.j) as pool:
        work = Path(t)
        c = prepare(R, work, cache, opt.j)
        c.gate, c.pool = R.Gate(opt.j), pool
        faults = None
        if opt.tier == 'fast':
            import testselect
            sel = testselect.select(R)
            print('\n'.join(sel.report))
            c.select, faults = sel.mutants, sel.faults
            c.faults = faults
        built = c.build('real')
        out, failed = c.modes(built, pool, faults)
        if failed:
            raise SystemExit(f'FAIL check-gpu-chain: mode {failed[0][0]}\n{failed[0][1][:6000]}')
        c.plain_out = out
        phase = old_phase if opt.engine == 'old' else new_phase
        uncaught, ran, stats = phase(R, c)
        if uncaught:
            raise SystemExit(f'FAIL check-gpu-chain: mutant not caught: {uncaught[0]}' + (f' (and {len(uncaught) - 1} more)' if len(uncaught) > 1 else ''))
        cache.evict()
        print(f'PASS check-gpu-chain: {len(R.MODES)} boot-arg values, {len(R.FAULTS) if faults is None else len(faults)} fault runs, {ran} mutants caught')
        print(f'TIMING check-gpu-chain: engine {opt.engine}, tier {opt.tier}, -j {opt.j}, total {time.monotonic() - began:.0f} s, mutant phase {stats["seconds"]:.0f} s'
              + (f' (schema {stats["schema_s"]:.0f} s, guard {stats["guard_s"]:.0f} s)' if 'schema_s' in stats else ''))
        print(f'TIMING check-gpu-chain: {cache.summary()}')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--src', default=str(HERE), help='the scripts/log folder of the runner to use (default: this one)')
    ap.add_argument('-j', type=int, default=4)
    ap.add_argument('--no-cache', action='store_true')
    ap.add_argument('--clear-cache', action='store_true')
    ap.add_argument('--wait-idle', action='store_true')
    ap.add_argument('--tier', choices=('full', 'fast'), default='full')
    ap.add_argument('--engine', choices=('new', 'old'), default='new')
    opt = ap.parse_args()
    R = load_runner(opt.src)
    if hasattr(R, 'post_checks'):   # this commit's runner: its main() calls the engine
        sys.argv = [str(Path(opt.src) / 'check-gpu-chain.py'), '-j', str(opt.j), '--tier', opt.tier, '--engine', opt.engine] + \
                   (['--no-cache'] if opt.no_cache else []) + (['--clear-cache'] if opt.clear_cache else []) + (['--wait-idle'] if opt.wait_idle else [])
        R.main()
        return
    os.nice(max(0, 19 - os.nice(0)))
    subprocess.run(['ionice', '-c3', '-p', str(os.getpid())], check=False)
    chainlock.admit(opt.no_cache, opt.wait_idle, 'chain_engine')
    if opt.clear_cache:
        chaincache.Cache(True).clear()
    run_old_runner(R, opt)


if __name__ == '__main__':
    main()
