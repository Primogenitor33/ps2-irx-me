#!/usr/bin/env python3
"""align_stack.py in.s out.s - make every stack frame a multiple of 16 bytes.

The PS2 kernel saves a thread's registers on the thread's own stack with 128-bit
stores, which ignore the low four address bits. In EABI mode the compiler only
aligns frames to 8 bytes. When the game switches threads while such a frame is
active, the saved registers overlap and $gp and $at come back damaged.

There is no compiler option for this, so the compiler's assembly is adjusted:
a function whose frame is off by 8 gets 8 more bytes at the bottom, and
everything it keeps on the stack moves up by 8. Needs -fno-shrink-wrap, so that
the frame exists during the whole function.
"""
import re, sys

def fail(name, why): raise SystemExit(f"{sys.argv[1]}: {name}(): {why}")

def function(name, L):
    m = re.search(r"\.frame\s+\$(\w+),(\d+),\$31\s*#.*args=\s*(\d+)", "\n".join(L))
    if not m: fail(name, "no frame information in the compiler's output")
    size, out = int(m[2]), int(m[3])
    if m[1] not in ("sp", "29"): fail(name, "uses alloca or a variable-length array, which can't be aligned")
    if size % 16 == 0: return L
    R, app, down = [], False, 0
    for l in L:
        code = l.split("#")[0] if not l.startswith("#") else ""
        if l.startswith("#APP"): app = True
        if l.startswith("#NO_APP"): app = False
        if not re.search(r"\$(sp|29)\b", code) or code.lstrip().startswith("."): R.append(l); continue
        if app: fail(name, "inline assembly uses $sp in a function whose frame has to be adjusted")
        n = re.match(r"(\s*addiu\s+\$sp,\$sp,)(-?\d+)\s*$", code)
        if n:
            if abs(int(n[2])) != size: fail(name, "unexpected change of $sp")
            down += int(n[2]) < 0
            R.append(f"{n[1]}{int(n[2]) + (8 if int(n[2]) > 0 else -8)}"); continue
        n = re.match(r"(\s*)addiu(\s+\$\w+,\$sp,)(-?\d+)\s*$", code)
        if n: R.append(f"{n[1]}addiu{n[2]}{int(n[3]) + 8}"); continue
        n = re.match(r"(\s*)move(\s+\$\w+,\$sp)\s*$", code)
        if n: R.append(f"{n[1]}addiu{n[2]},8"); continue
        # Loads and stores. [0, out) are arguments for functions called from here.
        n = re.match(r"(.*?)(-?\d+)\(\$sp\)\s*$", code)
        if n:
            o = int(n[2]); rest, tail = n[1], f"{o if 0 <= o < out else o + 8}($sp)"
        else: rest, tail = code.rstrip(), ""
        if "($sp)" in rest: fail(name, f"don't know how to adjust '{code.strip()}'")
        op = rest.split()
        if "$sp" in rest:                       # the address itself is a value: sw $sp,.. or addu $2,$sp,$3
            stores = ("sb", "sh", "sw", "sd", "sq")
            regs = rest.split(None, 1)[1]
            if not (op[0] in stores and regs.startswith("$sp")) and not (op[0] in ("addu", "subu", "sltu", "or") and not regs.startswith("$sp")):
                fail(name, f"don't know how to adjust '{code.strip()}'")
            k = len(R)                          # a delay slot: compute it before the jump
            while k and (not R[k - 1].strip() or R[k - 1].lstrip().startswith((".", "#"))): k -= 1
            slot = k and re.match(r"\s*(j|jr|jal|jalr|b\w*)\s", R[k - 1]) and any(".set" in x and "noreorder" in x for x in R[max(0, k - 4):k - 1])
            R.insert(k - 1 if slot else len(R), "\t.set\tnoat\n\taddiu\t$1,$sp,8\n\t.set\tat")
            rest = re.sub(r"\$sp\b", "$1", rest)
            R.append(f"\t.set\tnoat\n{rest}{tail}\n\t.set\tat"); continue
        if not tail: fail(name, f"don't know how to adjust '{code.strip()}'")
        R.append(rest + tail)
    if down != 1: fail(name, "expected exactly one place that sets up the frame")
    return R

def main(src, dst):
    out, body, name = [], [], None
    for l in open(src).read().split("\n"):
        m = re.match(r"\s*\.ent\s+(\S+)", l)
        if m: name, body = m[1], []
        if name is None: out.append(l); continue
        body.append(l)
        if re.match(r"\s*\.end\s", l): out += function(name, body); name = None
    if name: fail(name, "function without an end")
    open(dst, "w").write("\n".join(out))
main(*sys.argv[1:])
