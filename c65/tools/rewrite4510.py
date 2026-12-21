#!/usr/bin/env python3
"""Rewrite tool: Calypsi 45GS02 assembly source in, 4510 assembly source out.

  rewrite4510.py IN.s OUT.s

Only conversion patterns live here, never logic. Every 45GS02-only construct needs a rule in the tables
below; anything unknown stops the run (exit 1), as the byte check (check4510.py) stops the build for
what is left in the bytes. Rules:

  QUAD_LOAD / QUAD_STORE / QUAD_ALU  quad operations on Q = A,X,Y,Z (A is the low byte) into byte
                                     sequences; the flags they would set are checked dead (liveness below)
  ldq/stq (P),z                      through the 16-bit pointer (P is (P),z on the 4510): bytes via lda/sta (P),z
  QUAD_INC / QUAD_DEC                inq / deq on a 32-bit memory operand
  QUAD_ZERO_TEST                     the idiom `inq M / deq M / bne|beq L` (32-bit test for zero)
  FAR_LOAD / FAR_STORE               flat `op [_Zp+n],z` into a call of our far access (c65/lib/far.s)
  IO_RULES                           MEGA65 I/O operands to calls: none yet

A rule that clobbers a register saves it (pha/pla) unless the quad operation itself loads it.
Assumption (tested, not provable here): a flag set by a rewritten quad operation is
read only by the instructions the liveness scan sees, up to the next call or flag write; a branch taken
out of the scan is a failure.
"""
import re
import sys

# Mnemonics of the 4510 (65CE02) as6502 accepts: everything else is 45GS02-only or unknown.
MNEMONICS = set("""
adc and asl asr asw bbr0 bbr1 bbr2 bbr3 bbr4 bbr5 bbr6 bbr7 bbs0 bbs1 bbs2 bbs3 bbs4 bbs5 bbs6 bbs7
bcc bcs beq bit bmi bne bpl bra brk bsr bvc bvs clc cld cle cli clv cmp cpx cpy cpz dec dew dex dey dez
eom eor inc inw inx iny inz jmp jsr lbcc lbcs lbeq lbmi lbne lbpl lbra lbsr lbvc lbvs lda ldx ldy ldz
lsr map neg nop ora pha php phw phx phy phz pla plp plx ply plz rmb0 rmb1 rmb2 rmb3 rmb4 rmb5 rmb6 rmb7
rol ror row rti rts sbc sec sed see sei smb0 smb1 smb2 smb3 smb4 smb5 smb6 smb7 sta stx sty stz tab
tax tay taz tba trb tsb tsx tsy txa txs tya tys tza
call stp skip1 skip2
""".split())      # call: as6502 jsr; stp: only in the 65C02 branches of the library; skip1/skip2: library macros, a bit

# Flag effects (reads, writes) of the instructions the liveness scan passes over.
NZ, NZC, NZCV = "NZ", "NZC", "NZCV"
FLAGS = {}
for m in "lda ldx ldy ldz and ora eor inc dec inx iny inz dex dey dez tax tay taz txa tya tza tsx tsy pla plx ply plz \
         inw dew neg asr tba".split():
    FLAGS[m] = ("", NZ)
for m in "asl lsr rol ror cmp cpx cpy cpz asw row".split():
    FLAGS[m] = ("C" if m in ("rol", "ror") else "", NZC)
for m in "adc sbc".split():
    FLAGS[m] = ("C", NZCV)
FLAGS["bit"] = FLAGS["skip1"] = FLAGS["skip2"] = ("", "NZV")
FLAGS["stp"] = ("", "")
FLAGS["trb"] = FLAGS["tsb"] = ("", "Z")
FLAGS["clc"] = FLAGS["sec"] = ("", "C")
FLAGS["clv"] = ("", "V")
FLAGS["plp"] = FLAGS["rti"] = ("", NZCV)
FLAGS["php"] = (NZCV, "")
for m in "sta stx sty stz pha phx phy phz phw nop eom tab tys txs map cld sed cli sei cle see rmb0 rmb1 rmb2 rmb3 rmb4 \
         rmb5 rmb6 rmb7 smb0 smb1 smb2 smb3 smb4 smb5 smb6 smb7".split():
    FLAGS[m] = ("", "")
BRANCH_READS = {"bcc": "C", "bcs": "C", "beq": "Z", "bne": "Z", "bmi": "N", "bpl": "N", "bvc": "V", "bvs": "V"}
ALWAYS_KILLS = {"call", "jsr", "bsr", "lbsr", "rts", "rti", "brk"}     # a call or return: no flag survives
UNCONDITIONAL = {"bra", "lbra", "jmp"}


class RewriteError(Exception):
    pass


class Line:
    """One source line: label, mnemonic, operand, comment (text kept for output)."""
    RE = re.compile(r"^(?P<ind>\s+)(?P<mn>[a-z][a-z0-9]*)(?:\s+(?P<op>[^;]*?))?\s*(?P<cm>;.*)?$")

    def __init__(self, text, number):
        self.text, self.number = text.rstrip("\n"), number
        self.mn = self.op = None
        self.label = None
        m = self.RE.match(self.text)
        if m and not self.text.lstrip().startswith((";", ".")):
            self.mn, self.op = m.group("mn"), (m.group("op") or "").strip()
        elif self.text and not self.text[0].isspace() and not self.text.startswith(";"):
            self.label = self.text.split(";")[0].strip()

    @property
    def is_code(self):
        return self.mn is not None


def split_mem(op):
    """'zp:_Zp+4' -> ('zp:', '_Zp', 4); 'sym' -> ('', 'sym', 0). Anything indexed or indirect: None."""
    m = re.fullmatch(r"(zp:)?([A-Za-z_`?][\w`?.]*)(?:\s*\+\s*(\d+))?", op)
    if not m:
        return None
    return m.group(1) or "", m.group(2), int(m.group(3) or 0)


def byte(op, k, zp=True):
    """The operand of byte k of the 32-bit memory operand `op`."""
    sp = split_mem(op)
    if sp is None:
        raise RewriteError("quad operand form has no rule: %r" % op)
    pre, sym, off = sp
    return "%s%s+%d" % (pre if zp else "", sym, off + k) if off + k else "%s%s" % (pre if zp else "", sym)


def flags_dead(lines, j, need):
    """True when none of the flags in `need` is read before it is written, scanning forward from lines[j]
    on the straight path. A branch that does not read them, or a jump, ends the scan as False."""
    need = set(need)
    for ln in lines[j:]:
        if not ln.is_code:
            continue
        mn = ln.mn
        if mn in ALWAYS_KILLS:
            return True
        if mn in QUAD_FLAGS:
            reads, writes = QUAD_FLAGS[mn]
        elif mn in BRANCH_READS or mn[1:] in BRANCH_READS or mn[:3] in ("bbr", "bbs"):
            return False            # a conditional branch: the taken path is not scanned, so conservative
        elif mn in UNCONDITIONAL:
            return False
        elif mn in FLAGS:
            reads, writes = FLAGS[mn]
        else:
            raise RewriteError("line %d: no flag effects known for %r" % (ln.number, mn))
        if need & set(reads):
            return False
        need -= set(writes)
        if not need:
            return True
    return False


# --- rules ---------------------------------------------------------------------------------------

QUAD_FLAGS = {"ldq": ("", "NZ"), "stq": ("", ""), "adcq": ("C", NZCV), "sbcq": ("C", NZCV), "andq": ("", "NZ"),
              "orq": ("", "NZ"), "eorq": ("", "NZ"), "inq": ("", "NZ"), "deq": ("", "NZ")}
QUAD_LOAD = {"ldq": ("lda", "ldx", "ldy", "ldz")}
QUAD_STORE = {"stq": ("sta", "stx", "sty", "stz")}
QUAD_ALU = {"adcq": "adc", "sbcq": "sbc", "andq": "and", "orq": "ora", "eorq": "eor"}
QUAD_INC, QUAD_DEC = {"inq"}, {"deq"}
QUAD_ZERO_TEST = True
FAR_LOAD = {"lda": "far_lda", "and": "far_and", "ora": "far_ora", "eor": "far_eor"}
FAR_STORE = {"sta": "far_sta"}
FAR_POINTER = re.compile(r"\[(?:zp:)?_Zp(?:\s*\+\s*(\d+))?\]\s*,\s*z")   # the flat pointer is a pseudo register
IO_RULES = []             # none yet: (regex, replacement) for MEGA65 I/O operands
QUAD_OTHER = {"cmpq", "bitq", "aslq", "lsrq", "rolq", "rorq", "asrq", "negq", "dewq"}   # known, no rule yet


def fresh(state):
    state["n"] += 1
    return "`?R%d`" % state["n"]


def emit(mn, op=""):
    return "\t\t%s\t%s" % (mn, op) if op else "\t\t%s" % mn


def rule_load(lines, i, state):
    ln = lines[i]
    if ln.mn not in QUAD_LOAD:
        return None
    if not flags_dead(lines, i + 1, "NZ"):
        raise RewriteError("line %d: flags N,Z of %s are live after it" % (ln.number, ln.mn))
    ops = QUAD_LOAD[ln.mn]
    out = []
    for k, mn in enumerate(ops):
        out.append(emit(mn, byte(ln.op, k, zp=(mn != "ldz"))))
    return 1, out


INDIRECT = re.compile(r"\((?P<ptr>[^(),]+)\)(?:\s*,\s*z)?")      # (zp) is (zp),z on the 4510 and the 45GS02


def rule_load_indirect(lines, i, state):
    """ldq (P),z (also written (P)): Q from P+Z .. P+Z+3 through a 16-bit pointer (not the flat [P],z)."""
    ln = lines[i]
    m = INDIRECT.fullmatch(ln.op or "") if ln.mn == "ldq" else None
    if not m:
        return None
    if not flags_dead(lines, i + 1, "NZ"):
        raise RewriteError("line %d: flags N,Z of ldq are live after it" % ln.number)
    p = "(%s),z" % m.group("ptr")
    return 1, [emit("lda", p), emit("pha"), emit("inz"), emit("lda", p), emit("tax"),
               emit("inz"), emit("lda", p), emit("tay"), emit("inz"), emit("lda", p),
               emit("taz"), emit("pla")]


def rule_store_indirect(lines, i, state):
    """stq (P),z: A, X, Y to P+Z .. +2, the byte of Z (the index itself, as the 45GS02 stores it) at P+Z+3."""
    ln = lines[i]
    m = INDIRECT.fullmatch(ln.op or "") if ln.mn == "stq" else None
    if not m:
        return None
    if not flags_dead(lines, i + 1, "NZ"):
        raise RewriteError("line %d: flags N,Z after stq are live (the rewrite pulls A)" % ln.number)
    p = "(%s),z" % m.group("ptr")
    return 1, [emit("sta", p), emit("pha"), emit("phz"), emit("inz"), emit("txa"), emit("sta", p), emit("inz"),
               emit("tya"), emit("sta", p), emit("inz"), emit("pla"), emit("sta", p), emit("dez"), emit("dez"),
               emit("dez"), emit("pla")]


def rule_store(lines, i, state):
    ln = lines[i]
    if ln.mn not in QUAD_STORE:
        return None
    return 1, [emit(mn, byte(ln.op, k)) for k, mn in enumerate(QUAD_STORE[ln.mn])]


def rule_alu(lines, i, state):
    """Q = Q op mem32: byte 0 in A, bytes 1-3 through A with the carry kept; A restored from the stack."""
    ln = lines[i]
    if ln.mn not in QUAD_ALU:
        return None
    if not flags_dead(lines, i + 1, "NZ"):
        raise RewriteError("line %d: flags N,Z of %s are live after it" % (ln.number, ln.mn))
    op = QUAD_ALU[ln.mn]
    out = [emit(op, byte(ln.op, 0)), emit("pha")]
    for k, (frm, to) in enumerate((("txa", "tax"), ("tya", "tay"), ("tza", "taz")), 1):
        out += [emit(frm), emit(op, byte(ln.op, k)), emit(to)]
    out.append(emit("pla"))
    return 1, out


def rule_zero_test(lines, i, state):
    """inq M / deq M / (bne|beq|lbne|lbeq) L: test M for zero, A saved, branch kept (taken path via jmp)."""
    a = lines[i]
    if not QUAD_ZERO_TEST or a.mn not in QUAD_INC or i + 2 >= len(lines):
        return None
    b, c = lines[i + 1], lines[i + 2]
    if b.mn not in QUAD_DEC or b.op != a.op or c.mn not in ("bne", "beq", "lbne", "lbeq"):
        return None
    if not flags_dead(lines, i + 3, "NZ"):
        raise RewriteError("line %d: flags N,Z after the zero test are live" % a.number)
    skip = fresh(state)
    inverse = "bne" if c.mn.endswith("beq") else "beq"     # leaves the test when the branch is not taken
    out = [emit("pha"), emit("lda", byte(a.op, 0)), emit("ora", byte(a.op, 1)), emit("ora", byte(a.op, 2)),
           emit("ora", byte(a.op, 3)), emit(inverse, skip), emit("pla"), emit("jmp", c.op), skip + ":", emit("pla")]
    return 3, out


def rule_inc(lines, i, state):
    ln = lines[i]
    if ln.mn not in QUAD_INC:
        return None
    if not flags_dead(lines, i + 1, "NZ"):
        raise RewriteError("line %d: flags N,Z of inq are live after it" % ln.number)
    end = fresh(state)
    out = []
    for k in range(4):
        out.append(emit("inc", byte(ln.op, k)))
        if k < 3:
            out.append(emit("bne", end))
    out.append(end + ":")
    return 1, out


def rule_dec(lines, i, state):
    ln = lines[i]
    if ln.mn not in QUAD_DEC:
        return None
    if not flags_dead(lines, i + 1, "NZ"):
        raise RewriteError("line %d: flags N,Z of deq are live after it" % ln.number)
    labels = [fresh(state) for _ in range(3)]
    # borrow ripples upward: a byte that is 0 wraps to $ff and the next byte is decremented too
    out = [emit("pha"), emit("lda", byte(ln.op, 0)), emit("bne", labels[0]),
           emit("lda", byte(ln.op, 1)), emit("bne", labels[1]),
           emit("lda", byte(ln.op, 2)), emit("bne", labels[2]),
           emit("dec", byte(ln.op, 3)), labels[2] + ":", emit("dec", byte(ln.op, 2)), labels[1] + ":",
           emit("dec", byte(ln.op, 1)), labels[0] + ":", emit("dec", byte(ln.op, 0)), emit("pla")]
    return 1, out


def rule_other_quad(lines, i, state):
    ln = lines[i]
    if ln.mn in QUAD_OTHER or (ln.mn.endswith("q") and ln.mn not in MNEMONICS and ln.mn not in QUAD_FLAGS):
        raise RewriteError("line %d: quad operation %r has no rule" % (ln.number, ln.mn))
    return None


def rule_flat(lines, i, state):
    """`op [_Zp+n],z`: the 32-bit pointer at _Zp+n plus Z, through far.s (X = its base page address, the caller's
    X in far_save_x). Flags stay the instruction's: php/plp around the call, and `ora #0` gives a load its N and Z
    (the call clobbers all; ora leaves C and V). Any other flat operand has no rule."""
    ln = lines[i]
    if not (ln.op and re.search(r"\[[^\]]*\]", re.sub(r"`[^`]*`", "", ln.op))):
        return None
    m = FAR_POINTER.fullmatch(ln.op)
    if not m or ln.mn not in FAR_LOAD and ln.mn not in FAR_STORE:
        raise RewriteError("line %d: flat operand has no rule (far access takes %s on [_Zp+n],z): %s" %
                           (ln.number, "/".join(sorted(list(FAR_LOAD) + list(FAR_STORE))), ln.text.strip()))
    ptr = "_Zp+%s" % m.group(1) if m.group(1) else "_Zp"
    state["far"].add(FAR_LOAD.get(ln.mn) or FAR_STORE[ln.mn])
    out = [emit("php"), emit("stx", "zp:far_save_x"), emit("ldx", "#.byte0 (%s)" % ptr)]
    if ln.mn in FAR_STORE:
        return 1, out + [emit("jsr", FAR_STORE[ln.mn]), emit("plp")]
    return 1, out + [emit("jsr", FAR_LOAD[ln.mn]), emit("plp"), emit("ora", "#0")]


def rule_io(lines, i, state):
    ln = lines[i]
    if not ln.op:
        return None
    for rx, repl in IO_RULES:
        if re.search(rx, ln.op):
            return 1, [emit(*repl(ln))]
    for m in re.finditer(r"(?:0x|\$)([0-9a-fA-F]{4})\b", ln.op):
        a = int(m.group(1), 16)
        if 0xd048 <= a <= 0xd07f or 0xd640 <= a <= 0xd7ff and not 0xd700 <= a <= 0xd703:
            raise RewriteError("line %d: MEGA65 I/O operand has no rule: %s" % (ln.number, ln.text.strip()))
    return None


def rule_unknown(lines, i, state):
    ln = lines[i]
    if ln.mn not in MNEMONICS and ln.mn not in QUAD_FLAGS:
        raise RewriteError("line %d: unknown instruction %r" % (ln.number, ln.mn))
    return None


# first match wins; the zero-test idiom before the single inq/deq
RULES = [rule_flat, rule_io, rule_zero_test, rule_load_indirect, rule_store_indirect, rule_load, rule_store, rule_alu, rule_inc, rule_dec, rule_other_quad,
         rule_unknown]


def rewrite(text):
    lines = [Line(t, n + 1) for n, t in enumerate(text.splitlines())]
    out, state, i, counts = [], {"n": 0, "far": set()}, 0, {}
    while i < len(lines):
        ln = lines[i]
        done = None
        if ln.is_code:
            for rule in RULES:
                done = rule(lines, i, state)
                if done:
                    counts[rule.__name__] = counts.get(rule.__name__, 0) + 1
                    break
        if done:
            used, repl = done
            out.append("; 4510: " + " / ".join(l.text.strip() for l in lines[i:i + used]))
            out += repl
            i += used
        else:
            out.append(ln.text)
            i += 1
    if state["far"]:
        out.insert(0, "\t\t.extern\tfar_save_x, %s" % ", ".join(sorted(state["far"])))
    return "\n".join(out) + "\n", counts


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    try:
        text, counts = rewrite(open(sys.argv[1]).read())
    except RewriteError as e:
        sys.exit("rewrite4510: %s: %s" % (sys.argv[1], e))
    open(sys.argv[2], "w").write(text)
    print("rewrite4510: %s: %s" % (sys.argv[2], ", ".join("%s %d" % kv for kv in sorted(counts.items())) or "no rewrites"))


if __name__ == "__main__":
    main()
