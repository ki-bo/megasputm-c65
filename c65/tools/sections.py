#!/usr/bin/env python3
"""Section sizes of a link against the memory map: the memories summary of the ln6502 list file.

  sections.py X.lst
"""
import re
import sys


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    text = open(sys.argv[1]).read()
    block = text.split("Memories summary")[1].split("Sections summary")[0]
    print("%-14s %-17s %6s %6s %6s" % ("memory", "range", "size", "used", "free"))
    for line in block.splitlines():
        m = re.match(r"^(\S+)\s+([0-9a-f]{8})-([0-9a-f]{8})\s+([0-9a-f]{8})\s+([\d.]+)%\s+\S+\s+(\S+)$", line)
        if not m:
            continue
        name, lo, hi, size, pct, free = m.groups()
        size = int(size, 16)
        used = round(size * float(pct) / 100)
        free = 0 if free == "none" else int(free, 16)
        print("%-14s %s-%s %6d %6d %6d" % (name, lo[-6:], hi[-6:], size, used, free))


if __name__ == "__main__":
    main()
