#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Which tests an image needs (owner 2026-12-30).
  RAM-only test image       the fast tier + every test of the areas that changed since the last FULL pass
  full tier without cache   milestone, push, and any change in storage, loader, hang recovery or a kernel patch
A changed file that no line below knows = cannot tell = full. The base is the state of every input at the last full pass (~/unixnu/.checks/gate-base.json),
so changes add up until the next full run; a rebuilt archive does not reset it."""
import fnmatch, hashlib, json, os, subprocess, sys, time
from pathlib import Path
KIT = Path(__file__).resolve().parent / 'log'; sys.path.insert(0, str(KIT)); import archive_inputs as ai
CHECKS = Path(os.environ.get('UNIXNU_CHECKS', Path.home() / 'unixnu/.checks')); BASE = CHECKS / 'gate-base.json'
FULL = [   # first match decides, before AREAS
    ('storage', ('*ShengUfs/*', '*RamBlock*', '*Ufs*', '*ufs*', '*/BootLog*', '*BootCrashExport*', '*read-sheng-log*', '*pull-log*', '*diskguard*')),
    ('loader', ('*OwnerRoot*', '*VerifiedRoot*', '*[Tt]rust*', '*XnuPrelink*', '*unixnu/scripts/unixnu/*', 'unixnu:scripts/unixnu/*', '*/build-routea.sh', '*addon*', '*/board.toml', '*boot-stamped*')),
    ('hang recovery', ('*NativeAdreno/NativeAdreno[SRHBTGCP]*', '*AmethystGpu*', '*ShengGmu*', '*AdrenoFirmware*', '*gmu-gen*', '*AmethystSwitches.h', '*test_hang*', '*test_reset*', '*test_sink*', '*test_submit*')),
    ('kernel patch', ('kit:patches/*', 'unixnu:patches/*', 'XNU commit')),
]
AREAS = [   # area, files, its tests (scripts/log/...); every part of them, no cache
    ('GPU memory', ('*NativeAdreno/NativeAdreno[VM]*', '*NativeAdreno/tests/test_vm*', '*NativeAdreno/tests/test_*mem*', '*ArmSmmu4K*', '*check-vm-tree.py', '*gpu-*-pin.txt'), (['check-vm-tree.py'],)),
    ('display and presenter', ('kit:drivers/NativeMobileDisplay/*', '*check-f0-display*', '*check-sp1*', '*check-boot1.py', '*build-native-legacy-display.py', '*check-gop*', '*check-stage-screen*'), (['check-boot1.py'], ['build-gpu-gr2c.py', 'checks'])),
    ('archive tools', ('*archive_inputs.py', '*run-archive.py', '*scripts/gate.py', '*test_gate.py', '*archive_list.py', '*test_archive_list.py', '*scripts/log/archive.toml', '*scripts/log/notes/sitecustomize.py'), (['test_archive_inputs.py'], ['test_gate.py'], ['test_preflight.py'], ['test_archive_list.py'])),
    ('preflight', ('*scripts/log/preflight.py', '*test_preflight.py'), (['test_preflight.py'],)),
]
NO_TESTS = ('switches (AMETHYST_*)', 'builder', 'command and flags: *', '*.gitignore')   # follow from other files, or are recorded with the archive


def manifest(builder):
    """Everything the archive job and its tests read, plus what only the image reads. Needs a record of a passed archive job for exactly this state."""
    what, why = ai.decide(builder)
    if what != 'reuse': raise ai.CannotTell('the archive on disk is not from a passed job of this state: ' + '; '.join(why[:3]))
    n = ai.now(builder, json.loads(ai.RECORD.read_text())['commands']); return {**n['read'], **n['made']}


def digest(m): return hashlib.sha256(json.dumps(m, sort_keys=True).encode()).hexdigest()


def plan(changed):
    """(full reasons, {area: tests}) for the changed names."""
    full, areas = [], {}
    for n in changed:
        hit = next((a for a, pats in FULL if any(fnmatch.fnmatchcase(n, p) for p in pats)), None)
        if hit: full.append(f'{hit}: {n}'); continue
        if any(fnmatch.fnmatchcase(n, p) for p in NO_TESTS): continue
        hit = next(((a, t) for a, pats, t in AREAS if any(fnmatch.fnmatchcase(n, p) for p in pats)), None)
        if hit: areas[hit[0]] = hit[1]
        else: full.append(f'no area known: {n}')
    return full, areas


def names(old, new): return [n for n in sorted(set(old) | set(new)) if old.get(n) != new.get(n)]


def need(builder):
    """('full', reasons) or ('ram', areas)."""
    m = manifest(builder)
    try: base = json.loads(BASE.read_text())['files']
    except (OSError, ValueError, KeyError): return m, 'full', ['no full pass recorded yet']
    full, areas = plan(names(base, m)); return (m, 'full', full) if full else (m, 'ram', areas)


def stamp(m, kind, **info):
    CHECKS.mkdir(parents=True, exist_ok=True); h = digest(m); d = dict(status='PASS', kind=kind, state=h, when=time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()), **info)
    (CHECKS / f'gate-{kind}-{h}.json').write_text(json.dumps(d, indent=1))
    if kind == 'full':
        t = BASE.with_suffix('.new'); t.write_text(json.dumps(dict(state=h, files=m))); t.replace(BASE)
    return h


def ram_ok(builder):
    """(ok, why) for boot-cmd: the RAM-only gate passed for exactly this state."""
    try: h = digest(manifest(builder))
    except ai.CannotTell as e: return False, str(e)
    for k in ('full', 'ram'):
        try:
            if json.loads((CHECKS / f'gate-{k}-{h}.json').read_text()).get('status') == 'PASS': return True, f'{k} gate'
        except (OSError, ValueError): pass
    return False, 'no gate pass for this state'


def G9A():
    """Was the archive on disk made by a g9a builder? Its tests then need the same driver pin."""
    try: return 'AMETHYST_G9A' in (KIT / json.loads(ai.RECORD.read_text())['builder']).read_text()
    except (OSError, ValueError, KeyError): return False


def run_area(cmd, env):
    e = dict(env)
    if cmd[1:] == ['checks']: e.update(AMETHYST_LANE='checks', AMETHYST_GR2D='1', AMETHYST_GR2F='1', **({'AMETHYST_G9A': '1'} if G9A() else {}))
    p = subprocess.run([sys.executable, str(KIT / cmd[0])], capture_output=True, text=True, env=e); return cmd, p.returncode, p.stdout + p.stderr
