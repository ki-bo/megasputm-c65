#!/usr/bin/env python3
"""Images of the engine link: for the game disks, and to load the engine into a C65 from outside.

  elf_images.py X.elf PREFIX

PREFIX.prg: the autoboot memory (segment at $1fff; its first two bytes are the PRG load address $2001, as MEGASPUTM's
`mega65_load_address`); PREFIX_m0-1.raw, _m0-2.raw, _m0-3.raw, _m1-2.raw: the code window of the script, main code ($4000), main
private code image and cdata_main ($c000), the gfx bank ($14000), _m1-4.raw: the sound bank ($16000), _m1-5.raw: the cel unit's bank ($18000), _m1-6.raw the decoder's ($1a000), _m1-7.raw the text bank ($1c000), _m1-8.raw the save disk's bank ($1e000), _m1-0i.raw the input bank ($10200), _mc-0.raw the help screen (REC, CPU address $ec000), loaded by the host where the boot loads them from disk.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check4510


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    segs = check4510.elf_segments(open(sys.argv[1], "rb").read())
    by = {}
    for addr, data in segs:
        by.setdefault(addr, []).append(data)
    autoboot = by[0x1fff][0]
    assert autoboot[:2] == bytes([0x01, 0x20]), "autoboot image does not start with the load address $2001"
    open(sys.argv[2] + ".prg", "wb").write(autoboot)
    for name, addr in (("m0-1", 0x2000), ("m0-2", 0x4000), ("m0-3", 0xc000), ("m1-2", 0x14000), ("m1-4", 0x16000), ("m1-5", 0x18000), ("m1-6", 0x1a000), ("m1-7", 0x1c000), ("m1-8", 0x1e000), ("m1-0i", 0x10200), ("mc-0", 0xec000)):
        cands = by.get(addr)
        if not cands:
            continue                        # nothing linked there
        if addr == 0x2000:                  # the code window: the script's; the banks run here too, but are linked elsewhere
            own = [d for d in cands if not any(d in o for a, ds in by.items() if a != 0x2000 for o in ds)]
            if len(own) != 1:
                continue                    # test images have no script
            data = own[0]
        else:
            data = max(cands, key=len)
        open("%s_%s.raw" % (sys.argv[2], name), "wb").write(data)
        print("%s_%s.raw: $%04x, %d bytes" % (sys.argv[2], name, addr, len(data)))
    print("%s.prg: %d bytes" % (sys.argv[2], len(autoboot)))


if __name__ == "__main__":
    main()
