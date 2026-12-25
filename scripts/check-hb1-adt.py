#!/usr/bin/env python3
"""hb1: the generated Apple device tree has /buttons (home-button-type 2) and is otherwise what it is without that block.
Usage: check-hb1-adt.py [board.toml]   (default: this repo's). Runs the real generator, with and without UNIXNU_WLAN_NODE=1.
The chip id is a fake one; the real one is never read."""
import copy
import os
import struct
import sys
import tomllib
from pathlib import Path

sys.dont_write_bytecode = True   # the UniXNU checkout is only read
UNIXNU = Path.home() / 'unixnu/UniXNU'
sys.path.insert(0, str(UNIXNU / 'scripts'))
from unixnu import devicetree   # noqa: E402
from unixnu.profiles import merge   # noqa: E402

WANT = {'name': b'buttons\0', 'compatible': b'buttons\0', 'device_type': b'buttons\0',
        'button-names': b'hold\0voldown\0volup\0', 'home-button-type': struct.pack('<I', 2)}


def check(ok, what):
    if not ok:
        raise SystemExit(f'FAIL: {what}')


def decode(blob):
    """-> root node (name, [(property, length word, value)], [children]); the whole blob must be consumed."""
    def node(at):
        properties, children = struct.unpack_from('<II', blob, at)
        at += 8
        entries, kids = [], []
        for _ in range(properties):
            key, word = struct.unpack_from('<32sI', blob, at)
            length = word & 0x7fffffff   # the top bit is a flag, not part of the length
            at += 36
            check(at + length <= len(blob), 'truncated property')
            entries.append((key.split(b'\0')[0].decode(), word, blob[at:at + length]))
            at += (length + 3) & ~3
        for _ in range(children):
            child, at = node(at)
            kids.append(child)
        name = next((value for key, _, value in entries if key == 'name'), b'').rstrip(b'\0').decode()
        return (name, entries, kids), at

    root, end = node(0)
    check(end == len(blob), f'trailing bytes: parsed {end} of {len(blob)}')
    return root


def walk(node, path=''):
    yield path or '/', node
    for child in node[2]:
        yield from walk(child, f'{path}/{child[0]}')


def main():
    board_path = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / 'board.toml'
    profile = tomllib.loads((UNIXNU / 'profiles/os/ipados-17.7.11-21H461/profile.toml').read_text())
    board = tomllib.loads(board_path.read_text())
    bare = copy.deepcopy(board)
    bare.get('adt', {}).pop('buttons', None)
    dtb = UNIXNU / 'out/amethyst/ipados-17.7.11-21H461/amethyst/device-tree/hardware.dtb'
    devicetree.os.urandom = bytes   # the random-seed is the only run-to-run difference: zeros here
    for wlan in (False, True):
        os.environ.pop('UNIXNU_WLAN_NODE', None)
        if wlan:
            os.environ['UNIXNU_WLAN_NODE'] = '1'
        new, old = (decode(devicetree.generate(dtb, merge(profile, cfg), unique_chip_id='123456789abcdef0')) for cfg in (board, bare))
        found = [(path, node) for path, node in walk(new) if node[0] == 'buttons']
        check([path for path, _ in found] == ['/buttons'], f'/buttons must exist exactly once, found {[path for path, _ in found]}')
        _, entries, kids = found[0][1]
        check(not kids, '/buttons has children')
        check(sorted(entries) == sorted((key, len(value), value) for key, value in WANT.items()), f'/buttons properties: {entries}')
        rest = (new[0], new[1], [child for child in new[2] if child[0] != 'buttons'])
        check(rest == old, 'another node or property differs from the tree without the block')
        root = {key: value for key, _, value in new[1]}
        check(root['model'] == b'iPad7,1\0' and root['compatible'].startswith(b'J120AP\0'), 'root identity is not iPad7,1 / J120AP')
        check(any(node[0] == 'wlan' for _, node in walk(new)) == wlan, 'wlan node does not follow UNIXNU_WLAN_NODE')
        print(f'PASS hb1 UNIXNU_WLAN_NODE={int(wlan)}: /buttons once with 5 exact properties; {sum(1 for _ in walk(old))} other nodes identical; '
              'model iPad7,1')


if __name__ == '__main__':
    main()
