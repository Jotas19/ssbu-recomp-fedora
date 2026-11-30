"""Checks the 13.0.2 entries of runtime/game_addr.h against a 13.0.2 build (Linux/Fedora port, 2026-10-15).

    python tools/port/ga_check.py <build>/binaries/game/main.elf <build>/work/gen_eh_o2

Each 13.0.4 address the runtime names has a kind; the 13.0.2 address of game_addr.h must show the same thing in the
13.0.2 code:
    fn    a lifted function starts there (gen_eh_o2/funcs.h)
    ret   a return address: the instruction before it is a BL / BLR (and, for `ret=<target>`, a BL to that address)
    call  the instruction itself is a BL / BLR
    pad   a landing pad (a resume entry of the lifted code)
    end   the next function after the given start
    data  the lifted code builds the address (ADRP page + offset) at least `min` times
    word  the 32-bit instruction word at the address
Exit code 0 when every entry holds.
"""
import os
import re
import struct
import sys

BASE = 0x7100000000
FILE_OFF = 0x1000

# 13.0.4 address -> (13.0.2 address, kind, argument)
CHECKS = [
    (0x710392dce0, 0x710392d8e0, 'fn', None), (0x710392e590, 0x710392e190, 'fn', None),
    (0x71039a4040, 0x71039a3c40, 'fn', None), (0x71039a3e70, 0x71039a3a70, 'fn', None),
    (0x71038faf00, 0x71038fab00, 'fn', None), (0x71038fae10, 0x71038faa10, 'fn', None),
    (0x71038faf40, 0x71038fab40, 'call', None), (0x71038fae7c, 0x71038faa7c, 'call', None),
    (0x71038697e0, 0x71038693e0, 'fn', None), (0x710386984c, 0x710386944c, 'call', None), (0x7103869874, 0x7103869474, 'pad', None),
    (0x7103828300, 0x7103827f00, 'fn', None), (0x710382b690, 0x710382b290, 'ret', None), (0x710382cb34, 0x710382c734, 'pad', None),
    (0x710382d0a0, 0x710382cca0, 'pad', None), (0x710382d1cc, 0x710382cdcc, 'pad', None),
    (0x7103839a10, 0x7103839610, 'fn', None), (0x7103839de8, 0x71038399e8, 'pad', None),
    (0x710366d1f0, 0x710366cdf0, 'ret', None), (0x710366d388, 0x710366cf88, 'ret', None),
    (0x71036f2814, 0x71036f2414, 'call', None), (0x71035b5c50, 0x71035b5850, 'fn', None), (0x7102d099c0, 0x7102d099a0, 'fn', None), (0x710386fc30, 0x710386f830, 'fn', None),
    (0x71035444c0, 0x7103544710, 'fn', None), (0x71035456d8, 0x7103545920, 'end', 0x7103544710), (0x710353e330, 0x710353e580, 'fn', None),
    (0x7101ea04d0, 0x7101ea04b0, 'fn', None), (0x71022b67d4, 0x71022b67b4, 'ret', 0x7101ea04b0),
    (0x7100047d20, 0x7100047d20, 'ret', None), (0x7100138534, 0x7100138534, 'ret', None), (0x71000382a0, 0x71000382a0, 'fn', None),
    (0x7100653240, 0x7100653240, 'fn', None), (0x7101788260, 0x7101788260, 'fn', None), (0x7101519430, 0x7101519430, 'word', 0x121f1828),
    (0x710147f330, 0x710147f330, 'fn', None), (0x71017df5f0, 0x71017df5f0, 'fn', None), (0x71017dfe50, 0x71017dfe50, 'fn', None),
    (0x71052c41b0, 0x71052c51b0, 'data', 10), (0x71052c4730, 0x71052c5730, 'data', 10), (0x71053097c0, 0x710530a7c0, 'data', 3),
    (0x7105309968, 0x710530a968, 'data', 3), (0x7105309985, 0x710530a985, 'data', 1), (0x710593c3c0, 0x710593d3c0, 'data', 3),
    (0x710593a440, 0x710593b440, 'data', 3), (0x71052a32d8, 0x71052a42d8, 'data', 3), (0x7104470aa8, 0x7104470aa8, 'data', 1),
]


def main():
    elf, gen = sys.argv[1], sys.argv[2]
    img = open(elf, 'rb').read()
    funcs = sorted(set(int(m, 16) for m in re.findall(r'\bf_(71[0-9a-f]{8})\b', open(os.path.join(gen, 'funcs.h')).read())))
    fset = set(funcs)
    pads, pages = set(), {}
    for name in os.listdir(gen):
        if not name.endswith('.c'):
            continue
        text = open(os.path.join(gen, name), errors='replace').read()
        pads.update(int(m, 16) for m in re.findall(r'case 0x(71[0-9a-f]{8})ULL', text))
        for m in re.finditer(r'= \(uint64_t\)\(0x(71[0-9a-f]{5}000)ULL\);\n[^\n]*\n?[^\n]*?\+ \(?(?:uint64_t\))?(\d+)(?:ULL|LL)', text):
            a = int(m.group(1), 16) + int(m.group(2))
            pages[a] = pages.get(a, 0) + 1

    def word(a):
        return struct.unpack_from('<I', img, a - BASE + FILE_OFF)[0]

    def bl_target(a):
        x = word(a)
        if x >> 26 == 0b100101:
            o = x & 0x3ffffff
            o -= (1 << 26) if o >> 25 else 0
            return a + 4 * o
        return 'blr' if (x & 0xfffffc1f) == 0xd63f0000 else None

    bad = 0
    for a04, a02, kind, arg in CHECKS:
        if kind == 'fn':
            ok, why = a02 in fset, 'function start'
        elif kind == 'call':
            ok, why = bl_target(a02) is not None, 'BL/BLR'
        elif kind == 'ret':
            t = bl_target(a02 - 4)
            ok, why = t is not None and (arg is None or t == arg), 'after BL%s' % (' %x' % arg if arg else '')
        elif kind == 'pad':
            ok, why = a02 in pads, 'landing pad'
        elif kind == 'end':
            nxt = next((f for f in funcs if f > arg), None)
            ok, why = nxt == a02, 'next function after %x' % arg
        elif kind == 'word':
            ok, why = word(a02) == arg, 'word %08x' % arg
        else:
            ok, why = pages.get(a02, 0) >= arg, 'built by the code >= %d times (%d)' % (arg, pages.get(a02, 0))
        bad += not ok
        print('%-4s %x -> %x  %-5s %s' % ('ok' if ok else 'BAD', a04, a02, kind, why))
    print('%d of %d entries hold' % (len(CHECKS) - bad, len(CHECKS)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
