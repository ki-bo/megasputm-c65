#!/usr/bin/env python3
"""One MEGASPUTM C unit (or a library-style .s) through the pipeline: cc6502, rewrite4510.py, as6502.

  build_unit.py SRC.c OUT_DIR [extra cc6502 flags]

As the pilot rules of the Makefile (flags of MEGASPUTM's Makefile and -DC65), compiled in MEGASPUTM's src directory.
Branches that the rewrite stretched out of range become long branches (as6502 names the line), as build_clib.py does.
Writes OUT_DIR/X.raw.s, X.s, X.o.
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from build_clib import relax

CC_FLAGS = ("--core 45gs02 --target=mega65 -O2 -Werror -DC65 --no-cross-call --strong-inline "
            "--inline-on-matching-custom-text-section --no-interprocedural-cross-jump").split()


def run(cmd, cwd=None):
    r = subprocess.run(cmd, capture_output=True, text=True, cwd=cwd)
    return r.returncode, (r.stdout + r.stderr).strip()


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    src, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    extra = sys.argv[3:]
    stem = os.path.splitext(os.path.basename(src))[0]
    os.makedirs(out, exist_ok=True)
    raw, rew, obj = (os.path.join(out, stem + e) for e in (".raw.s", ".s", ".o"))
    rc, msg = run(["cc6502"] + CC_FLAGS + extra + ["--assembly-source", raw, src], cwd=os.path.dirname(src))
    if rc:
        sys.exit("cc6502 %s: %s" % (stem, msg))
    rc, msg = run([sys.executable, "-I", os.path.join(HERE, "rewrite4510.py"), raw, rew])
    if rc:
        sys.exit(msg)
    while True:
        rc, msg = run(["as6502", "--target=mega65", "-o", obj, rew])
        m = re.search(r"%s:(\d+): value -?\d+ is out of range" % re.escape(stem + ".s"), msg)
        if not rc or not m or not relax(rew, int(m.group(1))):
            break
    if rc:
        sys.exit("as6502 %s: %s" % (stem, msg))


if __name__ == "__main__":
    main()
