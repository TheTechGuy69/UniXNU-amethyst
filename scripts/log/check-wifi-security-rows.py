#!/usr/bin/env python3
"""W5c A6 host test (owner overnight 2026-12-23): WifiNet's [w5s] security rows (amethyst-webkit-lc bit 8192), compiled from WifiNet.cpp.
Cases: pure WPA2-PSK/CCMP (the hotspot shape), WPA/WPA2 mixed with a TKIP group key, WPA3 transition with management protection, an element
cut by the 384-byte copy, once per access point, the bit off, and that no name or address byte reaches a row.
W5c A7 source (NW_WIFI_A7_FULL_IES present): the same cases with the A7 bits off (the module keeps 384 bytes), plus full records up to
1024 bytes with bit 16384 and the router shape at the A7 mode 63479.
Usage: check-wifi-security-rows.py <WifiNet.cpp>"""
import subprocess, sys, tempfile
from pathlib import Path
src = Path(sys.argv[1]).read_text()
def cut(start, end):
    i = src.index(start); return src[i:src.index(end, i)]
hashfn = cut('uint32_t name_hash(', '\n#endif')
code = cut('bool gSecurityRows;', '#endif\n')
start = cut('  { uint32_t lc = 0; gSecurityRows =', '#endif\n')
A7 = 'NW_WIFI_A7_FULL_IES' in src
IE = 1024 if A7 else 384
A7_DECL = ('static volatile unsigned nw_wifi_a7; enum : unsigned { NW_WIFI_A7_FULL_IES = 1u, NW_WIFI_A7_TKIP_GROUP = 2u };\n'
           '#define KEEP ((nw_wifi_a7 & NW_WIFI_A7_FULL_IES) ? 1024u : 384u)   // what the module copies (nw_mainline.c)\n') if A7 else '#define KEEP 384u\n'
prog = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <string>
#include <vector>
#include <cassert>
static std::vector<std::string> rows; static unsigned gLc; static void net_start();
static bool gBpfTaps;   // W5c A9 (WifiNet: bit 524288), set by the same start block
static bool PE_parse_boot_argn(const char *, void *v, int) { *(uint32_t *)v = gLc; return gLc != 0; }
void log(int, const char *fmt, ...) { char line[160]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap); rows.push_back(line); }
struct nw_bss_info { uint8_t bssid[6]; uint8_t ssid_len; uint8_t ssid[32]; uint32_t freq_mhz; int8_t signal_dbm; uint16_t caps, beacon_int; uint32_t age_ms; uint16_t ie_len; uint8_t ie[IE]; };
'''.replace('IE]', str(IE) + ']') + A7_DECL + hashfn + '\n' + code + '\nstatic void net_start() {\n' + start + '}\n' + r'''
static nw_bss_info bss(const char *name, uint8_t last, std::vector<uint8_t> ie) {
  nw_bss_info b{}; b.ssid_len = strlen(name); memcpy(b.ssid, name, b.ssid_len); const uint8_t mac[6] = {0x02, 0xab, 0xcd, 0xef, 0x12, last}; memcpy(b.bssid, mac, 6);
  b.freq_mhz = 2432; std::vector<uint8_t> all = {0, (uint8_t)b.ssid_len}; all.insert(all.end(), name, name + b.ssid_len); all.insert(all.end(), ie.begin(), ie.end());
  b.ie_len = all.size() > KEEP ? KEEP : all.size(); memcpy(b.ie, all.data(), b.ie_len); return b; }
static std::vector<uint8_t> rsn(uint8_t group, std::vector<uint8_t> pw, std::vector<uint8_t> akm, uint16_t caps) {
  std::vector<uint8_t> b = {1, 0, 0, 0x0f, 0xac, group, (uint8_t)pw.size(), 0}; for (auto c : pw) { b.insert(b.end(), {0, 0x0f, 0xac, c}); }
  b.push_back(akm.size()); b.push_back(0); for (auto a : akm) b.insert(b.end(), {0, 0x0f, 0xac, a}); b.push_back(caps & 0xff); b.push_back(caps >> 8);
  std::vector<uint8_t> e = {48, (uint8_t)b.size()}; e.insert(e.end(), b.begin(), b.end()); return e; }
static std::vector<uint8_t> wpa1(uint8_t group, std::vector<uint8_t> pw) {
  std::vector<uint8_t> b = {0, 0x50, 0xf2, 1, 1, 0, 0, 0x50, 0xf2, group, (uint8_t)pw.size(), 0}; for (auto c : pw) b.insert(b.end(), {0, 0x50, 0xf2, c});
  b.insert(b.end(), {1, 0, 0, 0x50, 0xf2, 2}); std::vector<uint8_t> e = {221, (uint8_t)b.size()}; e.insert(e.end(), b.begin(), b.end()); return e; }
static std::vector<uint8_t> cat(std::vector<std::vector<uint8_t>> v) { std::vector<uint8_t> o; for (auto &x : v) o.insert(o.end(), x.begin(), x.end()); return o; }
static bool has(const char *s) { for (auto &r : rows) if (r.find(s) != std::string::npos) return true; return false; }
int main() {
  // CASE
  for (auto &r : rows) { assert(r.find("SecretNet") == std::string::npos && r.find("HomeRouter") == std::string::npos && r.find("Hotspot") == std::string::npos);
    assert(r.find("ab:cd") == std::string::npos && r.find("abcdef") == std::string::npos); assert(r.size() < 150); }
  for (auto &r : rows) printf("    %s\n", r.c_str());
  return 0;
}
'''
wps = '{221, 4, 0, 0x50, 0xf2, 4}'
cases = {
 'bit off: no row': 'gLc = 2039; net_start(); security_row(bss("Hotspot", 1, rsn(4, {4}, {2}, 0))); assert(rows.empty());',
 'pure WPA2-PSK CCMP (hotspot shape)': 'gLc = 8192; net_start(); security_row(bss("Hotspot", 1, rsn(4, {4}, {2}, 0x000c))); assert(has("[w5s] on:")); '
   'assert(has("ap 1 security: rsn g4 p4 a2 c000c; wpa1 -; wps 0 rsnxe 0")); assert(has(", whole elements"));',
 'WPA/WPA2 mixed, TKIP group, WPS': 'gLc = 8192|2039; net_start(); security_row(bss("HomeRouter", 2, cat({rsn(2, {4, 2}, {2}, 0), wpa1(2, {2, 4}), ' + wps + '}))); '
   'assert(has("rsn g2 p4,2 a2 c0000; wpa1 g2 p2,4 a2; wps 1 rsnxe 0"));',
 'WPA3 transition with PMF capable + RSNXE': 'gLc = 8192; net_start(); security_row(bss("SecretNet", 3, cat({rsn(4, {4}, {2, 8}, 0x0080), {244, 1, 0x20}}))); assert(has("rsn g4 p4 a2,8 c0080; wpa1 -; wps 0 rsnxe 1"));',
 'element cut at the 384-byte copy': 'gLc = 8192; net_start(); std::vector<uint8_t> pad; for (int k = 0; k < 2; ++k) { pad.push_back(221); pad.push_back(200); pad.insert(pad.end(), 200, 0x11); } '
   'security_row(bss("HomeRouter", 4, cat({rsn(4, {4}, {2}, 0), pad}))); assert(has("elements 384 bytes, last element cut (at the 384-byte limit)"));',
 'once per access point, 16 at most': 'gLc = 8192; net_start(); for (int k = 0; k < 3; ++k) security_row(bss("Hotspot", 5, rsn(4, {4}, {2}, 0))); size_t n = rows.size(); assert(n == 3); '
   'for (int k = 0; k < 30; ++k) security_row(bss("Hotspot", (uint8_t)(10 + k), rsn(4, {4}, {2}, 0))); assert(rows.size() == 1 + 2 * 16);',
 'malformed RSN (short)': 'gLc = 8192; net_start(); security_row(bss("Hotspot", 6, {48, 3, 1, 0, 0})); assert(has("rsn bad"));',
}
if A7:
    pad = 'std::vector<uint8_t> pad; for (int k = 0; k < N; ++k) { pad.push_back(221); pad.push_back(200); pad.insert(pad.end(), 200, 0x11); } '
    cases.update({
     'A7 bit 16384: a 450-byte record kept whole': 'gLc = 8192|16384; net_start(); ' + pad.replace('N', '2') + 'security_row(bss("HomeRouter", 7, cat({rsn(4, {4}, {2}, 0), pad}))); '
       'assert(has("[w7] scan records: up to 1024 element bytes")); assert(has(", whole elements")); assert(!has("cut"));',
     'A7 bit 16384: cut at the 1024-byte copy': 'gLc = 8192|16384; net_start(); ' + pad.replace('N', '5') + 'security_row(bss("HomeRouter", 8, cat({rsn(4, {4}, {2}, 0), pad}))); '
       'assert(has("elements 1024 bytes, last element cut (at the 1024-byte limit)"));',
     'A7 mode 63479: the router shape (mixed, TKIP group)': 'gLc = 63479; net_start(); security_row(bss("HomeRouter", 9, cat({rsn(2, {4, 2}, {2}, 0), wpa1(2, {4, 2})}))); '
       'assert(has("[w7] mixed WPA/WPA2: TKIP allowed as the group cipher only")); assert(has("rsn g2 p4,2 a2 c0000; wpa1 g2 p4,2 a2; wps 0 rsnxe 0"));',
     'A7 bits off (A6 mode 14327): no [w7] row, 384-byte copy': 'gLc = 14327; net_start(); ' + pad.replace('N', '2') + 'security_row(bss("HomeRouter", 10, cat({rsn(4, {4}, {2}, 0), pad}))); '
       'assert(!has("[w7]")); assert(has("elements 384 bytes, last element cut (at the 384-byte limit)"));',
    })
if 'gBpfTaps = (lc & 524288) != 0;' in src:
    cases.update({
     'A9 bit 524288: taps on, one [w9b] row': 'gLc = 784375; net_start(); assert(gBpfTaps); assert(has("[w9b] bpf taps on"));',
     'A9 bit off (A8 mode 260087): taps off, no [w9b] row': 'gLc = 260087; net_start(); assert(!gBpfTaps); assert(!has("[w9b]"));',
    })
d = Path(tempfile.mkdtemp(prefix='w5s-')); fails = 0
for name, case in cases.items():
    (d / 'c.cpp').write_text(prog.replace('  // CASE\n', '  ' + case + '\n'))
    r = subprocess.run(['c++', '-std=c++17', '-Wall', '-Werror', '-Wno-unused-function', str(d / 'c.cpp'), '-o', str(d / 'c')], capture_output=True, text=True)
    if r.returncode: print('COMPILE FAIL', name); print(r.stderr[-2500:]); sys.exit(1)
    p = subprocess.run([str(d / 'c')], capture_output=True, text=True); ok = p.returncode == 0
    print(('PASS: ' if ok else 'FAIL: ') + name); fails += not ok
    if not ok or name.startswith('WPA/WPA2'): print(p.stdout, p.stderr[-800:])
if fails: sys.exit(f'FAIL check-wifi-security-rows ({fails} of {len(cases)})')
print(f'PASS check-wifi-security-rows ({len(cases)} cases)')
