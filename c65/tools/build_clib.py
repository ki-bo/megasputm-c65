#!/usr/bin/env python3
"""Rebuild the Calypsi runtime for 4510: library-build's own recipe, with every source
passed through rewrite4510.py before as6502, and our replacements for chosen objects.

  build_clib.py OUTDIR [REPLACEMENT.s ...]

Reads /usr/local/lib/calypsi-6502/library-build/clib-45gs02-mega65 (the vendor's recipe), compiles C with
`cc6502 --assembly-source`, rewrites, assembles, and archives with nlib into OUTDIR/clib-45gs02-mega65.a.
A REPLACEMENT.s (ours, already 4510) is assembled in place of the library object of the same name as the
file's stem (enter.s replaces enter.o); a stem the library has no object of (far.s) is added to the archive. An object whose rewrite fails is left out of the archive and listed with its
reason in OUTDIR/failed.txt (exit 0: most are float, scanf, far-access code the game does not link); a link that
needs one stops on the undefined symbol, so a missing rule is never papered over. Exit 1 only when nlib fails.
"""
import concurrent.futures as cf
import os
import re
import shlex
import subprocess
import sys

ROOT = "/usr/local/lib/calypsi-6502"
RECIPE = ROOT + "/library-build/clib-45gs02-mega65"
HERE = os.path.dirname(os.path.abspath(__file__))


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.returncode, (r.stdout + r.stderr).strip()


BRANCHES = ("bra", "bcc", "bcs", "beq", "bne", "bmi", "bpl", "bvc", "bvs")


def relax(path, number):
    """The rewrite grew code between a branch and its target: make the 8-bit branch at `number` a 16-bit one."""
    lines = open(path).read().split("\n")
    m = re.match(r"^(\s+)(%s)(\s.*)$" % "|".join(BRANCHES), lines[number - 1])
    if not m:
        return False
    lines[number - 1] = "%sl%s%s" % m.groups()
    open(path, "w").write("\n".join(lines))
    return True


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    out = os.path.abspath(sys.argv[1])
    replace = {os.path.splitext(os.path.basename(p))[0]: os.path.abspath(p) for p in sys.argv[2:]}
    os.makedirs(out, exist_ok=True)
    env = {"ROOT": ROOT}
    jobs, archive = [], None
    for line in open(RECIPE):
        line = line.strip()
        if line.startswith("CFLAGS=") or line.startswith("AFLAGS="):
            env[line.split("=")[0]] = shlex.split(line.split("=", 1)[1])[0]
        elif line.startswith(("as6502 ", "cc6502 ")):
            jobs.append(line)
        elif line.startswith("nlib "):
            archive = line

    def expand(s):
        for k, v in env.items():
            s = s.replace("${%s}" % k, v)
        return shlex.split(s)

    def build(line):
        args = expand(line)
        tool = args[0]
        obj = args[args.index("-o") + 1]
        name = os.path.basename(obj)[:-2]
        new = os.path.join(out, name + ".o")
        i = args.index("-o")
        rest = args[1:i] + args[i + 2:]
        src = next(a for a in rest if a.endswith((".s", ".c")))
        flags = [a for a in rest if a != src]
        if name in replace:
            rc, msg = run(["as6502", "-o", new, replace[name]] + [f for f in flags if f.startswith(("--core", "--target", "--weak"))])
            return name, rc, "replaced by %s%s" % (replace[name], msg and ": " + msg), new
        raw, rew = os.path.join(out, name + ".raw.s"), os.path.join(out, name + ".s")
        if tool == "cc6502":
            rc, msg = run(["cc6502", "--assembly-source", raw] + flags + [src])
            if rc:
                return name, rc, "cc6502: " + msg, new
        else:
            raw = src
        rc, msg = run([sys.executable, "-I", os.path.join(HERE, "rewrite4510.py"), raw, rew])
        if rc:
            return name, rc, msg, new
        aflags = [f for f in flags if f.startswith(("--core", "--target", "--weak"))]
        longs = 0
        while True:
            rc, msg = run(["as6502", "-o", new, rew] + aflags)
            m = re.search(r"%s:(\d+): value -?\d+ is out of range" % re.escape(os.path.basename(rew)), msg)
            if not rc or not m:
                break
            if not relax(rew, int(m.group(1))):
                break
            longs += 1
        return name, rc, "as6502: " + msg if rc else ("%d branches made long" % longs if longs else ""), new

    failed, reasons, built = [], [], {}
    with cf.ThreadPoolExecutor(8) as ex:
        for name, rc, msg, new in ex.map(build, jobs):
            if rc:
                failed.append(name)
                reasons.append("%s: %s" % (name, msg.splitlines()[0].split(": ", 2)[-1] if msg else rc))
            else:
                built[name] = new
                if msg:
                    print("%s: %s" % (name, msg))
    objs = [built[os.path.basename(a)[:-2]] for a in expand(archive)[2:] if os.path.basename(a)[:-2] in built]
    known = {os.path.basename(a)[:-2] for a in expand(archive)[2:]}
    for name, src in sorted(replace.items()):
        if name not in known:                       # ours alone: assembled and archived as it is
            new = os.path.join(out, name + ".o")
            rc, msg = run(["as6502", "--target=mega65", "-o", new, src])
            if rc:
                sys.exit("build_clib: %s: %s" % (src, msg))
            objs.append(new)
    lib = os.path.join(out, "clib-45gs02-mega65.a")
    if os.path.exists(lib):
        os.remove(lib)
    rc, msg = run(["nlib", lib] + objs)
    print("build_clib: %d objects, %d left out (failed.txt)%s" % (len(objs), len(failed), ", nlib: " + msg if rc else ""))
    open(os.path.join(out, "failed.txt"), "w").write("\n".join(reasons) + "\n")
    sys.exit(1 if rc else 0)


if __name__ == "__main__":
    main()
