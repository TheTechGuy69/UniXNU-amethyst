#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""g9a-nm-fix-2 (PLAN-gpu-G9.md 22.2): who made the pictures that backboardd shows. The table of patches/xnu/amethyst-surface-maker.patch runs here as it
is in the patch, so does AmethystSurfaceMaker.h; both with planted bugs. sources: where the kernel calls it."""
import re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
KIT = Path(__file__).resolve().parent; REPO = KIT.parents[1]
patch = (REPO / 'patches/xnu/amethyst-surface-maker.patch').read_text()
def need(ok, what):
    if not ok: raise SystemExit('FAIL check-surface-maker: ' + what)
part = re.split(r'^diff -ruN ', patch, flags=re.M)
added = {re.search(r'^\+\+\+ b/(\S+)', p, re.M)[1]: '\n'.join(l[1:] for l in p.split('\n') if l.startswith('+') and not l.startswith('+++')) + '\n' for p in part[1:]}
HEAD = added['security/amethyst_surface_maker.h']
TABLE = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "amethyst_surface_maker.h"
static struct asm_table t; static struct asm_entry row; static uint8_t a[3200];
#define CHECK(x) do {if (!(x)) {printf("FAIL line %d: %s\n", __LINE__, #x); return 1;}} while (0)
static int call(uint32_t sel, int pid, const char *who, uint32_t id, uint64_t w, uint64_t h, uint32_t f, uint32_t planes) {
    memset(a, 0xee, sizeof a); uint64_t first = 0x120000000ull; memcpy(a, &first, 8); memcpy(a + 24, &id, 4); memcpy(a + 40, &w, 8); memcpy(a + 48, &h, 8); memcpy(a + 72, &f, 4); memcpy(a + 88, &planes, 4);
    memset(&row, 0x55, sizeof row); return asm_note(&t, sel, a, 3176, pid, who, &row);}
int main(void) {
    const char *B = "backboardd"; const uint32_t v = 0x34323076, rgb = 0x42475241;
    CHECK(!call(0, 50, "PhotosPosterProvider", 7, 1220, 2712, rgb, 0) && t.made == 1);                       /* made: no row yet */
    CHECK(call(34, 9, B, 7, 1220, 2712, rgb, 0) && !strcmp(row.maker, "PhotosPosterProvid" "er") && row.pid == 50 && row.s.id == 7 && row.s.width == 1220 && row.s.height == 2712 && row.s.format == rgb && row.s.planes == 0 && !row.also[0][0]);
    CHECK(!call(34, 9, B, 7, 1220, 2712, rgb, 0) && t.taken == 2 && !t.unknown);                             /* the same kind and maker: once */
    call(0, 50, "PhotosPosterProvider", 8, 1220, 2712, rgb, 0); CHECK(!call(4, 9, B, 8, 1220, 2712, rgb, 0)); /* another number, the same kind */
    call(0, 60, "mediaserverd", 9, 1920, 1080, v, 2); call(34, 61, "SpringBoard", 9, 1920, 1080, v, 2); call(4, 61, "SpringBoard", 9, 1920, 1080, v, 2); call(34, 60, "mediaserverd", 9, 1920, 1080, v, 2); call(4, 62, "VTDecoder", 9, 1920, 1080, v, 2); call(4, 63, "c", 9, 1920, 1080, v, 2); call(4, 64, "d", 9, 1920, 1080, v, 2);
    CHECK(call(4, 9, B, 9, 1920, 1080, v, 2) && !strcmp(row.maker, "mediaserverd") && !strcmp(row.also[0], "SpringBoard") && !strcmp(row.also[1], "VTDecoder") && !strcmp(row.also[2], "c") && row.s.planes == 2);
    CHECK(call(34, 9, B, 77, 1220, 2712, rgb, 0) && !row.maker[0] && !row.pid && row.s.width == 1220 && t.unknown == 1);   /* a maker we did not see */
    CHECK(call(0, 9, B, 10, 1220, 2712, rgb, 0) && !strcmp(row.maker, B));                                   /* its own */
    call(0, 70, "small", 9, 64, 64, rgb, 0); CHECK(call(4, 9, B, 9, 1920, 1080, v, 2) && !row.maker[0]);       /* the number went to a small one: the old maker is forgotten */
    call(0, 71, "first", 11, 2000, 1000, rgb, 0); CHECK(call(4, 9, B, 11, 2000, 1001, rgb, 0) && !row.maker[0]); call(4, 61, "SpringBoard", 11, 2000, 1000, rgb, 0); call(0, 72, "second", 11, 2000, 1002, rgb, 0); CHECK(call(4, 9, B, 11, 2000, 1002, rgb, 0) && !strcmp(row.maker, "second") && row.pid == 72 && !row.also[0][0]);
    CHECK(!call(4, 9, B, 12, 999, 1000, rgb, 1) && call(4, 9, B, 12, 1000, 1000, rgb, 1) && call(4, 9, B, 13, 2, 2, v, 2));   /* what counts as large, and video always */
    CHECK(call(7, 9, B, 14, 1000, 1001, rgb, 0) && !strcmp(row.maker, B));                                   /* around the caller's memory */
    const uint32_t taken = t.taken, made = t.made;
    for (uint32_t s = 0; s < 64; ++s) if (s != 0 && s != 4 && s != 7 && s != 34) CHECK(!asm_wanted(s) && !call(s, 9, B, 15 + s, 1500, 1500 + s, rgb, 0));
    CHECK(!call(4, 9, B, 0, 1500, 1500, rgb, 0) && !call(4, 9, B, 15, 70000, 1500, rgb, 0) && !call(4, 9, B, 15, 1500, 70000, rgb, 0));
    call(4, 9, B, 7, 1, 1, rgb, 0); for (uint32_t k = 0; k < 8; ++k) a[k] = 0xff; uint64_t w = 1700; memcpy(a + 40, &w, 8); memcpy(a + 48, &w, 8); CHECK(!asm_note(&t, 4, a, 3176, 9, B, &row));   /* "you have it already" */
    memset(a, 0, 8); CHECK(!asm_note(&t, 4, a, 3175, 9, B, &row) && !asm_note(&t, 4, a, 96, 9, B, &row) && !asm_note(&t, 4, NULL, 3176, 9, B, &row) && t.taken == taken && t.made == made);
    CHECK(!call(4, 9, NULL, 99, 1800, 1800, rgb, 0) && !call(4, 9, "backboardd2", 99, 1800, 1800, rgb, 0) && !call(4, 9, "backboard", 99, 1800, 1800, rgb, 0));
    call(0, 80, "a-name-that-is-longer-than-the-field", 100, 1900, 1900, rgb, 0); CHECK(call(4, 9, B, 100, 1900, 1900, rgb, 0) && strlen(row.maker) == 23 && !strncmp(row.maker, "a-name-that-is-longer-t", 23));
    for (uint32_t i = 0; i < 600; ++i) call(0, 90, "many", 1000 + i, 3000, 1000, rgb, 0);
    CHECK(t.made == made + 601 && call(4, 9, B, 1000 + 599, 3000, 1000, rgb, 0) && !strcmp(row.maker, "many") && call(4, 9, B, 1000 + 1, 3000, 1000, rgb, 0) && !row.maker[0]);   /* the oldest make room */
    const uint32_t lost = t.unknown; call(4, 9, B, 1000 + 400, 3000, 1000, rgb, 0); CHECK(t.unknown == lost);      /* and only the oldest */
    for (uint32_t i = 0; i < 100; ++i) call(4, 9, B, 5000, 4000, 1000 + i, rgb, 0);
    CHECK(t.tolds == 40 && t.untold > 50); puts("ok"); return 0;
}
'''
TABLE = TABLE.replace('"PhotosPosterProvid" "er"', '"PhotosPosterProvider"')
TABLEBUGS = [('selector == 0 || selector == 7', 'selector == 0'), ('selector == 4 ||', ''), (' || selector == 34', ''), ('size != ASM_ANSWER', 'size > ASM_ANSWER'), ('if (first == ~0ull) {', 'if (0) {'), ('out + 24', 'out + 28'), ('out + 40', 'out + 48'), ('out + 48', 'out + 40'), ('out + 72', 'out + 76'), ('out + 88', 'out + 72'),
    ('s->id == 0 || ', ''), ('width > 65535 || ', ''), (' || height > 65535', ''), ('s->planes >= 2 || ', ''), ('ASM_LARGE  1000000ull', 'ASM_LARGE  1000001ull'), ('ASM_LARGE  1000000ull', 'ASM_LARGE  999000ull'), ('i < ASM_NAME - 1 &&', 'i < ASM_NAME - 2 &&'), ('"backboardd", 11', '"backboardd", 10'), ('e->s.id = 0;', ''), ('t->next++ % ASM_MANY', 't->next % ASM_MANY'),
    ('memset(e, 0, sizeof(*e));', ''), ('e->pid = pid;', ''), ('++t->made;', ''), ('if (e != NULL && !asm_alike(&e->s, &s)) {', 'if (0) {'), (' && pid != e->pid', ''), ('strncmp(e->also[i], name, ASM_NAME - 1) == 0', '0'), ('++t->taken;', ''), ('++t->unknown;', ''), ('row->s = s;', ''), ('asm_alike(&o->s, &row->s) && ', ''), ('o->pid == row->pid && ', ''), ('if (t->tolds == ASM_TOLD) {', 'if (t->tolds > ASM_TOLD) {'),
    ('a->height == b->height', '1'), ('t->told[t->tolds++] = *row;', 't->tolds++;'), ('!asm_makes(selector) && i < ASM_ALSO', 'i < ASM_ALSO - 1')]
BOARD = r'''
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
static std::string out; static unsigned long long gArg;
static void IOLog(const char *f, ...) {char b[400]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); out += b;}
static bool PE_parse_boot_argn(const char *n, void *v, int size) {if (strcmp(n, "amethyst-webkit-lc") || size != 8 || !gArg) return false; memcpy(v, &gArg, 8); return true;}
#include "AmethystSurfaceMaker.h"
static uint32_t c[5];
#ifndef MISSING
extern "C" void amethyst_surface_maker_counts(uint32_t o[5]) {memcpy(o, c, sizeof c);}
#endif
#define CHECK(x) do {if (!(x)) {printf("FAIL line %d: %s\n%s\n", __LINE__, #x, out.c_str()); return 1;}} while (0)
static bool has(const char *t) {return out.find(t) != std::string::npos;}
int main() {
    for (const unsigned long long off : {0ull, 8186201110519ull, 16982294132727ull, 16982294132727ull + (1ull << 48) + (1ull << 50)}) {gArg = off; out.clear(); nms_setup(); CHECK(has("shows 0\n")); out.clear(); for (unsigned t = 0; t < 400; ++t) nms_second(t); CHECK(out.empty());}
    gArg = 579932247554039ull; nms_setup();
#ifdef MISSING
    CHECK(has("shows 0 (WANTED, BUT NOT IN THIS KERNEL)\n")); out.clear(); nms_second(120); CHECK(has("verdict -897\n")); puts("ok"); return 0;
#else
    CHECK(has("shows 1\n")); const uint32_t many[4][5] = {{0, 0, 0, 0, 0}, {5, 4, 4, 1, 0}, {5, 4, 3, 2, 9}, {1, 2, 0, 3, 4}}; const int want[4] = {-897, -897, 1, 1};
    for (int i = 0; i < 4; ++i) {out.clear(); memcpy(c, many[i], sizeof c); for (unsigned t = 0; t < 400; ++t) nms_second(t); char b[200]; snprintf(b, sizeof b, "[nms] t=120 s large or video pictures made %u, taken by backboardd %u (maker not seen %u), kinds told %u, not told %u, verdict %d\n", c[0], c[1], c[2], c[3], c[4], want[i]); CHECK(has(b) && out.find("t=", out.find("t=120") + 1) == std::string::npos);}
    puts("ok"); return 0;
#endif
}
'''
BOARDBUGS = [('AMS_MAKER)', 'AMS_SHADERS)'), ('uint64_t wide = 0;', 'uint32_t wide = 0;'), ('gNmsWant && !amethyst_surface_maker_counts ? ', 'false ? '), ('if (!gNmsWant || ', 'if ('), ('t != NMS_VERDICT_S', 't < NMS_VERDICT_S'), ('n[1] > n[2]', 'n[1]'), ('n[1] > n[2]', 'n[3]'), ('if (amethyst_surface_maker_counts) ', ''), ('n[3], n[4], n[1]', 'n[4], n[3], n[1]')]
def run(job):
    d, head, name, main, lang, more = job; d.mkdir(); (d / name).write_text(head); src = d / ('m.c' if lang == 'c' else 'm.cpp'); src.write_text(main)
    r = subprocess.run(['clang' if lang == 'c' else 'clang++', '-std=gnu11' if lang == 'c' else '-std=c++20', '-O1', '-Wall', '-Wextra', '-Wno-unused', '-Wno-address', '-Wno-tautological-pointer-compare', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', *more, '-I', d, '-I', KIT, src, '-o', d / 't'], capture_output=True, text=True)
    if r.returncode: return 'COMPILE ' + r.stderr[:500]
    r = subprocess.run([d / 't'], capture_output=True, text=True, timeout=60); return '' if not r.returncode else 'caught ' + (r.stdout + r.stderr)[:300]
def group(pool, tmp, tag, head, name, main, lang, bugs, more=()):
    jobs = [(tmp / f'{tag}0', head, name, main, lang, more)]
    for a, b in bugs:
        need(head.count(a) == 1, f'{tag}: planted bug fits {head.count(a)} times: {a}'); jobs.append((tmp / f'{tag}{len(jobs)}', head.replace(a, b), name, main, lang, more))
    res = list(pool.map(run, jobs)); need(not res[0], f'{tag}: {res[0]}')
    left = [b[0] for b, r in zip(bugs, res[1:]) if not r.startswith('caught')]; need(not left, f'{tag}: planted bugs not caught: {left}'); return len(bugs)
def sources():
    io, mac = added['iokit/Kernel/IOUserClient.cpp'], added['security/mac_process.c']
    need(set(added) == {'iokit/Kernel/IOUserClient.cpp', 'security/amethyst_surface_maker.h', 'security/mac_process.c'} and not re.search(r'^-(?!-- )', patch, re.M), 'the patch only adds')
    need('if (ret == kIOReturnSuccess && amethyst_surface_maker_wants(selector)\n' in io and '"IOSurfaceRootUserClient") == 0) {' in io and 'amethyst_surface_maker_note(selector, inband_output, *inband_outputCnt);' in io, 'after the call, only when it went well, only IOSurface')
    hunk = part[1]; w5c = (REPO / 'patches/xnu/amethyst-w5c.patch').read_text(); size = w5c.index(' \t*ool_output_size  = ')
    need(hunk.index('surface_maker_wants(selector)\n') < hunk.index(' \tif (inputMD) {') and size < w5c.index('+\t\t\tamethyst_w5c_call_row(0, selector', size) < w5c.index(' \tif (inputMD) {', size), 'after the answer has its size')
    note = mac[mac.index('const int tell'):]; need(mac.count('lck_mtx_lock(') == 2 == mac.count('lck_mtx_unlock(') and note.index('lck_mtx_unlock') < note.index('printf('), 'no row under the lock')
    need('uint64_t wide = 0;' in mac and '(wide & (1ull << 49))' in mac and '#define AMS_MAKER (1ull << 49)' in (KIT / 'AmethystSwitches.h').read_text(), 'bit 49, 64-bit read')
    log = (KIT / 'AmethystGpuShaderLog.h').read_text(); need(log.count('nms_setup();') == 1 and log.count('nms_second(t);') == 1 and log.index('nms_second(t);') < log.index('if (!gAslOn && !gAgpOn)'), 'set up once, asked every second')
    need((REPO / 'patches/xnu/series').read_text().split()[-1] == 'amethyst-surface-maker.patch', 'last in the series')
if __name__ == '__main__':
    sources(); print('PASS sources: after the call, only IOSurface, no row under the lock, bit 49')
    with tempfile.TemporaryDirectory(prefix='surface-maker-') as tmp, ThreadPoolExecutor(6) as pool:
        tmp = Path(tmp); n = group(pool, tmp, 'table', HEAD, 'amethyst_surface_maker.h', TABLE, 'c', TABLEBUGS)
        print(f'PASS table: maker, earlier takers, numbers given again, maker not seen; planted bugs {n}/{n} caught')
        head = (KIT / 'AmethystSurfaceMaker.h').read_text(); m = group(pool, tmp, 'board', head, 'AmethystSurfaceMaker.h', BOARD, 'c++', [b for b in BOARDBUGS if 'amethyst_surface_maker_counts' not in b[0]])
        k = group(pool, tmp, 'missing', head, 'AmethystSurfaceMaker.h', BOARD, 'c++', [b for b in BOARDBUGS if 'amethyst_surface_maker_counts' in b[0]], ('-DMISSING',))
        print(f'PASS board: bit 49 alone, one verdict at T=120, 1 or -897, an old kernel says so; planted bugs {m + k}/{m + k} caught')
