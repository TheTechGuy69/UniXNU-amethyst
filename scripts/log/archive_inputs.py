#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""What the archive job's outputs are made of (owner 2026-12-30), so an unchanged archive is reused and a changed one never.

The job makes THREE things an image links: the GPU archive, the touch/Wi-Fi archive and the log objects (OUTPUTS). Reusing only the first would link old log code.
Two kinds of input:
  made  goes into the outputs. Every file the compiler really reads (asked again with -M each time, so a new header that hides another one is seen too), the driver
        and kit trees, the Wi-Fi module's sources, the XNU commit with every kernel patch, the exact compiler commands, the AMETHYST_* switches, the compiler and
        archive tools, the builder scripts, pins and import lists.
  read  only tests read it (the display driver, test sources ...). A change leaves the outputs as they are, but its tests must run again: gate (unixnu_build.py gate).
same = reuse; different = rebuild and say what changed; cannot tell = rebuild. The record exists only after a run in which every check passed (run-archive.py)."""
import hashlib, json, os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

KIT = Path(__file__).resolve().parent; DEV = KIT.parents[1]; PROJECT = KIT.parents[2]; UNI = PROJECT / 'UniXNU'
SRC = PROJECT / '.scratch/gpu-src'; WORK = UNI / 'out/amethyst/ipados-17.7.11-21H461/amethyst'
OUTPUTS = ['gpu-w3-build/libAmethystGpuW3.a', 'touch-build-w4/libAmethystTouch.a', 'BootLog.o', 'BootLogStandins.o', 'AmethystCpuIdle.o', 'BootLogMonitor.o', 'BootCrashExport.o']
RECORD = KIT / 'gpu-w3-build/inputs.json'; COMMANDS = KIT / 'gpu-w3-build/commands.jsonl'
NOT_GOOD = RECORD.with_name('NOT-GOOD.txt')   # run-archive.py: there from the start of a run until it passed
VERSION = 1
MADE_SCRIPTS = ('build-', 'compile-', 'gpu-', 'run-archive', 'archive_inputs')   # builders, pins, import lists: they decide what is compiled and how
TEXT = ('.md',)                                                                  # no test and no builder needs them; ERROR-CODES.md has its own check
NOT_READ = ('scripts/stages.toml', 'scripts/unixnu_build.py', 'scripts/test_unixnu_build.py', 'configs/', 'docs/', 'assets/', '.github/')


class CannotTell(Exception): pass


def sha(path):
    try: return hashlib.sha256(Path(path).read_bytes()).hexdigest()
    except OSError as e: raise CannotTell(f'cannot read {path}: {e.strerror}')


def git_files(repo, *paths):
    p = subprocess.run(['git', '-C', str(repo), 'ls-files', '-co', '--exclude-standard', '-z', '--', *paths], capture_output=True, text=True)
    if p.returncode: raise CannotTell(f'git cannot list {repo}')
    return [Path(repo) / f for f in p.stdout.split('\0') if f and (Path(repo) / f).is_file()]


def tree(path, skip=()):
    if not Path(path).is_dir(): raise CannotTell(f'no folder {path}')
    return [p for p in sorted(Path(path).rglob('*')) if p.is_file() and not {'.git', '__pycache__', *skip} & set(p.parts)]


def tools():
    """The real programs behind the names, and the wrappers that add flags."""
    import shutil
    top = Path(os.environ.get('UNIXNU_TOOLCHAIN', '/opt/unixnu-linux')); out = [top / 'llvm/bin/clang', top / 'CommandLineTools/usr/bin/clang', top / 'CommandLineTools/usr/bin/clang++']
    for name in ('xcrun', 'llvm-ar', 'llvm-objcopy', 'llvm-nm', 'llvm-objdump', 'clang', 'cc', 'c++'):
        at = shutil.which(name)
        if not at: raise CannotTell(f'no {name}')
        out.append(Path(at).resolve())
    return out


def compiler_reads(commands):
    """Every file each recorded compile reads today. A command that no longer works = cannot tell."""
    def one(c):
        argv, skip = [], False
        for a in c['argv']:
            if skip: skip = False; continue
            if a == '-o': skip = True; continue
            if a in ('-c', '-MD', '-MMD', '-MP'): continue
            argv.append(a)
        p = subprocess.run([*argv, '-M', '-MT', 'x'], cwd=c['cwd'], capture_output=True, text=True)
        if p.returncode or not p.stdout.startswith('x:'): raise CannotTell(f'the compiler cannot list what {Path(c["src"]).name} reads')
        words = p.stdout[2:].replace('\\\n', ' ').replace('\\ ', '\0').split()
        return {(Path(c['cwd']) / w.replace('\0', ' ')).resolve() for w in words}
    if not commands: raise CannotTell('no recorded compiler commands')
    with ThreadPoolExecutor(8) as p: return sorted(set().union(*p.map(one, commands)))


def short(p):
    p = str(p)
    for a, b in ((str(DEV) + '/', 'kit:'), (str(UNI) + '/', 'unixnu:'), (str(PROJECT) + '/', 'project:'), (str(Path.home()) + '/', '~/')):
        if p.startswith(a): return b + p[len(a):]
    return p


def now(builder, commands, digest=sha, reads=compiler_reads, env=None, started=None):
    """{'made': {name: hash}, 'read': {name: hash}} of this moment."""
    env = os.environ if env is None else env; text = Path(builder).read_text(); pin = next(((KIT / f).read_text().strip() for mark, f in (('AMETHYST_G9A', 'gpu-g9a-pin.txt'), ('GR2F', 'gpu-gr2f-pin.txt')) if mark in text), None)
    if not pin: raise CannotTell(f'{Path(builder).name} does not say which driver pin it uses')
    made, read = set(), set()
    for t in (SRC / f'NativeAdreno-{pin[:7]}', SRC / 'ArmSmmu4K', PROJECT / '.scratch/sm7635-reference/kits/Sm7635Platform', PROJECT / '.scratch/gmu-gen/build/sheng-gmu',
              DEV / 'kits/AdrenoFirmware', UNI / 'kits/AdrenoPM4', UNI / 'drivers/QcomGeniSpi'): made |= set(tree(t))
    made |= set(tree(DEV / 'vendor/asteroids-wifi', ('build', 'out')))
    made |= {p.resolve() for p in tools()} | set(reads(commands))
    made.add(WORK / 'tree/build/xnu-prelink/native-owner-mobile-graphics-candidate.macho')   # Apple's IOGPUFamily addresses for AmethystAccelBindings.o
    made |= set(git_files(DEV, 'patches')) | set(git_files(UNI, 'patches'))
    for p in git_files(DEV):
        r = str(p.relative_to(DEV))
        if p in made or r.endswith(TEXT) or r.startswith(NOT_READ): continue
        (made if p.parent == KIT and p.name.startswith(MADE_SCRIPTS) else read).add(p)
    read |= {p for t in (UNI / 'scripts', UNI / 'kits', UNI / 'drivers', DEV / 'drivers/ShengUfs', DEV / 'drivers/ArmDTPlatform') for p in tree(t, ('build',)) if not str(p).endswith(TEXT)}
    made |= {UNI / 'kits/XnuPrelink/native_prelink.py'}; read -= made
    names = sorted(made | read, key=str)
    late = [short(p) for p in names if started and p.stat().st_mtime > started]
    if late: raise CannotTell(f'changed while the build ran: {", ".join(late[:5])}')
    with ThreadPoolExecutor(8) as p: h = dict(zip(names, p.map(digest, names)))
    out = {'made': {short(p): h[p] for p in made}, 'read': {short(p): h[p] for p in read}}
    # Not files: the commands with their flags, the switches, the builder, the XNU commit and its patch list
    text = lambda x: hashlib.sha256(json.dumps(x, sort_keys=True).encode()).hexdigest()
    for c in commands: out['made'][f'command and flags: {Path(c["src"]).name} -> {Path(c["obj"]).name}'] = text([c['argv'], c['cwd']])
    out['made']['switches (AMETHYST_*)'] = text({k: v for k, v in env.items() if k.startswith('AMETHYST_') and k not in ('AMETHYST_LANE', 'AMETHYST_COMMANDS', 'AMETHYST_SCRATCH')})
    out['made']['builder'] = text(Path(builder).name)
    x = json.loads((WORK / 'xnu-inputs.json').read_text()); out['made']['XNU commit'] = text(x['commit'])
    return out


def outputs(kit=KIT): return {o: sha(Path(kit) / o) for o in OUTPUTS}


def save(builder, started):
    """After a run in which everything passed. In one move, so half a record never exists."""
    commands = [json.loads(l) for l in COMMANDS.read_text().splitlines()]
    d = dict(version=VERSION, passed=True, builder=Path(builder).name, commands=commands, outputs=outputs(), **now(builder, commands, started=started))
    tmp = RECORD.with_suffix('.new'); tmp.write_text(json.dumps(d, indent=0, sort_keys=True)); tmp.replace(RECORD); return d


def compare(old, new):
    """Lines that say what is different."""
    return [f'{"changed" if n in old and n in new else "new" if n in new else "gone"}: {n}' for n in sorted(set(old) | set(new)) if old.get(n) != new.get(n)]


def decide(builder, record=RECORD, current=None, out=None):
    """('reuse', tests' files that changed) or ('rebuild', why)."""
    try:
        if Path(record).with_name(NOT_GOOD.name).exists(): raise CannotTell('NOT-GOOD.txt: the last run did not finish or a check failed')
        d = json.loads(Path(record).read_text())
        if d.get('version') != VERSION or d.get('passed') is not True: raise CannotTell('the record is not of a run that passed')
        if d['builder'] != Path(builder).name: return 'rebuild', [f'other builder: {d["builder"]} before']
        cur = current(d) if current else now(builder, d['commands']); have = out() if out else outputs()
        why = compare(d['made'], cur['made']) + [f'the output on disk is not the recorded one: {o}' for o in OUTPUTS if have.get(o) != d['outputs'].get(o)]
        return ('rebuild', why) if why else ('reuse', compare(d['read'], cur['read']))
    except CannotTell as e: return 'rebuild', [f'cannot tell: {e}']
    except (OSError, ValueError, KeyError, TypeError) as e: return 'rebuild', [f'cannot tell: no usable record ({type(e).__name__})']


if __name__ == '__main__':
    if len(sys.argv) != 2: raise SystemExit('usage: archive_inputs.py <builder.py>   (says reuse or rebuild, changes nothing)')
    what, why = decide(KIT / Path(sys.argv[1]).name); print(what); print('\n'.join(why))
