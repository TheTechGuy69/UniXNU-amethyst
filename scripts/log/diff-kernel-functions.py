#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Function-level diff of two unstripped kernels (G8a, PLAN-gpu-G8.md §13: "kernel function diff with sheng-fb-gpu absent").
Disassembles every function of both with llvm-objdump and compares them after masking what moves with the link layout alone:
absolute addresses (branch/adrp targets become the symbol name objdump resolves, or ADDR), and the low-12 immediate of an
instruction that uses a register an adrp set in the same function. Prints: functions only in A, only in B, and changed ones.
Usage: diff-kernel-functions.py A.unstripped B.unstripped [--json out.json]"""
import json, re, subprocess, sys
from collections import defaultdict

HEX = re.compile(r'0x[0-9a-f]{9,}')
SYM = re.compile(r'0x[0-9a-f]+ <([^>]+)>')
FUNC = re.compile(r'^(?:[0-9a-f]+ )?<(.+)>:$')


def functions(path):
    out = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', '--no-leading-addr', '--section=__text', path],
                         capture_output=True, text=True, check=True).stdout
    funcs, name, body, adrp = {}, None, [], set()
    for line in out.splitlines():
        m = FUNC.match(line)
        if m:
            if name is not None:
                funcs[name] = '\n'.join(body)
            name, body, adrp = m.group(1), [], set()
            continue
        if name is None or not line.strip() or line.startswith('Disassembly'):
            continue
        ins = line.strip().split('//')[0].strip()
        ins = SYM.sub(lambda m: '<' + re.sub(r'\+0x[0-9a-f]+$', '+OFF', m.group(1)) + '>', ins)
        ins = HEX.sub('ADDR', ins)
        op = ins.split(None, 1)
        if op and op[0] == 'adrp':
            reg = op[1].split(',')[0].strip()
            adrp.add(reg)
            ins = f'adrp {reg}, PAGE'
        elif adrp and len(op) > 1:
            regs = set(re.findall(r'\b[xw]\d+\b', op[1]))
            if regs & {r for r in adrp} or regs & {'w' + r[1:] for r in adrp}:
                ins = re.sub(r'#0x[0-9a-f]+|#\d+', '#LO12', ins)
        body.append(ins)
    if name is not None:
        funcs[name] = '\n'.join(body)
    return funcs


def main():
    a, b = sys.argv[1], sys.argv[2]
    fa, fb = functions(a), functions(b)
    only_a = sorted(set(fa) - set(fb))
    only_b = sorted(set(fb) - set(fa))
    changed = sorted(n for n in set(fa) & set(fb) if fa[n] != fb[n])
    print(f'functions: A {len(fa)}, B {len(fb)}; only in A {len(only_a)}, only in B {len(only_b)}, changed {len(changed)}')
    for title, names in (('only in A', only_a), ('only in B', only_b), ('changed', changed)):
        print(f'-- {title} ({len(names)})')
        groups = defaultdict(list)
        for n in names:
            groups[n.split('::')[0][:60]].append(n)
        for g, ns in sorted(groups.items(), key=lambda kv: -len(kv[1])):
            print(f'   {len(ns):5d}  {g}' + (f'  e.g. {ns[0][:100]}' if len(ns) > 1 else ''))
    if '--json' in sys.argv:
        json.dump({'only_a': only_a, 'only_b': only_b, 'changed': changed}, open(sys.argv[sys.argv.index('--json') + 1], 'w'), indent=1)


if __name__ == '__main__':
    main()
