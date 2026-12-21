#!/usr/bin/env python3
"""Labels of an ln6502 link in the format of VICE.

  labels4510.py X.elf X.lbl

Every symbol of the ELF symbol table (the compiler's local `?L` labels left out) as `al 00ADDR .name`.
"""
import re
import struct
import sys


def symbols(elf):
    d = open(elf, "rb").read()
    shoff, = struct.unpack_from("<I", d, 0x20)
    num, _ = struct.unpack_from("<HH", d, 0x30)
    sh = [struct.unpack_from("<10I", d, shoff + i * 40) for i in range(num)]
    st = [s for s in sh if s[1] == 2][0]
    stro = sh[st[6]]
    sym = {}
    for i in range(st[5] // 16):
        name, val = struct.unpack_from("<II", d, st[4] + i * 16)
        s = d[stro[4] + name:]
        sym[s[:s.index(0)].decode()] = val
    return sym


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sym = symbols(sys.argv[1])
    names = sorted((v, k) for k, v in sym.items() if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_.]*", k))
    with open(sys.argv[2], "w") as f:
        for v, k in names:
            f.write("al %06X .%s\n" % (v, k))
    print("%s: %d labels" % (sys.argv[2], len(names)))


if __name__ == "__main__":
    main()
