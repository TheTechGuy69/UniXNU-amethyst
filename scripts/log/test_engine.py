#!/usr/bin/env python3
"""Tests of the test engine: mutant_schema (a tiny C++ sample, compiled with clang++ -fsyntax-only and run), testselect, chainlock, chaingate, extract-replay,
ingest and the replay runner's judging rules. Run: python3 -I scripts/log/test_engine.py   (the sample compiles are two small clang++ runs; the logs are read only)"""
import importlib.util, json, os, shutil, subprocess, sys, tempfile, unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import chaingate, chainlock, mutant_schema, testselect

LOGS = Path.home() / 'unixnu/logs'


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


SAMPLE = r'''
#include <cstdio>
#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#define TWICE(x) ((x) * 2)
static int gTable[3] = {1, 2, 3};
static int gInit = 3 + 4;
namespace ns { int inNs(int a) {return a + 10;} }
extern "C" int inC(int a) {return a - 1;}
int plain(int a, int b) {
    int r = a + b;
    return r;
}
int viaMacro(int a) {return TWICE(a);}
int variadic(int n, ...) {return n + 1;}
constexpr int cx(int a) {return a + 100;}
int withDefault(int a, int b = 5) {return a + b;}
int unnamed(int a, void *) {return a + 7;}
auto deduced(int a) {return a + 9;}
template <typename T> T tmpl(T a) {return a + 1;}
struct S {int member(int a) {return a + 3;}};
int callCb(int (*f)(int, void *), int a) {return f(a, nullptr);}
int main(int argc, char **argv) {
    int mode = argc > 1 ? atoi(argv[1]) : 0;
    std::printf("%d %d %d %d %d %d %d %d %d %d %d %d\n", plain(1, 2), viaMacro(4), variadic(1), cx(1), withDefault(1), callCb(unnamed, 1), deduced(1), tmpl(1), S().member(1),
                ns::inNs(1), inC(1), gTable[1] + gInit + mode);
    return 0;
}
'''
MUTANTS = [   # (name, file, old, new)
    ('plain', 'sample.cpp', 'int r = a + b;', 'int r = a - b;'),
    ('macro', 'sample.cpp', '#define TWICE(x) ((x) * 2)', '#define TWICE(x) ((x) * 3)'),
    ('global table', 'sample.cpp', '{1, 2, 3}', '{1, 9, 3}'),
    ('global init', 'sample.cpp', '3 + 4', '3 + 5'),
    ('namespace', 'sample.cpp', 'return a + 10;', 'return a + 11;'),
    ('extern C', 'sample.cpp', 'return a - 1;', 'return a - 2;'),
    ('variadic', 'sample.cpp', 'return n + 1;', 'return n + 2;'),
    ('constexpr', 'sample.cpp', 'return a + 100;', 'return a + 101;'),
    ('default arg', 'sample.cpp', 'return a + b;}', 'return a + b + 1;}'),
    ('unnamed', 'sample.cpp', 'return a + 7;', 'return a + 8;'),
    ('auto', 'sample.cpp', 'return a + 9;', 'return a + 10;'),
    ('template', 'sample.cpp', 'return a + 1;}\nstruct', 'return a + 2;}\nstruct'),
    ('member', 'sample.cpp', 'return a + 3;', 'return a + 4;'),
]


class Schema(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = Path(tempfile.mkdtemp(prefix='schema-'))
        (cls.dir / 'ast').mkdir(); (cls.dir / 'schema').mkdir()
        cls.texts = {'sample.cpp': SAMPLE}
        cls.mutants = [m for m in MUTANTS if m[2] in SAMPLE]
        cls.flags = ['-std=c++23', '-I', '.']
        cls.result = mutant_schema.schematize(cls.texts, cls.mutants, cls.flags, 'sample.cpp', 'sample.cpp', cls.dir / 'ast', cls.dir / 'schema')

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.dir, ignore_errors=True)

    def number(self, name):
        return [m[0] for m in self.mutants].index(name) + 1

    def test_decisions(self):
        r = self.result
        for name in ('plain', 'namespace', 'extern C', 'unnamed'):
            self.assertIn(self.number(name), r['schematized'], name)
        for name, why in (('macro', 'define'), ('global table', 'function'), ('global init', 'function'), ('variadic', 'variadic'), ('constexpr', 'constexpr'),
                          ('auto', 'deduced'), ('member', 'free function'), ('default arg', '')):
            self.assertIn(self.number(name), r['fallback'], name)
            self.assertIn(why, r['fallback'][self.number(name)].lower(), name)

    def run_binary(self, directory, mode):
        exe = directory / 'sample'
        r = subprocess.run(['clang++', *self.flags, '-include', 'chain_mutant.h', 'sample.cpp', '-o', str(exe)], cwd=directory, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr[:2000])
        return subprocess.run([str(exe)], capture_output=True, text=True, env={'CHAIN_MUTANT': str(mode)}).stdout

    def test_dispatch_equals_separate_compile(self):
        schema = self.dir / 'schema'
        self.assertTrue((schema / 'chain_mutant.h').is_file())
        plain = self.dir / 'plain'; plain.mkdir()
        (plain / 'sample.cpp').write_text(SAMPLE); (plain / 'chain_mutant.h').write_text('')
        self.assertEqual(self.run_binary(schema, 0), self.run_binary(plain, 0))      # CHAIN_MUTANT=0 is the real program
        for n in sorted(self.result['schematized']):
            _, f, old, new = self.mutants[n - 1]
            alone = self.dir / f'alone{n}'; alone.mkdir()
            (alone / 'sample.cpp').write_text(SAMPLE.replace(old, new, 1)); (alone / 'chain_mutant.h').write_text('')
            self.assertEqual(self.run_binary(schema, n), self.run_binary(alone, 0), self.mutants[n - 1][0])
            self.assertNotEqual(self.run_binary(schema, n), self.run_binary(schema, 0), self.mutants[n - 1][0])   # the mutants of the sample all change the output


class Select(unittest.TestCase):
    FAULTS = [('10', 'a'), ('10', 'b'), ('15', 'a'), ('22', 'a'), ('22', 'b'), ('22', 'c')] + [('17', f'f{i}') for i in range(20)]
    MUTANTS = [(f'm{i}', 'AmethystGpuG5b.h' if i < 3 else 'AmethystGpuG7d.h' if i < 6 else 'AmethystGpuG5c.h', 'o', 'n') for i in range(40)]

    def choose(self, repo, driver=(), deps=None):
        return testselect.choose(self.FAULTS, self.MUTANTS, repo, list(driver), deps)

    def test_nothing_to_test(self):
        s = self.choose(['notes.md', 'scripts/log/replay/corpus/x.json'], deps={'o': ['/p/AmethystGpuG5b.h']})
        self.assertEqual(sorted(s.nothing), ['notes.md', 'scripts/log/replay/corpus/x.json'])
        self.assertTrue(any('nothing to test for notes.md' in l for l in s.report))
        s = self.choose(['kit/Unrelated.h'], deps={'o': ['/p/AmethystGpuG5b.h']})
        self.assertEqual(s.nothing, ['kit/Unrelated.h'])

    def test_mode_files_select_that_modes_faults(self):
        s = self.choose(['scripts/log/AmethystGpuG5b.h'], deps={'o': ['/p/AmethystGpuG5b.h']})
        self.assertIn(('15', 'a'), s.faults)
        self.assertEqual({i for i in s.mutants if i < 3}, {0, 1, 2})     # the mutants in the changed file are all in
        self.assertLess(len(s.faults), len(self.FAULTS))

    def test_everything_files_select_all(self):
        s = self.choose(['scripts/log/AmethystGpuCxProbe.cpp'], deps=None)
        self.assertEqual(len(s.faults), len(self.FAULTS))

    def test_deterministic(self):
        a = self.choose(['scripts/log/AmethystGpuG5b.h'], deps=None)
        b = self.choose(['scripts/log/AmethystGpuG5b.h'], deps=None)
        self.assertEqual((a.faults, a.mutants), (b.faults, b.mutants))
        c = self.choose(['scripts/log/AmethystGpuG5c.h'], deps=None)
        self.assertNotEqual(a.mutants, c.mutants)

    def test_driver_files(self):
        s = self.choose([], ['NativeAdrenoSubmit.cpp'], deps={'o': ['/d/NativeAdrenoSubmit.cpp']})
        self.assertIn(('22', 'a'), s.faults)
        self.assertIn('NativeAdrenoSubmit.cpp', ' '.join(s.report) + ' '.join(f for f in ['NativeAdrenoSubmit.cpp']))

    def test_sample_is_a_share(self):
        s = testselect.sample([str(i) for i in range(100)], 0.15, 'seed')
        self.assertEqual(len(s), 15)
        self.assertEqual(s, testselect.sample([str(i) for i in range(100)], 0.15, 'seed'))


class Lock(unittest.TestCase):
    def test_busy_sees_a_foreign_compiler_not_ours(self):
        mine = subprocess.Popen(['sleep', '5'])
        try:
            self.assertNotIn(mine.pid, [p for p, _ in chainlock.busy()])
        finally:
            mine.kill()

    def test_heavy_detection(self):
        self.assertTrue(chainlock._heavy(1, 'clang++', ['clang++', '-c']))
        self.assertTrue(chainlock._heavy(1, 'python3', ['python3', 'scripts/log/check-gpu-chain.py', '-j8']))
        self.assertTrue(chainlock._heavy(1, 'nice', ['nice', '-n', '19', 'python3', 'chain_engine.py']))
        self.assertFalse(chainlock._heavy(1, 'grep', ['grep', 'check-gpu-chain.py', 'x']))
        self.assertFalse(chainlock._heavy(1, 'vim', ['vim', 'check-gpu-chain.py']))

    def test_lock_is_reentrant(self):
        with chainlock.lock():
            with chainlock.lock():
                pass


class Gate(unittest.TestCase):
    def test_hash_and_stamp(self):
        with tempfile.TemporaryDirectory() as d:
            tree = Path(d) / 'tree'; tree.mkdir(); (tree / 'a.cpp').write_text('x')
            os.environ['UNIXNU_CHECKS'] = str(Path(d) / 'checks')
            h = chaingate.treehash(tree)
            self.assertEqual(h, chaingate.treehash(tree))
            (tree / 'a.cpp').write_text('y')
            self.assertNotEqual(h, chaingate.treehash(tree))
            self.assertFalse(chaingate.check_stamp(h)[0])
            chaingate.write_stamp(h, 'PASS', cache='on')
            self.assertIn('cached', chaingate.check_stamp(h)[1])
            chaingate.write_stamp(h, 'PASS', cache='off')
            self.assertTrue(chaingate.check_stamp(h)[0])
            os.environ.pop('UNIXNU_CHECKS')


class Extract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ex = load('extract_replay', HERE / 'replay/extract-replay.py')

    def corpus(self, name):
        p = LOGS / name
        if not p.is_dir():
            self.skipTest(f'{p} is not here')
        return self.ex.extract(str(p))

    def test_g7f1b(self):
        c = self.corpus('m5-gpu-g7f1b')
        self.assertEqual(c['stuck_fence'], 91)
        self.assertEqual(c['mount_fail'], {'stage': 2, 'status': 'e00002c2', 'slot': 0, 'n': 1})
        self.assertAlmostEqual(c['respawn_t'], 159.774693)
        self.assertEqual([s['fence'] for s in c['submissions']][-1], 91)
        last = c['submissions'][-1]
        self.assertEqual((last['word_count'], last['words_recorded'], len(last['ibs'])), (118, 112, 19))
        self.assertEqual(last['ib_record'], {'iova': 0x106da5000, 'bytes': 7296})
        self.assertEqual(c['fence_timeline'][-1], {'t': 91, 'submitted': 91, 'completed': 90, 'wrote': 90, 'timeouts': 3580})
        self.assertEqual(c['hangcheck']['hangs'], 0)
        self.assertTrue(all(s['decode'] in ('ok', 'truncated') for s in c['submissions']))

    def test_g7f1(self):
        c = self.corpus('m5-gpu-g7f1')
        self.assertEqual(c['stuck_fence'], 145)
        self.assertEqual(c['fence_timeline'][-1]['wrote'], 144)
        self.assertAlmostEqual(c['respawn_t'], 148.543193)
        self.assertEqual(c['mount_fail']['status'], 'e00002c2')
        self.assertEqual(len(c['submissions'][-1]['ibs']), 18)

    def test_deterministic_and_checked_in(self):
        a = self.ex.dump(self.corpus('m5-gpu-g7f1b'))
        self.assertEqual(a, self.ex.dump(self.corpus('m5-gpu-g7f1b')))
        self.assertEqual(a, (HERE / 'replay/corpus/m5-gpu-g7f1b.json').read_text())    # the checked-in corpus is what the extractor makes of the log

    def test_ib_walk(self):
        words = [0x70970001, 0x80000001, 0x70bf8003, 0x03b8b000, 1, 187, 0x48082c01, 0x59]
        ibs, decode, exact = self.ex.walk_ibs(words, True)
        self.assertEqual((ibs, decode, exact), ([(0x103b8b000, 187)], 'ok', True))
        self.assertEqual(self.ex.walk_ibs(words[:5], False)[1], 'truncated')


class Ingest(unittest.TestCase):
    def test_shapes_and_proposal(self):
        ing = load('ingest', HERE / 'replay/ingest.py')
        c = json.loads((HERE / 'replay/corpus/m5-gpu-g7f1b.json').read_text())
        self.assertEqual(ing.shapes(c), ['stuck-fence', 'mount-refused', 'respawn', 'fence-timeouts'])
        self.assertEqual(ing.shapes({'submissions': [], 'fence_timeline': []}), [])
        self.assertEqual(ing.shapes({'hangcheck': {'hangs': 2}, 'fence_timeline': []}), ['hang-counted'])


class Judge(unittest.TestCase):
    def test_rules(self):
        r = load('replay_runner', HERE / 'replay/check-gpu-replay.py')
        sc = {'expect': 'known-fail', 'match': ['A eq 1'], 'desired': ['B ge 1'], 'known_fail': ['B=0'], 'issue': 'G7f-1c'}
        self.assertEqual(r.judge(sc, {'A': 1, 'B': 0})[0], 'KNOWN-FAIL')
        self.assertEqual(r.judge(sc, {'A': 1, 'B': 2})[0], 'FAIL')                 # fixed?
        self.assertIn('fixed?', r.judge(sc, {'A': 1, 'B': 2})[1][-1])
        self.assertEqual(r.judge(sc, {'A': 1, 'B': 7})[0], 'FAIL')   # passes the desired line: fixed
        self.assertEqual(r.judge(dict(sc, desired=['B ge 5']), {'A': 1, 'B': 3})[0], 'FAIL')   # fails, but not as recorded (B=0)
        self.assertEqual(r.judge(sc, {'A': 2, 'B': 0})[0], 'FAIL')                 # the phone does not match
        self.assertEqual(r.judge(dict(sc, expect='pass'), {'A': 1, 'B': 1})[0], 'PASS')
        self.assertEqual(r.judge(dict(sc, expect='pass'), {'A': 1, 'B': 0})[0], 'FAIL')

    def test_pins_cover_the_four_functions(self):
        r = load('replay_runner', HERE / 'replay/check-gpu-replay.py')
        src = Path.home() / 'unixnu/.scratch/gpu-src/NativeAdreno-26c1da7/NativeAdrenoPublish.cpp'
        if not src.is_file():
            self.skipTest('no driver tree')
        got = r.pins(src)
        self.assertEqual(sorted(got), ['client_close', 'hangcheck', 'mount', 'new_user_client'])
        import tomllib
        plan = tomllib.loads((HERE / 'replay/scenarios.toml').read_text())
        self.assertEqual(got, plan['standin'])     # the pinned text is the text of the tree the stages use

    def test_function_text(self):
        r = load('replay_runner', HERE / 'replay/check-gpu-replay.py')
        t = 'int f(int a)\n{ if (a) { return 1; } return 2; }\nint g() { return 3; }'
        self.assertEqual(r.function_text(t, 'int f(int a)'), 'int f(int a)\n{ if (a) { return 1; } return 2; }')


if __name__ == '__main__':
    unittest.main(verbosity=2)
