#!/usr/bin/env python3
"""The Metal bridge's three AIR test fixtures without an LLVM on the Mac (PLAN-min-boots.md 16; gpu-addon.yml).

UniXNU's scripts/build-adreno-metal-bridge.py calls llvm-as for three small .ll files and for nothing else. Homebrew has no ready LLVM for
Intel Macs any more, so the Linux job assembles them with LLVM's own release and the Mac job gets the finished files. Every file is pinned here:
the sources, and the results, which are byte for byte the ones inside the add-on of 2026-12-20 (its LLVM was 23.1.7 too).

  bridge_fixtures.py make UNIXNU LLVM_AS OUT   Linux: assemble the three sources of the UniXNU checkout, check them, write OUT/NAME.air
  bridge_fixtures.py install FIXTURES BIN      Mac: check the files, put an `llvm-as` into BIN that only hands them out
  bridge_fixtures.py limit UNIXNU SECONDS      raise the bridge build's own time limit (30 minutes, too short for an Intel Mac)"""
import hashlib, os, shlex, subprocess, sys
from pathlib import Path

M2V = '.cache/gpu-reference/metal2vulkan/crates/metal2vulkan-validation/fixtures/public/'
# LLVM text keeps the path it was assembled from. This is the Mac job's checkout, so the Linux job assembles there too.
MAC_ROOT = '/Users/runner/work/UniXNU-amethyst/UniXNU-amethyst/unixnu'
# LLVM's own builds write their commit into a file's symbol table, Homebrew's only the version: this makes them write the same.
PRODUCER = '23.1.7'
# source in the UniXNU checkout: (sha256 of the source, name, sha256 of the assembled file)
FIXTURES = {
    M2V + 'examples/runtime_examples.ll':
        ('186eea4a11433b2c5be5fd4e540199ef647b631d2280be07ea56937761de6679', 'runtime_examples.air',
         'f3095db5c1077a87e8edb8702724a7cf0f407aa350d4916d10b1eaf2f0a22fa5'),
    M2V + 'kernel_function_constant_gate_fold.ll':
        ('8d84afb027a2b3a6b9f7c0ce2d6603bcc0871fb9e6e065466eae6ca87208c6b2', 'function_constant.air',
         '193d6bb95b8013dcc690b83c9afbad265ae642eecb85661c8007b6dbf8f3c518'),
    'drivers/AdrenoMetal/shaders/scanout_convert.ll':
        ('a7d2660ec3b3e0f88db02e1942f9b30f2df710020188d6f03d7b5cb0fb0df446', 'scanout_convert.air',
         'b09a7ee5791417eef45c92ae9150131d2df9e387b726d1d43166873ba0a62718'),
}
LIMIT = "stderr=subprocess.STDOUT, timeout=%d)"


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def need(path, want, what):
    if sha(path) != want:
        sys.exit(f'{what} differs from its pin: {path} {sha(path)}, expected {want}')


def make(unixnu, llvm_as, out):
    unixnu, out = Path(unixnu), Path(out)
    out.mkdir(parents=True, exist_ok=True)
    for source, (source_sha, name, air_sha) in FIXTURES.items():
        need(unixnu / source, source_sha, 'Fixture source')
        subprocess.run([llvm_as, '-o', out / name, unixnu / source], check=True, env=dict(os.environ, LLVM_OVERRIDE_PRODUCER=PRODUCER))
        need(out / name, air_sha, 'Assembled fixture')
        print('PASS', name, (out / name).stat().st_size, 'bytes', air_sha)


def install(fixtures, bin_dir):
    fixtures, bin_dir = Path(fixtures).resolve(), Path(bin_dir)
    for _, name, air_sha in FIXTURES.values():
        need(fixtures / name, air_sha, 'Fixture')
    bin_dir.mkdir(parents=True, exist_ok=True)
    tool = bin_dir / 'llvm-as'
    tool.write_text('#!/bin/sh\nexec %s %s hand-out %s "$@"\n' % tuple(shlex.quote(str(p)) for p in (sys.executable, Path(__file__).resolve(), fixtures)))
    tool.chmod(0o755)
    print('PASS', len(FIXTURES), 'fixtures checked;', tool, 'hands them out')


def hand_out(fixtures, *args):
    if len(args) != 3 or args[0] != '-o':
        sys.exit('this llvm-as only knows: -o OUTPUT SOURCE')
    known = {source_sha: (name, air_sha) for source_sha, name, air_sha in FIXTURES.values()}
    if sha(args[2]) not in known:
        sys.exit(f'this llvm-as has no finished file for {args[2]}')
    name, air_sha = known[sha(args[2])]
    need(Path(fixtures) / name, air_sha, 'Fixture')
    Path(args[1]).write_bytes((Path(fixtures) / name).read_bytes())


def limit(unixnu, seconds):
    script = Path(unixnu) / 'scripts/build-adreno-metal-bridge.py'
    text = script.read_text()
    if text.count(LIMIT % 1800) != 1:
        sys.exit(f'{script}: the 30 minute limit is not where it was')
    script.write_text(text.replace(LIMIT % 1800, LIMIT % int(seconds)))
    print('PASS bridge build limit', int(seconds), 'seconds')


if __name__ == '__main__':
    commands = {'make': (make, 3), 'install': (install, 2), 'hand-out': (hand_out, 4), 'limit': (limit, 2)}
    if len(sys.argv) < 2 or sys.argv[1] not in commands:
        sys.exit(__doc__)
    run, count = commands[sys.argv[1]]
    if len(sys.argv) - 2 != count:
        sys.exit(__doc__)
    run(*sys.argv[2:])
