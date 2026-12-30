#!/usr/bin/env python3
"""make_pnach.py game.toml loader.bin out.pnach title description"""
import os, struct, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import game
toml, image, out, title, desc = sys.argv[1:]
g = game.load(toml)
base = g["ee_loader"]
d = open(image, "rb").read()
d += b"\0" * (-len(d) % 4)
assert len(d) <= game.LOADER_SIZE, "loader overlaps the EE agent"
W = lambda a, v: f"patch=0,EE,{a:08X},word,{v:08X}"
L = [f"[Patches\\{title}]", f"gametitle={g['name']} ({g['serial']})", f"description={desc}",
     "author=PS2-IRX-ME (loading method from TGE's HostFS patch)", "",
     f"// Memory for the loader and mods: {base:08X}-{g['ee_heap_end']:08X}"]
for a, old, new, note in g["patches"]:
    L += [f"// was {old:08X}" + (f": {note}" if note else ""), W(a, new)]
L += ["", "// Entry point: jump to the loader", W(g["entry"], 0x08000000 | (base & 0x0FFFFFFF) >> 2), W(g["entry"] + 4, 0), "", "// Loader"]
L += [W(base + 4 * i, w) for i, (w,) in enumerate(struct.iter_unpack("<I", d))]
open(out, "w", newline="\r\n").write("\n".join(L) + "\n")
print(f"{out}: {len(d) // 4} loader words")
