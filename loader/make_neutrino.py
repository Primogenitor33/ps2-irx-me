#!/usr/bin/env python3
"""make_neutrino.py game.toml loader_hw.bin loader_hw.elf out.toml
Writes a Neutrino config that patches the game and adds our modules to it."""
import os, struct, subprocess, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import game
toml, image, elf, out = sys.argv[1:]
g = game.load(toml); n = g["neutrino"]
sym = {l.split()[2]: int(l.split()[0], 16) for l in subprocess.check_output(["mips64r5900el-ps2-elf-nm", elf], text=True).splitlines() if len(l.split()) == 3}
d = open(image, "rb").read(); d += b"\0" * (-len(d) % 4)
assert len(d) <= game.LOADER_SIZE
C = [(0x90000000 | n["hook"], n["hook_code"], "run the patches when the start-up code calls main()")]
C += [(0x20000000 | a, new, note) for a, _, new, note in g["patches"]]
C += [(0x20000000 | g["ee_loader"] + 4 * i, w, "" if i else "loader") for i, (w,) in enumerate(struct.iter_unpack("<I", d))]
t = g["trigger"]
C += [(0x20000000 | t, 0x08000000 | (sym["on_trigger"] & 0x0FFFFFFF) >> 2, "first module load: jump to the loader"), (0x20000000 | t + 4, 0, "")]
assert len(C) <= 250, "too many codes for Neutrino"
L = [f"# {g['name']} ({g['serial']}) with PS2-IRX-ME. Generated, needs Neutrino 1.9 or newer.",
     f'name = "PS2-IRX-ME for {g["id"]}"', "", "eecore.cheats = ["]
L += [f"    0x{a:08X}, 0x{v:08X}," + (f" # {c}" if c else "") for a, v, c in C]
L += ["]", "", "# Shares the drive with Neutrino. root= is the folder with the mods.", "[[module]]", 'file = "irxmefs.irx"', "load_order = 11  # after fhi_bd, before the drivers",
      f'args = ["root=/mods/{g["id"]}"]', 'env = ["EE"]', "", "[[module]]", f'file = "irxme-{g["id"]}.irx"', "load_order = 32  # last", 'env = ["EE"]']
open(out, "w").write("\n".join(L) + "\n")
print(f"{out}: {len(C)} codes")
