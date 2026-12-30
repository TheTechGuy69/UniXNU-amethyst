#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""PC check of patches/nativemetal (PLAN-gpu-G9.md 13.4): they apply to the pinned NativeMetal, the decisions are right (host test, planted
bugs), the Rust tests pass with and without the feature ipados17, and the part that only Apple systems compile type-checks (compiled here as if
Linux were one). What it cannot do: compile the Objective-C++ file, which needs Apple's SDK (the CI's compile job).

  check-nativemetal.py [--source CLONE] [--quick]     CLONE: a NativeMetal clone that has the pinned commit (default ~/unixnu/g9-0/NativeMetal)"""
import argparse, os, re, subprocess, sys, tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
sys.path.insert(0, str(KIT.parent))
import nativemetal_source as src

ap = argparse.ArgumentParser(); ap.add_argument('--source', type=Path, default=Path.home() / 'unixnu/g9-0/NativeMetal'); ap.add_argument('--quick', action='store_true')
args = ap.parse_args()
failed = []


def say(ok, what):
    print(('PASS ' if ok else 'FAIL ') + what, flush=True)
    if not ok: failed.append(what)


def run(cmd, **kw): return subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)


board = (KIT / 'AmethystGpuPlugin.h').read_text()
names = {k: re.search(rf'#define {k} "([^"]+)"', board)[1] for k in ('AGN_BUNDLE', 'AGN_CLASS')}
say(names == {'AGN_BUNDLE': src.BUNDLE, 'AGN_CLASS': src.CLASS}, f'names: the kernel tells {names["AGN_BUNDLE"]} / {names["AGN_CLASS"]}, the CI builds the same')

with tempfile.TemporaryDirectory() as tmp:
    tree = Path(tmp) / 'nm'
    src.export(args.source, tree)
    objc = tree / 'objc/NativeAdrenoMetalV2'

    def answers(folder, on, strict=True):
        exe = Path(tmp) / 'answers'
        r = run(['clang++', '-std=c++20', *(['-Wall', '-Wextra', '-Werror'] if strict else ['-w']), '-fsanitize=undefined', '-fno-sanitize-recover=all', *(['-DNM_V2_IPADOS17'] if on else []),
                 f'-DWANT_CLASS="{names["AGN_CLASS"]}"', f'-DWANT_BUNDLE="{names["AGN_BUNDLE"]}"', '-I', folder, KIT / 'check-nativemetal-answers.cpp', '-o', exe])
        return run([exe]) if not r.returncode else r
    for on in (True, False):
        r = answers(objc, on); say(r.returncode == 0, f'answers, {"iPadOS 17" if on else "default"} build' + ('' if not r.returncode else ': ' + (r.stdout + r.stderr)[:600]))
    caught = 0
    MUTANTS = [('NMV2ScanoutAnswer.h', 'if (!goesOn_ || ', 'if (', 0), ('NMV2ScanoutAnswer.h', 'status == kUnsupported || ', '', 1), ('NMV2ScanoutAnswer.h', ' || status == kDeadPort', '', 1),
               ('NMV2ScanoutAnswer.h', 'if (refusedMs_ >= kMostRefusedMs) return false;', '', 1), ('NMV2ScanoutAnswer.h', 'refusedMs_ = 0;\n            return true;', 'return true;', 1),
               ('NMV2ScanoutAnswer.h', 'nextPauseMs_ = kFirstPauseMs;\n', '\n', 1), ('NMV2ScanoutAnswer.h', '*pauseMs = nextPauseMs_;', '*pauseMs = 0;', 1),
               ('NMV2IPadOS17.h', 'return !(ipados17 && ', 'return !(', 1), ('NMV2IPadOS17.h', '"backboardd") == 0', '"backboardd") != 0', 1),
               ('NMV2IPadOS17.h', '#define NM_V2_PUBLISH_MARKER "NativeMetal.publish"', '#define NM_V2_PUBLISH_MARKER "NativeAdrenoMetal.publish"', 1),
               ('NMV2IPadOS17.h', '#define NativeAdrenoMetalDevice NativeMetalDevice\n', '', 1)]
    for name, old, new, on in MUTANTS:
        mut = Path(tmp) / 'mut'; mut.mkdir(exist_ok=True)
        for f in ('NMV2ScanoutAnswer.h', 'NMV2IPadOS17.h'):
            text = (objc / f).read_text()
            if f == name:
                if text.count(old) != 1: say(False, f'planted bug does not fit: {old[:50]!r}'); continue
                text = text.replace(old, new)
            (mut / f).write_text(text)
        r = answers(mut, bool(on), False)
        if r.returncode and 'FAIL line' in r.stdout: caught += 1   # it compiled, ran and said so
        else: print('  NOT caught:', name, repr(old[:60]))
    say(caught == len(MUTANTS), f'planted bugs caught {caught} of {len(MUTANTS)}')

    # The spots only the Mac compiles: that each patch really reached them.
    mm = (objc / 'NativeAdrenoMetalV2.mm').read_text(); server = (objc / 'NMV2ScanoutServer.h').read_text(); shape = (objc / 'NMV2SpringBoardShape.h').read_text()
    say('"NativeAdrenoMetalDevice"' not in mm and '@"NativeAdrenoMetal.publish"' not in mm and mm.index('#include "NMV2IPadOS17.h"') < mm.index('@interface NativeAdrenoMetalDevice'),
        'names: no old name left in a string of the plugin')
    say(mm.count('NM_V2_IOS27_HOOKS') == 4 and 'installAtLoad(void) {\n    if (!NM_V2_IOS27_HOOKS) return;' in shape, 'iOS 27 hooks: five switches (Photos, video, WebGL, SpringBoard twice)')
    say(server.count('goOn(') == 4 and 'AnswerRule rule_{true};' in server, 'hand-off thread: asks the rule after every wait and completion')

    if not args.quick:
        env = dict(os.environ, CARGO_TARGET_DIR=str(Path(tmp) / 'target'), CARGO_BUILD_JOBS='6', CARGO_NET_OFFLINE='true')
        def cargo(where, *a): return run(['nice', '-n', '19', 'cargo', *a], cwd=where, env=env)
        for feature in ([], ['--features', 'ipados17']):
            r = cargo(tree, 'test', '-q', '-p', 'backend-xnu-adreno', '-p', 'metal-plan', *([] if not feature else ['--features', 'backend-xnu-adreno/ipados17']))
            n = sum(int(x) for x in re.findall(r'(\d+) passed', r.stdout)); say(r.returncode == 0 and n > 0, f'Rust tests {"iPadOS 17" if feature else "default"}: {n} passed' + ('' if not r.returncode else (r.stdout + r.stderr)[-1500:]))
        # Apple-only Rust, type-checked here: the same tree with Linux in the place of iOS and without the framework link lines.
        fake = Path(tmp) / 'fake'; subprocess.run(['cp', '-r', tree, fake], check=True)
        for f in fake.glob('rust/*/src/*.rs'):
            t = f.read_text(); t2 = re.sub(r'#\[link\(name = "[A-Za-z]+", kind = "framework"\)\]\n', '', t.replace('target_os = "ios"', 'target_os = "linux"')); f.write_text(t2)
        r = cargo(fake, 'check', '-q', '-p', 'native-metal-v2-ffi', '--features', 'ipados17')
        say(r.returncode == 0, 'Apple-only Rust type-checks' + ('' if not r.returncode else ': ' + r.stderr[:3000]))
        broken = fake / 'rust/backend-xnu-adreno/src/transport.rs'; broken.write_text(broken.read_text().replace('*out_len_ptr = out_cap;', '*out_len_ptr = "x";', 1))
        say(cargo(fake, 'check', '-q', '-p', 'native-metal-v2-ffi', '--features', 'ipados17').returncode != 0, 'control: a planted type error in that part is seen')
print('check-nativemetal:', 'FAIL' if failed else 'PASS')
sys.exit(1 if failed else 0)
