"""The chain gate: a stamp that the FULL tier of check-gpu-chain.py passed on exactly this tree, and the check unixnu_build.py boot-cmd / milestone make.

treehash() = sha256 over the exact bytes (names and contents, sorted) of every input of the chain and the replay suite: the kit headers and C files, the probe, the
runner scripts, the replay runner/sources/corpus/scenarios, and the driver trees the runner compiles (NativeAdreno tree, ArmSmmu4K, Sm7635Platform, gmu-gen,
AdrenoFirmware, PM4). The stamp is ~/unixnu/.checks/chain-full-<treehash>.json (UNIXNU_CHECKS overrides the folder). A stamp counts only with status PASS, tier full
and cache off: a cached run proves the results, not that the whole thing runs from scratch in time (--no-cache is the timing proof)."""
import hashlib, json, os, time
from pathlib import Path

KIT = Path(__file__).resolve().parent
SCRIPTS = ['check-gpu-chain.py', 'chain_engine.py', 'mutant_schema.py', 'chaincache.py', 'chainlock.py', 'chaingate.py', 'testselect.py', 'compile-gpu.py',
           'compile-touch.py']
DRIVER_GLOBS = ('*.h', '*.c', '*.cpp', '*.hpp', '*.inc')


def checks_dir():
    return Path(os.environ.get('UNIXNU_CHECKS', Path.home() / 'unixnu/.checks'))


def inputs(adreno, extra_trees=()):
    """Sorted [(label, path)] of every input file that exists."""
    files = [p for g in ('*.h', '*.c') for p in KIT.glob(g)]
    files += [KIT / 'check-gpu-chain.cpp', KIT / 'AmethystGpuCxProbe.cpp', *[KIT / s for s in SCRIPTS]]
    files += [p for p in (KIT / 'replay').rglob('*') if p.is_file() and 'proposed' not in p.parts and '__pycache__' not in p.parts and p.suffix != '.pyc']
    out = {f'kit/{p.relative_to(KIT)}': p for p in files if p.is_file()}
    for tree in (adreno, *extra_trees):
        tree = Path(tree)
        for g in DRIVER_GLOBS:
            for p in tree.glob(g):
                if p.is_file():
                    out[f'{tree.name}/{p.name}'] = p
    return sorted(out.items())


def treehash(adreno, extra_trees=()):
    h = hashlib.sha256()
    for label, p in inputs(adreno, extra_trees):
        h.update(label.encode() + b'\0' + hashlib.sha256(p.read_bytes()).digest())
    return h.hexdigest()


def stamp_file(tree_hash):
    return checks_dir() / f'chain-full-{tree_hash}.json'


def write_stamp(tree_hash, status, **info):
    d = checks_dir(); d.mkdir(parents=True, exist_ok=True)
    f = stamp_file(tree_hash)
    f.write_text(json.dumps(dict(treehash=tree_hash, tier='full', status=status, when=time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()), **info), indent=1, sort_keys=True) + '\n')
    return f


def check_stamp(tree_hash):
    """(ok, why): a stamp with this treehash, PASS, full tier, cache off."""
    f = stamp_file(tree_hash)
    if not f.is_file():
        return False, f'no chain stamp for this tree ({f})'
    s = json.loads(f.read_text())
    if s.get('status') != 'PASS' or s.get('tier') != 'full':
        return False, f'the chain stamp says {s.get("status")} / tier {s.get("tier")}, not a full PASS'
    if s.get('cache') != 'off':
        return False, 'the chain stamp is from a cached run; the gate needs a --no-cache run'
    return True, str(f)


if __name__ == '__main__':
    import sys
    sys.path.insert(0, str(KIT))
    import importlib.util
    spec = importlib.util.spec_from_file_location('compile_gpu', KIT / 'compile-gpu.py'); cg = importlib.util.module_from_spec(spec); spec.loader.exec_module(cg)
    print(treehash(cg.ADRENO))
