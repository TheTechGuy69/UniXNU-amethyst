#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Before an archive build (owner 2027-01-01): would it compile and link? In under a minute instead of after 15.
Every kernel source of the archive, the touch archive, the boot log and the display is compiled: all of them, so "what includes the changed file" cannot be got
wrong. With the exact commands of the last good build (commands.jsonl, the display's *-compile-command.json), into a temporary folder; nothing of the build is
written. Then the symbols, as the builder and the linker do it:
  missing     a symbol nobody defines: not the new objects, not the kernel, or only an object whose new version lost it
  unexpected  an import that is not in the builder's own lists (build-gpu-g7d3.py IMPORTS and IMAGE_DEFINED, read with the build's switches)
  initializer a static initializer where the builder allows none
  twice       a symbol two objects define
Driver: run-archive.py (--pinned) takes the pinned tree and stops when it is missing or is not the pinned commit. By hand the driver folder's files are taken,
so a mistake is found before the commit.
Not covered: source proofs, host tests, a flag the builder scripts add today (the record is the last good build's). Those stay the big build's. When the builder
scripts name other source files than then, symbols cannot be judged: compile errors still stop, the rest is the big build's (exit 2).
usage: preflight.py [--pinned] [--builder build-gpu-g9a.py] [-j N]     exit 0 = go, 1 = stop, 2 = cannot tell everything (the big build checks it all itself)"""
import argparse, json, os, re, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent; DEV = KIT.parents[1]; PROJECT = KIT.parents[2]
SRC = PROJECT / '.scratch/gpu-src'; DRIVER = DEV / 'drivers/Adreno740'; PIN = KIT / 'gpu-g9a-pin.txt'
TREE = PROJECT / 'UniXNU/out/amethyst/ipados-17.7.11-21H461/amethyst/tree'; DISPLAY = TREE / 'build/native-legacy-display'
STORE = PROJECT / '.scratch/preflight'          # the last good build's commands and symbols; run-archive.py keeps them (save)
ARCHIVES = ('gpu-w3-build/libAmethystGpuW3.a', 'touch-build-w4/libAmethystTouch.a', 'BootLog.o', 'BootLogStandins.o', 'AmethystCpuIdle.o', 'BootLogMonitor.o', 'BootCrashExport.o')
DRIVER_IN = re.compile(re.escape(str(SRC)) + r'/NativeAdreno-[0-9a-f]{7}(?=/|$)')
stem = lambda p: Path(p).name.split('.')[0]


def nm(path):
    """{member stem: (defined globals, undefined that must be found, weakly defined, weakly wanted, private to the file)} of an object or an archive."""
    p = subprocess.run(['llvm-nm', '-m', str(path)], capture_output=True, text=True)
    if p.returncode: raise SystemExit(f'preflight: llvm-nm cannot read {path}: {p.stderr[:300]}')
    out, who = {}, stem(path); out[who] = (set(), set(), set(), set(), set())
    for l in p.stdout.splitlines():
        m = re.match(r'^(?:.*\()?([^()\s]+\.o)\)?:$', l)
        if m: who = stem(m[1]); out.setdefault(who, (set(), set(), set(), set(), set())); continue
        m = re.match(r'^\s*(?:[0-9a-f]+ )?\((.*?)\) (.*?)(\S+)(?: \(.*\))?$', l)
        if not m: continue
        where, kind, name = m[1], m[2], m[3]
        if where == 'undefined':
            out[who][3 if 'weak' in kind else 1].add(name)
        elif 'external' in kind and not kind.startswith('non-external'): out[who][2 if 'weak' in kind else 0].add(name)
        else: out[who][4].add(name)
    return out


def kernel_symbols():
    """As build-gpu-g7d3.py reads them."""
    k = TREE.parent / 'kernel/kernel.macho'
    out = set()
    for l in subprocess.run(['llvm-nm', '-m', str(k)], capture_output=True, text=True, check=True).stdout.splitlines():
        m = re.match(r'^[0-9a-f]+ \(.*?\) (?:weak )?(?:external|non-external \(was a private external\)) (\S+)', l)
        if m: out.add(m[1])
    if len(out) < 10000: raise SystemExit(f'preflight: only {len(out)} symbols in {k}')
    return out


def builder_lists(env):
    """(IMPORTS, IMAGE_DEFINED) as the archive builder sets them with these switches: its own text, without its last line, the call of main()."""
    text = (KIT / 'build-gpu-g7d3.py').read_text().rstrip()
    if not text.endswith('\nmain()'): raise SystemExit('preflight: build-gpu-g7d3.py does not end with main()')
    code = text[:-len('main()')] + '\nimport json as _j, sys as _s\n_s.stdout.write("\\n@@" + _j.dumps([sorted(IMPORTS), sorted(IMAGE_DEFINED)]))\n'
    clean = {k: v for k, v in os.environ.items() if not k.startswith('AMETHYST_')}
    p = subprocess.run([sys.executable, '-c', f'__file__ = {str(KIT / "build-gpu-g7d3.py")!r}\nexec(compile(open(0).read(), __file__, "exec"))'], input=code, capture_output=True, text=True, env={**clean, **env}, cwd=KIT)
    if p.returncode or '\n@@' not in p.stdout: raise SystemExit(f'preflight: the builder\'s import lists cannot be read: {p.stderr[-500:]}')
    a, b = json.loads(p.stdout.split('\n@@')[1]); return set(a), set(b)


def named():
    """The source files the builder scripts name."""
    return sorted({m for f in KIT.glob('build-*.py') for m in re.findall(r'[\w.+-]+\.(?:cpp|cc|c|mm|s|S)\b', f.read_text())})


def save(builder):
    """After a build in which everything passed (run-archive.py): its commands, and who defined what. In one move."""
    STORE.mkdir(parents=True, exist_ok=True); cmds = [json.loads(l) for l in (KIT / 'gpu-w3-build/commands.jsonl').read_text().splitlines()]
    have = {}
    for a in ARCHIVES: have.update({m: sorted(d | w) for m, (d, _, w, *_) in nm(KIT / a).items()})
    tmp = STORE / 'record.new'; tmp.write_text(json.dumps(dict(builder=Path(builder).name, commands=cmds, defined=have, named=named()))); tmp.replace(STORE / 'record.json')


def driver(pinned):
    """(folder to compile, a line that names it)."""
    pin = PIN.read_text().strip(); tree = SRC / f'NativeAdreno-{pin[:7]}'
    head = subprocess.run(['git', '-C', str(DRIVER), 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
    if pinned:
        if not tree.is_dir(): raise SystemExit(f'preflight: STOP: no tree {tree.name} for the pinned driver {pin[:7]}')
        listed = subprocess.run(['git', '-C', str(DRIVER), 'ls-tree', '-r', '-z', pin], capture_output=True, text=True)
        if listed.returncode: raise SystemExit(f'preflight: STOP: the driver repo has no commit {pin[:7]}')
        want = {e.split('\t')[1]: e.split()[2] for e in listed.stdout.split('\0') if e}; names = sorted(want)
        gone = [n for n in names if not (tree / n).is_file()]
        got = [] if gone else subprocess.run(['git', '-C', str(DRIVER), 'hash-object', '--no-filters', '--stdin-paths'], input='\n'.join(str(tree / n) for n in names), capture_output=True, text=True, check=True).stdout.split()
        bad = gone or [n for n, h in zip(names, got) if h != want[n]]
        if bad: raise SystemExit(f'preflight: STOP: {tree.name} is not commit {pin[:7]}: {", ".join(bad[:5])}')
        return tree, f'pinned driver {pin[:7]}' + ('' if head == pin else f' (NOTE: the driver folder is on {head[:7]})')
    return DRIVER, f'driver folder {head[:7]}' + (' + changes' if subprocess.run(['git', '-C', str(DRIVER), 'status', '--porcelain'], capture_output=True, text=True).stdout else '') + ('' if head == pin else f', the pin says {pin[:7]}')


def commands(record, tree):
    """[(name, argv without its output, cwd, group)]"""
    out = []
    for c in record['commands']:
        out.append((Path(c['src']).name, [DRIVER_IN.sub(str(tree), a) for a in c['argv']], c['cwd'], Path(c['obj']).name))
    xnu = json.loads((TREE / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))
    fork = str(TREE / 'drivers/NativeMobileDisplay')
    for f in sorted(DISPLAY.glob('*-compile-command.json')):
        argv = [a.replace(fork, str(DEV / 'drivers/NativeMobileDisplay')) for a in json.loads(f.read_text())]
        out.append((f.name[:-len('-compile-command.json')], argv, xnu['directory'], 'display'))
    return out


def check(record, tree, tmp, jobs=8, overlay=None, symbols=True):
    """(the list of problems, how many files). symbols=False: only whether they compile. overlay: {real file: text} for the tests, as if the file had that text."""
    extra = []
    if overlay:
        roots = []
        for n, (real, text) in enumerate(overlay.items()): (tmp / f'o{n}').write_text(text); roots.append({'name': str(real), 'type': 'file', 'external-contents': str(tmp / f'o{n}')})
        (tmp / 'vfs.yaml').write_text(json.dumps({'version': 0, 'use-external-names': False, 'roots': roots})); extra = ['-ivfsoverlay', str(tmp / 'vfs.yaml')]
    todo = commands(record, tree)

    def one(x):
        n, (name, argv, cwd, group) = x; o = tmp / f'{n}'; o.mkdir(); obj = o / f'{stem(name)}.o'; argv = list(argv)
        argv[argv.index('-o') + 1] = str(obj)
        p = subprocess.run([*argv, *extra], cwd=cwd, capture_output=True, text=True)
        if p.returncode: return name, group, None, [l for l in (p.stderr + p.stdout).splitlines() if 'error' in l][:4] or [(p.stderr + p.stdout)[-400:]]
        return name, group, nm(obj)[stem(name)], b'__mod_init_func' in subprocess.run(['llvm-objdump', '-h', str(obj)], capture_output=True).stdout
    with ThreadPoolExecutor(jobs) as p: res = list(p.map(one, enumerate(todo)))
    bad = [f'{name} does not compile: ' + '\n    '.join(why) for name, _, sym, why in res if sym is None]
    if bad or not symbols: return bad, len(todo)
    lib = DISPLAY / 'libNativeLegacyDisplay.late.a'; last = {m: set(v) for m, v in record['defined'].items()}
    if lib.exists():
        for m, (d, _, w, *_) in nm(lib).items(): last.setdefault(m, set()).update(d | w)
    kernel = kernel_symbols(); defined = {}; weak = set()
    for name, _, (d, _, w, _, private), _ in res:
        d |= private & last.get(stem(name), set())          # the builders make these names public after compiling (objcopy): static initializers, board_gpu_context
        weak |= w
        for s in d:
            if s in defined: bad.append(f'defined twice: {s} in {defined[s]} and {name}')
            defined[s] = name
    new = set(defined) | weak; again = {stem(n) for n, *_ in res}
    old = {s for m, names in last.items() if m in again for s in names}
    there = new | (kernel - old)
    if (DISPLAY / 'original-bindings.o').exists(): there |= nm(DISPLAY / 'original-bindings.o')['original-bindings'][0]
    for name, _, (_, u, *_), _ in res:
        gone = sorted(u - there)
        if gone: bad.append(f'missing symbols in {name}: {", ".join(gone[:6])}' + (f' and {len(gone) - 6} more' if len(gone) > 6 else ''))
    gpu = [r for r, c in zip(res, todo) if '/gpu-w3-build/' in next((x['obj'] for x in record['commands'] if Path(x['obj']).name == c[3]), '')]
    env = next((c['env'] for c in record['commands'] if c.get('env') and '/gpu-w3-build/' in c['obj']), None)
    if env is None: bad.append('the record has no switches: run one full build')
    else:
        imports, image = builder_lists(env); own = set().union(*(s[0] | s[2] for _, _, s, _ in gpu))
        for name, _, (_, u, _, soft, _), _ in gpu:
            more = sorted((u | soft) - own - imports - image - {s for m, v in record['defined'].items() if 'Binding' in m for s in v})
            if more: bad.append(f'imports the builder does not expect in {name}: {", ".join(more[:6])} (gpu-g7d3-imports.txt or IMAGE_DEFINED)')
    for name, group, _, init in res:
        if init and group != 'display' and not group.endswith('.full.o'): bad.append(f'{name}: a static initializer, the builder allows none here')
    return bad, len(todo)


def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--pinned', action='store_true'); ap.add_argument('--builder'); ap.add_argument('-j', type=int, default=8); opt = ap.parse_args(); t = time.monotonic()
    if not (STORE / 'record.json').exists(): print('PREFLIGHT: no record of a good build yet, cannot tell. The big build checks everything itself and leaves the record.'); return 2
    record = json.loads((STORE / 'record.json').read_text())
    if opt.builder and Path(opt.builder).name != record['builder']: print(f'PREFLIGHT: the record is of {record["builder"]}, not of {Path(opt.builder).name}: cannot tell.'); return 2
    tree, who = driver(opt.pinned); other = sorted(set(named()) ^ set(record['named']))
    with tempfile.TemporaryDirectory(prefix='preflight-', dir=os.environ.get('AMETHYST_SCRATCH')) as d: bad, n = check(record, tree, Path(d), opt.j, symbols=not other)
    if bad: print(f'PREFLIGHT FAILED, {who}, {len(bad)} problems, {time.monotonic() - t:.0f} s:\n  ' + '\n  '.join(bad[:20]), flush=True); return 1
    if other: print(f'PREFLIGHT: {who}; {n} kernel files compile; symbols NOT judged, the builder scripts name other source files than the last good build: {", ".join(other[:6])}; {time.monotonic() - t:.0f} s', flush=True); return 2
    print(f'PASS preflight: {who}; {n} kernel files compile, no symbol missing, twice or unexpected; {time.monotonic() - t:.0f} s', flush=True); return 0


if __name__ == '__main__': sys.exit(main())
