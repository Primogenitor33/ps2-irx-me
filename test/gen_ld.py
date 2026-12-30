#!/usr/bin/env python3
"""gen_ld.py <game id>: linker script that puts each stand-in at its address."""
import os, re, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../tools")
import game
def functions(gid):
    r = []
    for f in (f"{HERE}/common_fns.h", f"{HERE}/../games/{gid}/test/fns.h"):
        r += [(n, int(a, 16), int(i)) for n, a, i in re.findall(r"^X\((\w+), (\w+), (\d+)\)", open(f).read(), re.M)]
    return r
if __name__ == "__main__":
    g = game.load(f"{HERE}/../games/{sys.argv[1]}/game.toml")
    S = [("g" + n, a) for n, a, _ in functions(g["id"])] + [("gentry", g["entry"]), ("gload_module", g["load_module_hook"])]
    if g["load_module_hook"] != g["load_module"]: S.append(("gpublic", g["load_module"]))
    S += [("t0", 0x310000), ("t1", 0x311000), ("t2", 0x312000), ("t3", 0x320000)]
    print("SECTIONS {")
    for n, a in sorted(S, key=lambda x: x[1]): print(f"\t.{n} 0x{a:08X} : {{ *(.{n}) }}")
    print("\t. = 0x00200000;\n\t.text : { *(.text .text.* .rodata .rodata.* .data .bss) }")
    print("\t/DISCARD/ : { *(.reginfo) *(.MIPS.*) *(.pdr) *(.comment) *(.gnu.*) *(.eh_frame) *(.mdebug*) }\n}")
