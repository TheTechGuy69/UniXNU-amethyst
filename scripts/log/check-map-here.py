#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9-0: the driver's call 0x4d41, a buffer's CPU view mapped inside the call (NativeAdrenoMapHere.h). PC only, no image, no phone.
 rules    test_map_here.cpp on the real header, and planted bugs in it: each must be caught
 leases   the driver's own client test with the two lease functions, and planted bugs in them
 sources  how NativeAdrenoPublish.cpp uses it: the view goes before the pages can, one entry, sizes checked
usage: check-map-here.py [--driver FOLDER]"""
import importlib.util, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent
_s = importlib.util.spec_from_file_location('b1', KIT / 'check-boot1.py'); b1 = importlib.util.module_from_spec(_s); _s.loader.exec_module(b1); need = b1.need
if '--driver' in sys.argv: b1.ADRENO = Path(sys.argv[sys.argv.index('--driver') + 1])
D = b1.ADRENO; H = 'NativeAdrenoMapHere.h'; C = 'NativeAdrenoUserClient.cpp'
RULES = [('reserved ignored', '!q.token || q.reserved', '!q.token'), ('token 0 taken', 'if(!q.token || q.reserved)', 'if(q.reserved)'),
    ('no lease needed', 'if(!h.hold(q.token)) {h.unlock();return NAMH_NO_LEASE;}', 'h.hold(q.token);'),
    ('its lease not given back', 'const bool last=!h.let(q.token);', 'const bool last=false;'),
    ('a new view each time', 'const bool have=at && *at;', 'const bool have=false;'),
    ('the second view replaces the first', 'else if(*at)spare=made;', 'else if(false)spare=made;'),
    ('a spare view kept', 'if(spare)h.drop(spare);', ''),
    ('the view stays after the last lease', 'if(last) {h.dropViews(q.token);out=NAMH_GONE;}', 'if(last)out=NAMH_GONE;'),
    ('a view already gone is answered', 'h.dropViews(q.token);out=NAMH_GONE;', 'h.dropViews(q.token);'),
    ('a refusal keeps an address', 'if(out)r={};\n    return out', 'return out'), ('address 0 accepted', ' || !h.address(made)', ''),
    ('mapped under the lock', '    h.unlock();\n    Map *made=have?nullptr:h.make(q.token),*spare=nullptr;\n    uint32_t out=NAMH_OK;\n    h.lock();',
     '    Map *made=have?nullptr:h.make(q.token),*spare=nullptr;\n    uint32_t out=NAMH_OK;')]
LEASES = [('a lease out of nothing', 'if(!open_ || !memoryForToken(token) || at(token-1)', 'if(!open_ || !token || token>entry_count_ || at(token-1)'),
    ('hold does not count', '    ++at(token-1).mapping_leases;\n    return true;', '    return true;'),
    ('let gives nothing back', '?--at(token-1).mapping_leases:0', '?at(token-1).mapping_leases:0')]
def rules(tmp):
    text = (D / H).read_text()
    def go(x):
        i, (name, a, b) = x; t = text
        if a: need(t.count(a) == 1, f'{name}: text occurs {t.count(a)} times'); t = t.replace(a, b)
        d = tmp / f'r{i}'; (d / 'tests').mkdir(parents=True); (d / H).write_text(t); (d / 'tests/t.cpp').write_text((D / 'tests/test_map_here.cpp').read_text())
        c = subprocess.run(['clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror', *b1.SAN, 'tests/t.cpp', '-o', 't'], cwd=d, capture_output=True, text=True)
        need(not c.returncode, f'rules, {name}: does not compile: {c.stderr[-600:]}')
        for last in (False, True):   # the test has no threads; its memory checker once hung at the end on a busy PC (2026-12-30). Hung twice = failed
            try: return name, subprocess.run([d / 't'], capture_output=True, text=True, timeout=20)
            except subprocess.TimeoutExpired:
                need(not last, f'rules, {name}: hung twice'); print(f'rules, {name}: hung for 20 s, once more')
    with ThreadPoolExecutor(4) as p: res = list(p.map(go, enumerate([('real', '', ''), *RULES])))
    need(not res[0][1].returncode, f'rules: {res[0][1].stdout}{res[0][1].stderr[-600:]}')
    for n, r in res[1:]: need(r.returncode, f'rules: planted bug not caught: {n}')
    return f'PASS rules: one view per buffer, a lease held while it is made, none left after the last lease; mutants {len(RULES)}/{len(RULES)} caught'
def leases(tmp):
    objs = b1.driver_objs(tmp)
    with ThreadPoolExecutor(4) as p: res = list(p.map(lambda x: (x[1][0], *b1.driver_run(tmp, f'l{x[0]}', 'test_userclient', objs, (C, *x[1][1:]) if x[0] else None)), enumerate([('real',), *LEASES])))
    need(res[0][1], f'leases: {res[0][2]}')
    for n, ok, out in res[1:]: need(ok is False, f'leases: planted bug not caught (or does not compile): {n}: {str(out)[-300:]}')
    return f'PASS leases: the client test; mutants {len(LEASES)}/{len(LEASES)} caught'
def sources(tmp):
    s = (D / 'NativeAdrenoPublish.cpp').read_text()
    drop = s[s.index('void AGXDeviceUserClient::dropViews('):s.index('/* Call 0x4d41: the BO')]
    need(drop.index('here->release()') < drop.index('removeMappingForDescriptor') < drop.index('view->release()'), 'the mapping goes before its descriptor')
    need(drop.count('here=v->here;*v={};') == 1 and drop.count('here=v.here;v={};') == 1, 'both ways out of the table take the mapping along')
    run = s[s.index('IOReturn AGXDeviceUserClient::run('):s.index('IOReturn AGXDeviceUserClient::action(')]
    need(run.count('if(method==NativeAdrenoMethodBoCpuMapHere)return mapHere(input,input_size,output,output_size);') == 1, 'one entry')
    need(run.index('else dropViews(token);') < run.index('return runCore('), 'the last unmap call drops the view before the lease goes')
    m = s[s.index('IOReturn AGXDeviceUserClient::mapHere('):]; m = m[:m.index('\n}\n')]
    need(m.index('input_size!=sizeof(NativeAdrenoAbiMapHere)') < m.index('kernel_ || handoffOnly_') < m.index('memcpy(&request'), 'sizes, then who asks, then the request')
    need('v && v->descriptor && v->token==token?&v->here:nullptr' in s, 'the mapping sits only beside its descriptor')
    need('NativeAdrenoMethodBoCpuMapHere=0x4d41' in (D / H).read_text(), 'the number NativeMetal uses')
    return 'PASS sources: one entry, sizes first, the view goes before its descriptor and before the buffer can be freed'
if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='map-here-') as t:
        with ThreadPoolExecutor(3) as p:
            for f in [p.submit(x, Path(t)) for x in (rules, leases, sources)]: print(f.result())
