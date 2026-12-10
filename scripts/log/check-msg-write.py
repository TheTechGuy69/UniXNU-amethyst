#!/usr/bin/env python3
"""W2c host check of BootLog.c msg_write (the incremental message-area write): the real function, extracted from BootLog.c, against a model
medium. After every round the medium's message area must equal the round's full buffer (the text, NUL-padded), whatever the round:
text growing, a failed write, nothing new, the kernel buffer wrapping (shifting text of the same length). Also counts the blocks written."""
import re, subprocess, sys, tempfile
from pathlib import Path
KIT = Path(__file__).resolve().parent
src = (KIT / 'BootLog.c').read_text()
fn = re.search(r'static uint32_t msg_written;.*?\n}\n', src, re.S)
enum = re.search(r'enum \{LogBlock = (\d+), LogMsgFirst = (\d+), LogMsgBlocks = (\d+), LogSlotFirst = (\d+),', src)
if not fn or not enum: sys.exit('FAIL check-msg-write: msg_write or the layout enum not found in BootLog.c')
block, first, blocks, slot_first = map(int, enum.groups())
if (block, first, blocks, slot_first) != (4096, 1, 1024, 1025): sys.exit(f'FAIL check-msg-write: layout {enum.groups()}, expected 4096/1/1024/1025')
test = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum {LogBlock = 4096, LogMsgFirst = 1, LogMsgBlocks = 1024};
struct boot_log_msgbuf {int msg_magic, msg_size, msg_bufx, msg_bufr; char *msg_bufc;};
static struct boot_log_msgbuf kmsg; static struct boot_log_msgbuf *msgbufp = &kmsg;
static uint8_t medium[(LogMsgFirst + LogMsgBlocks) * LogBlock]; static uint8_t *boot_log_buffer;
static int fail_next; static unsigned long blocks_written, writes;
static int native_ufs_log_write(uint64_t lba, uint32_t n, const void *data) {
    if (lba < LogMsgFirst || lba + n > LogMsgFirst + LogMsgBlocks || !n) {printf("FAIL: write outside the message area %llu+%u\n", (unsigned long long)lba, n); exit(1);}
    if (fail_next) {fail_next = 0; memset(medium + lba * LogBlock, 0xEE, (size_t)n * LogBlock); return 0;}   // a failed write may leave junk
    memcpy(medium + lba * LogBlock, data, (size_t)n * LogBlock); blocks_written += n; ++writes; return 1;
}
FN
static int fails;
static void round_(const char *what, uint32_t bytes, int expect_ok) {
    const int ok = msg_write(bytes);
    if (ok != expect_ok) {printf("FAIL %s: ok=%d\n", what, ok); ++fails;}
    if (ok && memcmp(medium + LogMsgFirst * LogBlock, boot_log_buffer, (size_t)LogMsgBlocks * LogBlock)) {printf("FAIL %s: medium != buffer\n", what); ++fails;}
}
static void fill(uint32_t bytes, uint8_t seed) {
    memset(boot_log_buffer, 0, (size_t)LogMsgBlocks * LogBlock);
    for (uint32_t i = 0; i < bytes; ++i) boot_log_buffer[i] = (uint8_t)('a' + (i * 7u + seed) % 26u);
}
int main(void) {
    boot_log_buffer = malloc((size_t)LogMsgBlocks * LogBlock);
    kmsg.msg_size = LogMsgBlocks * LogBlock;
    fill(10000, 0); round_("first round (full write)", 10000, 1);
    if (blocks_written != LogMsgBlocks) {printf("FAIL first round wrote %lu blocks\n", blocks_written); ++fails;}
    unsigned long before = blocks_written;
    fill(30000, 0); round_("growth", 30000, 1);
    if (blocks_written - before != 6) {printf("FAIL growth wrote %lu blocks, expected 6 (blocks 2..7)\n", blocks_written - before); ++fails;}
    before = blocks_written; fill(30000, 0); round_("nothing new", 30000, 1);
    if (blocks_written != before) {printf("FAIL nothing new wrote %lu blocks\n", blocks_written - before); ++fails;}
    fill(50000, 0); fail_next = 1; round_("failed write", 50000, 0);
    before = blocks_written; fill(60000, 0); round_("after a failure (full rewrite)", 60000, 1);
    if (blocks_written - before != LogMsgBlocks) {printf("FAIL after a failure wrote %lu blocks\n", blocks_written - before); ++fails;}
    for (uint32_t b = 61000; b < 4000000; b += 123457) {fill(b, 0); round_("growing", b, 1);}
    fill(LogMsgBlocks * LogBlock, 0); round_("kernel buffer full", LogMsgBlocks * LogBlock, 1);
    before = blocks_written; fill(LogMsgBlocks * LogBlock, 5); round_("wrapping (shifted, same length)", LogMsgBlocks * LogBlock, 1);
    if (blocks_written - before != LogMsgBlocks) {printf("FAIL wrapping wrote %lu blocks\n", blocks_written - before); ++fails;}
    // a smaller kernel buffer (an old msgbuf= boot-arg) that wraps below the area: same length, shifted text
    kmsg.msg_size = 1048576; msg_written = 0;
    fill(1048576, 1); round_("1 MiB kernel buffer full", 1048576, 1);
    before = blocks_written; fill(1048576, 9); round_("1 MiB kernel buffer wrapping", 1048576, 1);
    if (blocks_written - before != LogMsgBlocks) {printf("FAIL 1 MiB wrapping wrote %lu blocks\n", blocks_written - before); ++fails;}
    if (fails) return 1;
    printf("PASS check-msg-write: medium = buffer after every round (growth writes only new blocks, failure and wrap rewrite all), %lu writes\n", writes);
    return 0;
}
'''.replace('FN', fn.group(0))
with tempfile.TemporaryDirectory() as t:
    c = Path(t) / 'm.c'; c.write_text(test)
    subprocess.run(['clang', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-o', Path(t) / 'm', c], check=True)
    r = subprocess.run([Path(t) / 'm'], capture_output=True, text=True)
    print(r.stdout.strip())
    sys.exit(r.returncode)
