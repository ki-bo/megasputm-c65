#!/usr/bin/env python3
"""ELF of ln6502 to a PRG: load address of the lowest segment, gaps filled with zero.

  elf2prg.py X.elf X.prg
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check4510


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    segs = sorted(check4510.elf_segments(open(sys.argv[1], "rb").read()))
    base = segs[0][0]
    image = bytearray()
    for addr, data in segs:
        assert addr >= base + len(image), "overlapping segments at %04x" % addr
        image += bytes(addr - base - len(image)) + data
    open(sys.argv[2], "wb").write(bytes([base & 0xff, base >> 8]) + image)
    print("%s: load $%04x, %d bytes" % (sys.argv[2], base, len(image)))


if __name__ == "__main__":
    main()
