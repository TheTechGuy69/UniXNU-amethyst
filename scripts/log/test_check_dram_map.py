#!/usr/bin/env python3
"""Host tests for check-dram-map.py (D0)."""
import importlib.util, os, subprocess, sys, tempfile, unittest
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('cdm', os.path.join(HERE, 'check-dram-map.py'))
cdm = importlib.util.module_from_spec(spec); spec.loader.exec_module(cdm)
GiB = 1 << 30
BASE = 0x8bf800000


def log(records, window=BASE, size=0x130000000, kernel=(BASE, 0x130000000), total=None, done=True, header=True):
    out = [f'[ 50.1]: AMETHYST D0: kernel gPhysBase {kernel[0]:x} gPhysSize {kernel[1]:x} mem_size {kernel[1]:x} mem_actual {kernel[1]:x} max_mem {kernel[1]:x} '
           f'sane_size 12f000000 vm_first_phys {kernel[0]:x} vm_last_phys {kernel[0] + kernel[1]:x} vm_page_pages 1245184 page 4096']
    if header:
        out.append(f'[ 50.1]: AMETHYST D0: uefi map: version 1 records {len(records)} of {total or len(records)} window {window:x} bytes {size:x}')
    for i, (t, s, n) in enumerate(records):
        out.append(f'[ 50.1]: AMETHYST D0: uefi {i}: type {t} start {s:x} pages {n // 4096:x}')
    out.append('[ 50.2]: AMETHYST D0: pages t=0 s (MiB): wired 415 free 3863 active 0 inactive 51 speculative 251; available pages 900000; compressor mode 4 '
               'segments 0 compressed pages 0 bytes 0')
    if done: out.append('[350.0]: AMETHYST D0: survey done')
    return '\n'.join(out) + '\n'


# today's shape: the window (LoaderCode) at the start of the big run, conventional after it, a reserved tail
GOOD = [(7, 0x880000000, 761 << 20), (0, 0x8af900000, 7 << 20), (1, BASE, 0x130000000), (7, BASE + 0x130000000, 0xaeed00000 - BASE - 0x130000000),
        (4, 0xaeed00000, 0x100000), (7, 0xaeee00000, 0xafcc00000 - 0xaeee00000), (0, 0xafcc00000, 0x3400000)]


class T(unittest.TestCase):
    def judge(self, text, target=8, android=None):
        return cdm.judge(cdm.parse(text), int(target * GiB), android)

    def test_today_8_gib_fits(self):
        ok, lines = self.judge(log(GOOD))
        self.assertTrue(ok, lines)
        self.assertIn('fits in the run', '\n'.join(lines))
        # BSData merges into the run: the run ends at the reserved tail 0xafcc00000
        self.assertIn('0x8bf800000-0xafcc00000', '\n'.join(lines))

    def test_10_gib_does_not(self):
        ok, lines = self.judge(log(GOOD), target=10)
        self.assertFalse(ok); self.assertIn('does NOT fit', '\n'.join(lines))

    def test_carve_out_inside_the_target_splits_the_run(self):
        recs = GOOD[:3] + [(7, BASE + 0x130000000, 0x40000000), (5, BASE + 0x170000000, 0x200000), (7, BASE + 0x170200000, 0x100000000)]
        ok, lines = self.judge(log(recs))
        self.assertFalse(ok); self.assertIn('RTCode', '\n'.join(lines))

    def test_kernel_and_loader_disagree(self):
        ok, lines = self.judge(log(GOOD, kernel=(BASE + 0x200000, 0x130000000)))
        self.assertFalse(ok); self.assertIn('differ from the loader', '\n'.join(lines))

    def test_unfilled_placeholder_and_missing_kernel_line(self):
        text = log(GOOD, header=False).replace('AMETHYST D0: uefi 0', 'x') + 'AMETHYST D0: uefi map: placeholder not filled (3104 bytes; loader without D0)\n'
        ok, lines = self.judge(text); self.assertFalse(ok); self.assertIn('placeholder not filled', '\n'.join(lines))
        ok, lines = self.judge('nothing here\n'); self.assertFalse(ok); self.assertIn('no kernel line', lines[0])

    def test_truncated_records_and_partial_map(self):
        text = log(GOOD).replace('AMETHYST D0: uefi 3:', 'lost')
        ok, lines = self.judge(text); self.assertFalse(ok); self.assertIn('truncated', '\n'.join(lines))
        ok, lines = self.judge(log(GOOD, total=200)); self.assertTrue(ok); self.assertIn('placeholder held 7 of 200', '\n'.join(lines))
        ok, lines = self.judge(log(GOOD, done=False)); self.assertTrue(ok); self.assertIn('no "survey done"', '\n'.join(lines))

    def test_android_cross_check(self):
        ram = [(0x880000000, 0x8af900000), (0x8bf800000, 0xafffff000)]
        ok, lines = self.judge(log(GOOD), android=(ram, [(0xaeed00000, 0xafcc00000)]))
        self.assertTrue(ok, lines); self.assertIn('misses every reserved range', '\n'.join(lines))
        ok, lines = self.judge(log(GOOD), android=(ram, [(0xa00000000, 0xa00100000)]))
        self.assertFalse(ok); self.assertIn('overlaps 1 reserved', '\n'.join(lines))
        ok, lines = self.judge(log(GOOD), android=([(0x8c0000000, 0xafffff000)], []))
        self.assertFalse(ok); self.assertIn('NOT inside one System RAM', '\n'.join(lines))

    def test_d1a_8_gib_window_in_d0s_run(self):
        # D0's real map (2026-12-05): one 9224 MiB run 0x8bf800000-0xb00000000; D1a's window is 8 GiB at the same base
        base, size = 0x8bf87c000, 8 * GiB
        recs = [(7, 0x8bf800000, 0x7c000), (1, base, size), (7, base + size, 0xb00000000 - base - size)]
        ok, lines = self.judge(log(recs, window=base, size=size, kernel=(base, size)))
        self.assertTrue(ok, lines); self.assertIn('8.00 GiB (loader)', '\n'.join(lines))
        ok, lines = self.judge(log(recs, window=base, size=size, kernel=(base, 0x130000000)))
        self.assertFalse(ok); self.assertIn('differ from the loader', '\n'.join(lines))

    def test_cli_and_real_iomem(self):
        with tempfile.TemporaryDirectory() as d:
            open(os.path.join(d, 'msgbuf.txt'), 'w').write(log(GOOD))
            args = [sys.executable, '-I', os.path.join(HERE, 'check-dram-map.py'), d]
            iomem = os.path.expanduser('~/unixnu/logs/android-mem/iomem.txt')
            if os.path.isfile(iomem): args += ['--iomem', iomem]
            r = subprocess.run(args, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            r = subprocess.run(args + ['--target-gib', '10'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 1, r.stdout)


if __name__ == '__main__':
    unittest.main()
