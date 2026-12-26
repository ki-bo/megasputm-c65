#!/usr/bin/env python3
"""4510 byte check on a linked ELF and its linker list file.

  check4510.py LINKED.elf LINKED.lst

Decodes every linked fragment of the text sections (`code*`, from the list file's cross reference) as 4510
instructions and fails (exit 1) on
  - the quad prefix $42 $42 (45GS02 Q operations),
  - the flat prefix $ea before a (zp),z instruction ($12 $32 ... $f2),
  - MEGA65 I/O: absolute operands of data accesses at $d048-$d07f (VIC-IV), $d640-$d6ff (hypervisor traps,
    SD controller), $d704-$d7ff (enhanced DMA lists, maths),
  - an opcode the decoder has no length for, or a text section whose fragments the list file does not
    cover completely (a hit would hide in the gap).
Non-text sections (data, switch tables) are not decoded. A hit is a missing rule in rewrite4510.py.
"""
import re
import struct
import sys


def lengths():
    """Instruction length of every 4510 opcode (65CE02 map)."""
    n = [1] * 256
    for op in range(256):
        g, b = op & 3, (op >> 2) & 7
        if g == 1:
            n[op] = [2, 2, 2, 3, 2, 2, 3, 3][b]
        elif g == 2:
            n[op] = [2, 2, 1, 3, 2, 2, 1, 3][b]
        elif g == 0:
            n[op] = [2, 2, 1, 3, 2, 2, 1, 3][b]
    n[0x00] = 1                                 # brk
    n[0x20] = n[0x22] = n[0x23] = 3             # jsr abs, (abs), (abs,x)
    n[0x40] = n[0x60] = 1                       # rti rts
    n[0x42] = n[0x43] = 1                       # neg asr a
    n[0x5c] = 1                                 # map
    n[0x62] = 2                                 # rts #
    n[0x82] = n[0xe2] = 2                       # sta/lda (d,sp),y
    n[0x02] = n[0x03] = 1                       # cle see
    n[0xf4] = n[0xfc] = 3                       # phw #, phw abs
    n[0x44] = n[0x54] = 2                       # asr zp, zp,x
    for op in (0x13, 0x33, 0x53, 0x73, 0x83, 0x93, 0xb3, 0xd3, 0xf3, 0x63):
        n[op] = 3                               # long branches, bsr
    for op in (0xa3, 0xc3, 0xe3):
        n[op] = 2                               # ldz #, dew, inw
    for op in (0x8b, 0x9b, 0xab, 0xbb, 0xcb, 0xeb):
        n[op] = 3                               # sty abs,x stx abs,y ldz abs, abs,x asw row
    for op in range(0x0b, 0x100, 0x10):
        if op not in (0x8b, 0x9b, 0xab, 0xbb, 0xcb, 0xeb):
            n[op] = 1                           # tsy inz tys dez taz tab tza tba phz plz
    for op in range(0x07, 0x100, 0x10):
        n[op] = 2                               # rmb smb
    for op in range(0x0f, 0x100, 0x10):
        n[op] = 3                               # bbr bbs
    for op in (0x80, 0x10, 0x30, 0x50, 0x70, 0x90, 0xb0, 0xd0, 0xf0):
        n[op] = 2                               # bra and the 8 bit branches
    n[0x89] = 2
    return n


LEN = lengths()
ZPZ = {0x12, 0x32, 0x52, 0x72, 0x92, 0xb2, 0xd2, 0xf2}      # (zp),z
# data accesses with an absolute operand (not jmp/jsr/map): group 01 abs/abs,x/abs,y, shifts, loads, stores
ABS_DATA = {0x0d, 0x1d, 0x19, 0x2d, 0x3d, 0x39, 0x4d, 0x5d, 0x59, 0x6d, 0x7d, 0x79, 0x8d, 0x9d, 0x99, 0xad, 0xbd,
            0xb9, 0xcd, 0xdd, 0xd9, 0xed, 0xfd, 0xf9, 0x0e, 0x1e, 0x2e, 0x3e, 0x4e, 0x5e, 0x6e, 0x7e, 0x8e, 0x9e,
            0xae, 0xbe, 0xce, 0xde, 0xee, 0xfe, 0x0c, 0x1c, 0x2c, 0x3c, 0x8c, 0x9c, 0xac, 0xbc, 0xcc, 0xec, 0x8b,
            0x9b, 0xab, 0xbb, 0xcb, 0xeb, 0xfc}


def io_hit(addr):
    return (0xd048 <= addr <= 0xd07f or 0xd640 <= addr <= 0xd6ff or 0xd704 <= addr <= 0xd7ff)


def elf_segments(d):
    phoff, = struct.unpack_from("<I", d, 0x1c)
    entsize, num = struct.unpack_from("<HH", d, 0x2a)
    segs = []
    for i in range(num):
        t, off, vaddr, paddr, filesz, memsz, flags, align = struct.unpack_from("<8I", d, phoff + i * entsize)
        if t == 1 and filesz:
            segs.append((vaddr, d[off:off + filesz]))
    return segs


def fragments(lst):
    """(section, start, end) of every text fragment named in the cross reference, and the section sizes."""
    frags = set()
    for m in re.finditer(r"(?:in section|Section) '([^']+)'\s*\n?\s*placed at address ([0-9a-f]+)-([0-9a-f]+)", lst):
        frags.add((m.group(1), int(m.group(2), 16), int(m.group(3), 16)))
    return sorted(f for f in frags if f[0].startswith("code"))


def summary_text_bytes(lst):
    """Total bytes of text sections by the list file's section summary (same name may recur)."""
    a = lst.index("Sections summary")
    b = lst.index("Placement rules")
    total = {}
    for m in re.finditer(r"^(code\w*)\s+[0-9a-f]+-[0-9a-f]+\s+([0-9a-f]+)\s", lst[a:b], re.M):
        total[m.group(1)] = total.get(m.group(1), 0) + int(m.group(2), 16)
    return total


def segment_picker(lst, segs):
    """Several memories may share an address range (the code windows at $2000): a fragment's bytes come from the
    segment of its own memory. Memory by the sections summary (name, start), segment by start address and the
    memory's used bytes (memories summary), or the bytes of its sections where a segment has exactly as many."""
    mems = {}
    a = lst.index("Memories summary")
    for m in re.finditer(r"^(\S+)\s+([0-9a-f]{8})-([0-9a-f]{8})\s+([0-9a-f]{8})\s+([\d.]+)%", lst[a:], re.M):
        mems[m.group(1)] = (int(m.group(2), 16), int(m.group(3), 16), int(m.group(4), 16) * float(m.group(5)) / 100)
    for m in re.finditer(r"^\s+> (\S+)\s+([0-9a-f]{8})-([0-9a-f]{8})\s+([0-9a-f]{8})\s+([\d.]+)%", lst[a:], re.M):
        mems[m.group(1)] = (int(m.group(2), 16), int(m.group(3), 16), int(m.group(4), 16) * float(m.group(5)) / 100)
    owner = []
    a = lst.index("Sections summary")
    b = lst.index("Placement rules")
    exact = {}                                   # bytes of a memory's sections: the percentage is rounded to 8 bytes of 8 KB
    for m in re.finditer(r"^(\S+)\s+([0-9a-f]{8})-([0-9a-f]{8})\s+([0-9a-f]{8})\s+(\S+)\s", lst[a:b], re.M):
        owner.append((m.group(1), int(m.group(2), 16), int(m.group(3), 16), m.group(5)))
        exact[m.group(5)] = exact.get(m.group(5), 0) + int(m.group(4), 16)

    def pick(name, start):
        near = [sg for sg in segs if sg[0] <= start < sg[0] + len(sg[1])]
        if len(near) == 1:
            return near[0]
        mem = next(o[3] for o in owner if o[0] == name and o[1] <= start <= o[2])
        base, last, used = mems[mem]
        same = [sg for sg in near if sg[0] == base]
        best = min(same or near, key=lambda sg: abs(len(sg[1]) - used))
        return next((sg for sg in same or near if len(sg[1]) == exact.get(mem)), best)
    return pick


def check(elf, lst):
    d = open(elf, "rb").read()
    text = open(lst).read()
    segs = elf_segments(d)

    frags = fragments(text)
    pick = segment_picker(text, segs)

    def byte_at(a, seg):
        base, data = seg
        if base <= a < base + len(data):
            return data[a - base]
        raise SystemExit("check4510: address %04x not in the image" % a)

    covered = {}
    for name, s, e in frags:
        covered.setdefault(name, set()).update(range(s, e + 1))
    want = summary_text_bytes(text)
    errors = []
    for name, size in want.items():
        got = len(covered.get(name, ()))
        if got != size:
            errors.append("section %s: %d bytes linked, the cross reference covers %d" % (name, size, got))
    decoded = 0
    for name, s, e in frags:
        a, prev = s, None
        seg = pick(name, s)
        while a <= e:
            op = byte_at(a, seg)
            n = LEN[op]
            ins = [byte_at(x, seg) if x <= e else 0 for x in range(a, a + n)]
            if op == 0x42 and prev == 0x42:
                errors.append("%04x (%s): $42 $42, a quad operation" % (a - 1, name))
            if prev == 0xea and op in ZPZ:
                errors.append("%04x (%s): $ea before (zp),z, a flat access" % (a - 1, name))
            if op in ABS_DATA and n == 3 and io_hit(ins[1] | ins[2] << 8):
                errors.append("%04x (%s): MEGA65 I/O operand $%04x" % (a, name, ins[1] | ins[2] << 8))
            prev = op
            a += n
            decoded += 1
        if a != e + 1:
            errors.append("%04x (%s): the last instruction runs over the fragment end" % (s, name))
    if errors:
        print("check4510: FAIL, %d hits" % len(errors))
        for x in errors[:40]:
            print("  " + x)
        return 1
    print("check4510: ok, %d instructions in %d text fragments (%s)" %
          (decoded, len(frags), ", ".join("%s %d" % kv for kv in sorted(want.items()))))
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sys.exit(check(sys.argv[1], sys.argv[2]))
