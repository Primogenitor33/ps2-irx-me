#!/usr/bin/env python3
"""tools/game.py must refuse descriptions that would build something broken."""
import os, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../tools")
import game
good = open(HERE + "/../games/p3fes/game.toml").read()
d = tempfile.mkdtemp() + "/p3fes"; os.mkdir(d); p = d + "/game.toml"
def load(s): open(p, "w").write(s); return game.load(p)
load(good); bad = 0
for what, a, b in [
    ("jump in the entry code", "0x27BDFFF0, 0xFFBF0000", "0x27BDFFF0, 0x0C064E60"), ("odd address", "0x00193980", "0x00193982"),
    ("window too small", "0x00AACC80\n", "0x009D1000\n"), ("window outside RAM", "end   = 0x00AACC80", "end   = 0x02100000"),
    ("id differs from folder", '"p3fes"', '"p4"'), ("short crc", '"94A82AAA"', '"94A8"'), ("missing load_module", "load_module      =", "#"),
    ("misspelled key", "late_trigger", "late_triger"), ("trigger on the entry", "trigger      = 0x0050C2C0", "trigger      = 0x00193984"),
    ("broken TOML", "[memory]", "[memory")]:
    assert a in good, what
    try: load(good.replace(a, b, 1)); print("FAIL accepted:", what); bad += 1
    except game.BadGame as e: print(f"PASS refused {what}: {e}")
sys.exit(bool(bad))
