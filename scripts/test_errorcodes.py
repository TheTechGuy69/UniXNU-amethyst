#!/usr/bin/env python3
"""Tests for errorcodes.py. Run: python3 scripts/test_errorcodes.py"""
import os, sys, tempfile, unittest
from pathlib import Path
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import errorcodes as e

ROW = '| {} | n | s | - | m | d | {} | i |\n'


class T(unittest.TestCase):
    def run_on(self, doc, code):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / 'scripts/log'; p.mkdir(parents=True); (p / 'AmethystGpuX.h').write_text(code)
            return e.check(Path(d), doc)[1]

    def test_real_tree(self): self.assertEqual(e.check()[1], [])
    def test_good(self): self.assertEqual(self.run_on(ROW.format(-801, 'failure'), 'return -801;'), [])
    def test_unknown(self): self.assertIn('-802 is used', self.run_on(ROW.format(-801, 'failure'), 'x = -802;')[0])
    def test_twice(self): self.assertIn('defined twice', self.run_on(ROW.format(-801, 'failure') * 2, '')[0])
    def test_planned_used(self): self.assertIn('says planned', self.run_on(ROW.format(-874, 'planned'), 'x = -874;')[0])
    def test_range_kind_empty(self):
        self.assertIn('no range', self.run_on(ROW.format(-701, 'failure'), '')[0])
        self.assertIn('kind', self.run_on(ROW.format(-801, 'oops'), '')[0])
        self.assertIn('empty', self.run_on('| -801 |  | s | - | m | d | failure | i |\n', '')[0])
    def test_table(self):
        rows = e.load(ROW.format(-801, 'failure'))[0]
        self.assertIn('| -801 | m | d | failure |', e.table(rows, [-801]))
        with self.assertRaises(SystemExit): e.table(rows, [-802])


if __name__ == '__main__': unittest.main()
