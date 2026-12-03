"""Which chain cases and mutants a change calls for (the --tier fast of check-gpu-chain.py / chain_engine.py, unixnu_build.py test --fast).

Changed files = `git diff --name-only <last milestone tag>` (committed since it, and uncommitted) + untracked files under scripts/log, plus the driver tree
files whose sha256 differs from the last build-report.json (adreno_sha256 of the newest scripts/log/gpu-*-build/build-report.json).
A changed file that no object of the chain depends on (deps.json, written by chaincache.py from each compile's preprocessor listing) gets "nothing to test for <file>".
Selected: every MODE (the real program always runs all 25); the FAULT cases of the modes the changed files belong to (MODE_FILES) plus a deterministic 20 % sample
of the others; the mutants whose file changed plus a deterministic 15 % sample of the others. The sample's seed is the sha256 of the sorted changed-file set, so the
same change always selects the same cases. Everything is printed with its reason. The replay suite always runs (it is not selected here).
Without deps.json (no chain run yet) every source file counts as a dependency of the chain."""
import hashlib, json, math, subprocess
from pathlib import Path
from types import SimpleNamespace

import chaincache

FAULT_SAMPLE, MUTANT_SAMPLE = 0.20, 0.15
HOME_REPO = Path.home() / 'unixnu/UniXNU-amethyst'

# Files that decide EVERY case: the probe, its shared header, the host model, the board constants, the runner itself.
EVERYTHING = {'AmethystGpuCxProbe.cpp', 'AmethystGpuCx.h', 'check-gpu-chain.cpp', 'check-gpu-db-fixture.h', 'GpuPowerBoard.h', 'GpuPowerMode.h',
              'AmethystGpuG3c.h', 'AmethystGpuG4a.h', 'AmethystGpuG4b.h', 'AmethystGpuG4c.h', 'AmethystGpuG4d.h',   # stages every mode repeats first
              'check-gpu-chain.py', 'chain_engine.py', 'mutant_schema.py', 'chaincache.py', 'chainlock.py', 'compile-gpu.py', 'compile-touch.py', 'testselect.py'}
# MODE_FILES: the fault cases are named by their mode (FAULTS in check-gpu-chain.py: (mode, fault)); a mode is the stage that AGC_MODE_* introduces
# (AmethystGpuCx.h). Its row lists the headers that stage owns. A change to one of them selects that mode's fault cases. (Later modes contain earlier
# stages, but the real program runs every MODE, which covers those paths; the faults are aimed at their own stage.)
MODE_FILES = {
    '10': {'AmethystGpuG4e.h'},                                                              # AGC_MODE_G4E: cold start with G4d's load
    '11': {'AmethystGpuG4f.h', 'AmethystGpuG4fBwTable.h'},                                    # G4F: first power vote and GX
    '12': {'AmethystGpuG5.h'},                                                               # G5_0: slumber
    '13': {'AmethystGpuG5a.h'},                                                              # G5A: survey with GX held
    '15': {'AmethystGpuG5b.h', 'AmethystGpuG5b0.h'},                                          # G5B: the GPU's SMMU context (14, G5B0, has no fault cases)
    '16': {'AmethystGpuG5c.h'},                                                              # G5C: SQE copy
    '17': {'AmethystGpuG5d.h', 'AmethystGpuG5dScreen.h', 'AmethystGpuG5dTable.h'},            # G5D: hw_init
    '18': {'AmethystGpuG5e.h'},                                                              # G5E: CP start
    '19': {'AmethystGpuG5f.h'},                                                              # G5F: zap
    '20': {'AmethystGpuG6a.h'},                                                              # G6A: render target
    '21': {'AmethystGpuG6b.h'},                                                              # G6B: 2D fill
    '22': {'AmethystGpuG6c.h', 'AmethystGpuG7d.h', 'AmethystGpuRead.h'},                      # G6C and every G7 case (hold, service, live, trust)
}
# Driver files (NativeAdreno tree): the lowest mode whose fault cases run them (the rest of the tree: every fault case from mode 10 on).
DRIVER_FROM = {'NativeAdrenoRing.cpp': 18, 'NativeAdrenoCpInit.cpp': 18, 'NativeAdrenoPwrup.cpp': 18, 'NativeAdrenoSubmit.cpp': 18, 'NativeAdrenoTimer.cpp': 18,
               'NativeAdrenoUserClient.cpp': 22, 'NativeAdrenoPublish.cpp': 22, 'NativeAdrenoProfile.cpp': 22, 'NativeAdrenoGpuContext.cpp': 18}


def git(root, *args):
    r = subprocess.run(['git', '-C', str(root), *args], capture_output=True, text=True)
    return r.stdout.split('\n') if r.returncode == 0 else []


def changed_repo_files(root):
    """Paths (relative to the repo) changed since the last milestone tag, uncommitted, and untracked under scripts/log."""
    tag = (git(root, 'describe', '--tags', '--match', 'milestone/*', '--abbrev=0') or [''])[0]
    names = set(git(root, 'diff', '--name-only', tag)) if tag else set()
    names |= set(git(root, 'diff', '--name-only')) | set(git(root, 'ls-files', '--others', '--exclude-standard', 'scripts/log'))
    return tag, sorted(n for n in names if n)


def last_report(root):
    """The newest build-report.json of this checkout, else of the main checkout (build products are not in a worktree)."""
    for base in (Path(root), HOME_REPO):
        found = sorted(base.glob('scripts/log/gpu-*-build/build-report.json'), key=lambda p: p.stat().st_mtime)
        if found:
            return found[-1]
    return None


def changed_driver_files(adreno, report):
    """Driver tree files whose content differs from the hashes the last build recorded (new files count as changed)."""
    if report is None:
        return None
    recorded = json.loads(Path(report).read_text()).get('adreno_sha256', {})
    out = []
    for f in sorted(Path(adreno).glob('*.[ch]*')):
        if f.is_file() and recorded.get(f.name) != hashlib.sha256(f.read_bytes()).hexdigest():
            out.append(f.name)
    return out


def load_deps():
    try:
        return json.loads((chaincache.ROOT / 'deps.json').read_text())
    except (OSError, ValueError):
        return None


def sample(keys, fraction, seed):
    """A deterministic share of `keys` (at least one when there are any): the first by sha256(seed, key)."""
    keys = sorted(keys)
    n = math.ceil(len(keys) * fraction) if keys else 0
    return set(sorted(keys, key=lambda k: hashlib.sha256(f'{seed}\0{k}'.encode()).hexdigest())[:n])


def choose(faults, mutants, repo_changed, driver_changed, deps):
    """The pure part. faults: [(mode, fault)], mutants: [(name, file, old, new)], repo_changed / driver_changed: file names, deps: {object: [paths]} or None.
    Returns SimpleNamespace(report, faults, mutants, nothing)."""
    base = {Path(f).name for f in repo_changed}
    names = base | set(driver_changed or [])
    depends = None if deps is None else {Path(p).name for files in deps.values() for p in files}
    report, nothing, hit = [], [], set()
    for f in sorted(repo_changed) + sorted(driver_changed or []):
        n = Path(f).name
        if f in repo_changed and (f.startswith('scripts/log/replay/') or n.endswith('.md')):
            nothing.append(f); report.append(f'SELECT nothing to test for {f} (replay inputs and documents are not chain inputs; the replay suite runs anyway)')
        elif n in EVERYTHING or (depends is None and n.endswith(('.h', '.c', '.cpp'))) or (depends is not None and n in depends):
            hit.add(n)
        else:
            nothing.append(f); report.append(f'SELECT nothing to test for {f} (no object of the chain depends on it)')
    seed = hashlib.sha256('\n'.join(sorted(names)).encode()).hexdigest()
    everything = bool(hit & EVERYTHING)
    selected, why = set(), {}
    for mode, fault in faults:
        key = f'{mode} {fault}'
        own = MODE_FILES.get(mode, set()) & hit
        drv = [d for d in hit if d in DRIVER_FROM and int(mode) >= DRIVER_FROM[d]] + \
              [d for d in hit if d.startswith('NativeAdreno') and d not in DRIVER_FROM and int(mode) >= 10]
        if everything:
            selected.add(key); why[key] = 'a file every case depends on changed'
        elif own or drv:
            selected.add(key); why[key] = 'changed: ' + ', '.join(sorted(own) + sorted(drv))
    rest = [f'{m} {f}' for m, f in faults if f'{m} {f}' not in selected]
    sampled = sample(rest, FAULT_SAMPLE, seed)
    chosen_faults = [(m, f) for m, f in faults if f'{m} {f}' in selected or f'{m} {f}' in sampled]
    report.append(f'SELECT fault cases: {len(selected)} for the changed files, {len(sampled)} sampled ({FAULT_SAMPLE:.0%} of the other {len(rest)}), '
                  f'{len(faults) - len(chosen_faults)} left out; all 25 MODES run')
    for mode in sorted({m for m, f in faults if f'{m} {f}' in selected}, key=int):
        report.append(f'SELECT   mode {mode}: {why[next(f"{m} {f}" for m, f in faults if m == mode and f"{m} {f}" in selected)]}')
    mine = {i for i, m in enumerate(mutants) if m[1] in base}
    others = [i for i in range(len(mutants)) if i not in mine]
    sampled_m = {int(k) for k in sample([str(i) for i in others], MUTANT_SAMPLE, seed)}
    report.append(f'SELECT mutants: {len(mine)} in changed files ({", ".join(sorted({mutants[i][1] for i in mine})) or "none"}), {len(sampled_m)} sampled '
                  f'({MUTANT_SAMPLE:.0%} of the other {len(others)}), {len(mutants) - len(mine) - len(sampled_m)} left out (seed {seed[:12]})')
    return SimpleNamespace(report=report, faults=chosen_faults, mutants=mine | sampled_m, nothing=nothing)


def select(R, repo_changed=None, driver_changed=None, deps='load'):
    """R: the runner (FAULTS, MUTANTS, KIT, cg). The parameters let tests give the changed files and the dependency lists."""
    root = Path(R.KIT).parents[1]
    head = []
    if repo_changed is None:
        tag, repo_changed = changed_repo_files(root)
        head.append(f'SELECT changed since {tag or "(no milestone tag)"}, uncommitted or untracked: {len(repo_changed)} files')
    if driver_changed is None:
        report = last_report(root)
        driver_changed = changed_driver_files(R.cg.ADRENO, report)
        head.append(f'SELECT driver tree {Path(R.cg.ADRENO).name} against {report.parent.name if report else "no build-report.json"}: ' +
                    ('unknown, not selected' if driver_changed is None else f'{len(driver_changed)} files changed'))
    sel = choose(R.FAULTS, R.MUTANTS, repo_changed, driver_changed, load_deps() if deps == 'load' else deps)
    sel.report[:0] = head
    return sel
