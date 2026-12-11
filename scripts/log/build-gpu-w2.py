#!/usr/bin/env python3
"""W2 (PLAN-wifi.md sections 32-33): amethyst-wifi=5 = the W0b survey, then AmethystWifiW1.cpp's amethyst_wifi_w2_run: W1's steps to WLFW
(firmware read now also hashes every pinned bdwlan.b* + regdb.bin), the VRM votes smpb3/smpb1/smpb2 968/1856/1256 mV through TCS 1 (every
command acknowledged), S1J (PMR735B GPIO1, apid 56) only after all 3 rails are acknowledged and only from 80 01 01 04 00 80, the WLFW QMI
handshake (ind_register, host_cap, cap, device_info, CPR within 850..1050 mV, regdb, board file by board id, EEPROM caldata) to FW_READY,
"AMETHYST WIFI: w2 done ...", then the WPSS is serviced for the boot (10 ms, heartbeat every 60 s).
Host tests: check-wifi-w2.c (engine, command gate, rails = live.dtb minimums, S1J model arbiter, CPR, board names, QMI bytes, the handshake
against a model WLFW server over the real GLINK/QRTR libraries; ASan/UBSan) and its mutants (each must fail). Then build-gpu-w1.py with the
touch output touch-build-w2 (W1 tests + mutants, W1 source proof, N3b chain with the W2 source counts, touch archive, W1 object proof: still
4 guarded store sites and one SMC). Proofs here: W2 source (the TCS gate in rscStore, no trigger after a refused store, S1J only through the
hook after the VRM step, no new window in AmethystWifiW1.cpp, no SMMU/register-window/GICD mapping, QMI only to the WLFW node:port, W2 only
after pin_verdict=1 fw_verdict=1) and the W2 object facts (W0: 2 str sites; W1: no PAS shutdown constant, no new store site)."""
import os, re, struct, subprocess, sys, tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g']
HDR = KIT / 'AmethystWifiW2.h'
LIBS = ['QcomGlink.c', 'QcomQrtr.c']
TOUCH_OUT = os.environ.get('AMETHYST_W2_TOUCH_OUT', 'touch-build-w2')   # build-gpu-w3.py: touch-build-w3
MUTANTS = [
    ('engine continues after a failure', 'if (rc == 0) continue;', 'if (rc == 0 || s < 26) continue;'),
    ('DSP STATE UNKNOWN from a later step', '#define AW2_FIRST_PAS 9u', '#define AW2_FIRST_PAS 10u'),
    ('crash reason from a later step', 'if (s >= 12 && io->crash)', 'if (s >= 13 && io->crash)'),
    ('unknown flag never set', 'r->unknown = 1;', ''),
    ('smpb1 at asteroids 1872 mV', '{968u, 1856u, 1256u}', '{968u, 1872u, 1256u}'),
    ('rail enable before mode', 'addr[0] = base + 8u; value[0] = AW2_VRM_HPM;', 'addr[0] = base + 4u; value[0] = 1u;'),
    ('msgid not checked', 'if (field == 0) return value == AW2_MSGID_WRITE_RESPONSE;', 'if (field == 0) return 1;'),
    ('command address not checked', '        if (!aw2_gate_has_addr(g, value)) return 0;\n', ''),
    ('command value not paired', 'return aw2_gate_has(g, g->slot_addr[slot], value);', 'return aw2_gate_has_addr(g, g->slot_addr[slot]);'),
    ('command slots widened', 'if (slot >= 4) return 0;', 'if (slot >= 8) return 0;'),
    ('S1J before all rails acked', 'if (acked != AW2_RAILS) {', 'if (acked < 2) {'),
    ('S1J owner not checked', ' && owner == 0 && map_word', ' && map_word'),
    ('S1J map word not checked', ' && map_word == AW2_S1J_MAP', ''),
    ('S1J apid not checked', 'return apid == (int)AW2_S1J_APID && owner', 'return owner'),
    ('S1J pre-state not checked', '    if (!pre) return -2;\n', ''),
    ('S1J allow-list widened', 'if (apid != AW2_S1J_APID) return 0;\n    for', 'if (apid) return 1;\n    for'),
    ('S1J cap widened', 'io->writes >= AW2_S1J_WRITES', 'io->writes >= 8u'),
    ('S1J status error ignored', '(*status & 0xeu) ? -5 : 0', '0'),
    ('S1J read-back ignored', '(back != aw2_s1j_val[k] || st != 0x80) ? -4 : 0', '0'),
    ('S1J continues after a failure', '        if (bad) return bad;\n', ''),
    ('S1J set state not checked', 'return set ? 0 : -4;', 'return 0;'),
    ('CPR minimum open', 'if (mv < AW2_CPR_MIN || mv > AW2_CPR_MAX) return -34;', 'if (mv > AW2_CPR_MAX) return -34;'),
    ('CPR maximum open', ' || mv > AW2_CPR_MAX) return -34;', ') return -34;'),
    ('CPR vote above live.dtb max', '    if (v > AW2_CX_DT_MAX) return -35;   // above', '    // (removed) above'),
    ('CPR no floor', 'const uint32_t v = mv > AW2_CX_FLOOR ? mv : AW2_CX_FLOOR;', 'const uint32_t v = mv;'),
    ('PDC no floor', '*pdc = mv > AW2_PDC_FLOOR ? mv : AW2_PDC_FLOOR;', '*pdc = mv;'),
    ('CPR absent stops', 'if (!valid) return 1;', 'if (!valid) return -34;'),
    ('0xFF not mapped to bdwlan.elf', '    if (id == 0xffu) {memcpy(out, AW2_DEFAULT_BOARD, sizeof AW2_DEFAULT_BOARD); return 1;}\n', ''),
    ('board id out of range accepted', '    if (id > 0xfffu) return -1;\n', ''),
    ('default board need not be ELF', 'if (s->bdf_type != AW2_BDF_ELF) {q->log', 'if (0) {q->log'),
    ('board three digits from 0x101', 'if (id >= 0x100u) out[n++]', 'if (id > 0x100u) out[n++]'),
    ('client id wrong', '#define AW2_QMI_CLIENT_ID 0x4b4e454cu', '#define AW2_QMI_CLIENT_ID 0x4c454e4bu'),
    ('request_mem asked', 'aw2_tlv8(b, 0x18, 1); aw2_tlv8(b, 0x1B, 1);', 'aw2_tlv8(b, 0x16, 1); aw2_tlv8(b, 0x18, 1); aw2_tlv8(b, 0x1B, 1);'),
    ('nm_modem global reset', '#define AW2_NM_PME_D3COLD 0x10u', '#define AW2_NM_PME_D3COLD 0x18u'),
    ('M3 offered', 'aw2_tlv8(b, 0x14, 1); aw2_tlv8(b, 0x1A, 0);', 'aw2_tlv8(b, 0x14, 1); aw2_tlv8(b, 0x16, 1); aw2_tlv8(b, 0x1A, 0);'),
    ('data length prefix 1 byte', 'aw2_put16(b, 2 + len); aw2_put16(b, len);', 'aw2_put16(b, 1 + len); aw2_put8(b, len);'),
    ('end flag never set', 'const uint32_t end = eeprom || n == remaining;', 'const uint32_t end = eeprom;'),
    ('total_size = file size', 'aw2_msg_bdf(&b, s->txn, s->board_id, remaining, seg,', 'aw2_msg_bdf(&b, s->txn, s->board_id, len, seg,'),
    ('segment id not advanced', 'remaining -= n; at += n; ++seg;', 'remaining -= n; at += n;'),
    ('segment size 4096', '#define AW2_SEGMENT 6144u', '#define AW2_SEGMENT 4096u'),
    ('EEPROM size wrong', '#define AW2_EEPROM_BYTES 64u', '#define AW2_EEPROM_BYTES 32u'),
    ('ELF board data not detected', 'AW2_BDF_ELF : AW2_BDF_BIN;', 'AW2_BDF_BIN : AW2_BDF_BIN;'),
    ('caldata without eeprom', 'if (!s->eeprom_valid || !s->eeprom_timeout) {', 'if (0) {'),
    ('regdb transport failure continues', 'return rc == -22 || rc == -74 ? 0 : rc;', 'return 0;'),
    ('regdb refusal stops', 'return rc == -22 || rc == -74 ? 0 : rc;', 'return rc;'),
    ('missing board info stops at cap', '    return 0;\n}\nstatic inline int aw2_step_device_info', '    return s->board_valid ? 0 : -61;\n}\nstatic inline int aw2_step_device_info'),
    ('no eeprom timeout stops at caldata', 'icnss2 sends none)\\n");\n        return 0;', 'icnss2 sends none)\\n");\n        return -2;'),
    ('bar size not checked', ' || s->bar_size != AW2_BAR_SIZE) rc = -34;', ') rc = -34;'),
    ('result failure ignored', 'return *result == 0 ? 0 : 1;', 'return 0;'),
    ('TLV length bound gone', '        if (n > m->len - at - 3) return 0;\n', ''),
    ('fw-ready not waited', 'int rc = q->wait_ind(q->ctx, AW2_FW_READY_MS, &which, &after);', 'int rc = 0;'),
    ('any indication accepted as ready', '    if (!rc && which != AW2_QMI_FW_INIT_DONE_IND && which != AW2_QMI_FW_READY_IND) rc = -74;\n', ''),
    ('FW_INIT_DONE not accepted', 'which != AW2_QMI_FW_INIT_DONE_IND && which != AW2_QMI_FW_READY_IND', 'which != AW2_QMI_FW_READY_IND'),
    ('servicing ignores fatal', '    if (slave & 1u) return -5;           // fatal\n', ''),
    ('servicing ignores ready loss', '    if (!(slave & 2u)) return -6;        // ready bit gone\n', ''),
    ('resume names the sender', 'aw2_w32(p + 36, local_node);', 'aw2_w32(p + 36, to_node);'),
    ('port packet size unchecked', 'return rx->size <= n - AW2_QRTR_HEADER ? 1 : -1;', 'return 1;'),
    ('client packet for any port', 'aw2_le32(d + 28) != AW2_CLIENT_PORT) return 0;', 'aw2_le32(d + 28) == 0x7fffffffu) return 0;'),
]


def compile_run(src_dir, out):
    relax = [] if src_dir == KIT else ['-Wno-unused-parameter', '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-unused-function']
    subprocess.run(['clang', '-Wall', '-Wextra', '-Werror', *relax, *SAN, '-I', src_dir, '-I', KIT, src_dir / 'check-wifi-w2.c',
                    *[KIT / l for l in LIBS], '-o', out], check=True, capture_output=True, text=True)
    return subprocess.run([out], capture_output=True, text=True, timeout=300)


with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
    t = Path(tmp)
    r = compile_run(KIT, t / 'cw2')
    if r.returncode: print(r.stdout, r.stderr); raise SystemExit('check-wifi-w2 failed')
    print(r.stdout.strip(), flush=True)
    base = HDR.read_text()
    caught = 0
    for i, (what, old, new) in enumerate(MUTANTS):
        if base.count(old) != 1: raise SystemExit(f'mutant "{what}": anchor found {base.count(old)} times (header changed?)')
        d = t / f'm{i}'; d.mkdir()
        (d / 'AmethystWifiW2.h').write_text(base.replace(old, new))
        (d / 'check-wifi-w2.c').write_text((KIT / 'check-wifi-w2.c').read_text())
        try:
            m = compile_run(d, d / 'cw2')
            ok = m.returncode != 0
        except subprocess.CalledProcessError:
            print(f'  mutant {i + 1:2} {what}: DOES NOT COMPILE (proves nothing; fix the mutant)', flush=True)
            continue
        except subprocess.TimeoutExpired:
            ok = True   # a hang is a failure of the mutated code
        print(f'  mutant {i + 1:2} {what}: {"caught" if ok else "SURVIVED"}', flush=True)
        caught += ok
    if caught != len(MUTANTS): raise SystemExit(f'check-wifi-w2: {len(MUTANTS) - caught} mutants survived or did not compile')
    print(f'PASS check-wifi-w2 mutants: {caught}/{len(MUTANTS)} caught', flush=True)


# ---- W2 source proof
def strip(path):
    text = path.read_text()
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    return re.sub(r'//[^\n]*', '', text)
w1 = strip(KIT / 'AmethystWifiW1.cpp')
w0 = strip(KIT / 'AmethystWifiW0.cpp')
w2h = strip(HDR)
rsc = w1.split('void rscStore(uint32_t off, uint32_t v) {', 1)[1].split('\n}\n', 1)[0]
if 'aw2_cmd_store_ok(&gGate, off - lo,' not in rsc or 'if (!cmd || !aw1_rsc_store_ok(' not in rsc: raise SystemExit('rscStore does not apply the command gate')
if w1.count('rscStore(AW1_RSC_TCS_OFFSET + writes[i].offset, writes[i].value);') != 5: raise SystemExit('RSC store loops changed')
if len(re.findall(r'for \(unsigned i = 0; i < (?:n|w) && gRefused == refused; \+\+i\) rscStore', w1)) != 2:
    raise SystemExit('a request loop does not stop at the first refused store (the trigger could follow)')
if w1.count('withRange(') != 1: raise SystemExit('AmethystWifiW1.cpp maps a window outside Win::open')
for bad in ('0x15000000', 'IOMapper', '0x17100000', '0x17a10000', 'SHUTDOWN', '0x42000206', 'val: off', 'qcom_smp2p_set('):
    if bad in w1 or bad in w2h: raise SystemExit(f'W2 source contains "{bad}"')
if 'gHooks->s1j(gRailsAcked)' not in w1 or w1.count('->s1j(') != 1: raise SystemExit('S1J not reached exactly once, through the hook, with the acked count')
vrm = w1.split('int sVrm(void *) {', 1)[1].split('\n}\n', 1)[0]
if 'if (rc || acked != 3) return rc ? rc : -110;' not in vrm: raise SystemExit('sVrm does not stop on an unacknowledged rail')
if 'aw2_rail_cmds(gRail[i].address, aw2_rail_mv[i], a, v);' not in vrm: raise SystemExit('sVrm votes something other than the rail table')
cx = w1.split('int qCxVote(void *, uint32_t mv) {', 1)[1].split('\n}\n', 1)[0]
if 'gRail[0].address' not in cx: raise SystemExit('the CPR vote is not smpb3')
qs = w1.split('int qSend(void *, const uint8_t *msg, uint32_t len) {', 1)[1].split('\n}\n', 1)[0]
if 'gCl.wlfw_node, gCl.wlfw_port' not in qs: raise SystemExit('QMI not sent to the WLFW node:port')
if w1.count('gCl.wlfw_node = ') != 1 or 'gCl.wlfw_node = gQrtr.remote[at].node; gCl.wlfw_port = gQrtr.remote[at].port;' not in w1:
    raise SystemExit('the client destination is not taken from the WLFW announcement only')
if not re.search(r'if \(gMode == 5\) \{\n\s+if \(pv != 1 \|\| fv != 1\)', w0): raise SystemExit('W2 does not require pin_verdict=1 and fw_verdict=1')
if w0.count('aw2_s1j_run(') != 1 or w0.count('withRange(AW2_S1J_CHANNEL_PA, 0x1000)') != 1: raise SystemExit('S1J path not exactly once')
s1j = w0.split('int w2S1j(unsigned acked) {', 1)[1].split('\n}\n', 1)[0]
if 'if (acked != AW2_RAILS)' not in s1j.split('withRange(AW2_S1J_CHANNEL_PA', 1)[0]: raise SystemExit('w2S1j maps the channel page before checking the rails')
if 'core.open(AW0_SPMI_CORE, 0x3000) && cnfg.open(AW0_SPMI_CNFG, 0x1000)' not in s1j: raise SystemExit('w2S1j does not read the APID map/owner read-only')
fwr = w0.split('int w1Firmware(Aw1Fw *fw) {', 1)[1].split('\nconst Aw1Hooks gW1Hooks', 1)[0]
if 'w1ReadPinned(vol, table, k.count, name, cluster, sha, &f.data, &f.size)' not in fwr: raise SystemExit('board files not read through w1ReadPinned (size + SHA-256)')
print('PASS W2 source proof: TCS command gate in rscStore, no trigger after a refused store, 1 window helper, no SMMU/bar/GICD map, no PAS '
      'shutdown, VRM = the rail table with every command acked, S1J once through the hook after the acks (map/owner re-read read-only), '
      'CPR = smpb3, QMI only to the announced WLFW node:port, W2 only after pin_verdict=1 fw_verdict=1, board files pinned + hashed', flush=True)

# ---- W2c: the 4 MiB message area. The kernel patch is in the series; BootLog.o is rebuilt from BootLog.c (the image links the prebuilt
# object) and its incremental message write is host-checked.
series = (KIT.parents[1] / 'patches/xnu/series').read_text().split()
if 'amethyst-msgbuf-4m.patch' not in series: raise SystemExit('amethyst-msgbuf-4m.patch is not in patches/xnu/series')
patch = (KIT.parents[1] / 'patches/xnu/amethyst-msgbuf-4m.patch').read_text()
if '+#define MAX_MSG_BSIZE   (4*1024*1024)' not in patch or '+\t\t(void) log_setsize(MAX_MSG_BSIZE);' not in patch:
    raise SystemExit('amethyst-msgbuf-4m.patch changed: no 4 MiB cap or no default allocation')
for step in ('build-log.py', 'check-msg-write.py'):
    if subprocess.run([sys.executable, KIT / step]).returncode: raise SystemExit(f'{step} failed')
bl = KIT / 'BootLog.o'
if subprocess.run(['llvm-nm', bl], capture_output=True, text=True, check=True).stdout.count(' msg_write') == 0 and b'msg_write' not in bl.read_bytes():
    raise SystemExit('BootLog.o has no msg_write: not rebuilt from the W2c source')
print('PASS W2c log: amethyst-msgbuf-4m.patch in the series (4 MiB cap, 4 MiB default), BootLog.o rebuilt (msg area 1024 blocks, slots at '
      '1025), incremental message write host-checked', flush=True)

# ---- W1's chain with the W2 touch output (W1 tests + mutants, W1 source proof, N3b chain, touch archive, W1 object proof)
rc = subprocess.run([sys.executable, KIT / 'build-gpu-w1.py'], env=dict(os.environ, AMETHYST_W1_TOUCH_OUT=TOUCH_OUT)).returncode
if rc: raise SystemExit(f'build-gpu-w1.py (touch {TOUCH_OUT}) failed: {rc}')

# ---- W2 object facts
def run(*cmd): return subprocess.run([str(c) for c in cmd], capture_output=True, text=True, check=True).stdout
w0o, w1o = KIT / TOUCH_OUT / 'AmethystWifiW0.touch.o', KIT / TOUCH_OUT / 'AmethystWifiW1.touch.o'
d0 = run('llvm-objdump', '-d', '--no-show-raw-insn', w0o).splitlines()
s0 = [l for i, l in enumerate(d0) if re.search(r'\bdsb\s+sy\b', l) and i and re.search(r'\bstr\s', d0[i - 1])]
if len(s0) != 2: raise SystemExit(f'W0 object: {len(s0)} str+dsb store sites, expected 2 (observer command, channel write)')
raw = w1o.read_bytes()
if raw.count(struct.pack('<I', 0x42000206)): raise SystemExit('0x42000206 in the W1/W2 object')
if not raw.count(b'AMETHYST WIFI: w2 done verdict=%d'): raise SystemExit('the w2 done line is not in the object')
print('PASS W2 object facts: W0 object 2 store sites, W1/W2 object without the PAS shutdown id, the done line present '
      '(the 4 guarded store sites and the one SMC branch: W1 object proof above)', flush=True)
