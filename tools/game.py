#!/usr/bin/env python3
"""Read a game description (games/<id>/game.toml).

  game.py GAME.TOML --out DIR    write irxme_game.h and game.mk
  game.py GAME.TOML --elf FILE   compare the description with the game's executable
"""
import os, re, struct, sys, tomllib

LOADER_SIZE = 0x300      # pnach stub
CORE_SIZE = 0x23000      # EE agent, hook slots and stacks
MIN_PLUGINS = 0x10000

class BadGame(SystemExit): pass

def _word(t, key, where, align=4, ram=True):
    v = t.get(key)
    if not isinstance(v, int) or not 0 <= v <= 0xFFFFFFFF: raise BadGame(f"{where}.{key}: expected a 32-bit number")
    if ram and not 0x00100000 <= v <= 0x02000000: raise BadGame(f"{where}.{key}: {v:#010x} is not in game memory")
    if v % align: raise BadGame(f"{where}.{key}: {v:#010x} must be a multiple of {align}")
    return v

def is_branch(w):
    op, fn, rs = w >> 26, w & 63, w >> 21 & 31
    return op in (1, 2, 3, 4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or (op == 0 and fn in (8, 9)) or \
        (op in (0x10, 0x11, 0x12) and rs == 8) or w == 0x42000018

def load(path):
    with open(path, "rb") as f:
        try: t = tomllib.load(f)
        except tomllib.TOMLDecodeError as e: raise BadGame(f"{path}: {e}")
    def need(sec):
        if not isinstance(t.get(sec), dict): raise BadGame(f"{path}: [{sec}] is missing")
        return t[sec]
    known = {"": {"id", "name", "serial", "crc", "functions", "loader", "memory", "neutrino"},
             "functions": {"entry", "entry_code", "load_module", "load_module_hook"},
             "loader": {"trigger", "late_trigger"}, "neutrino": {"elf", "hook", "hook_code", "trigger_code"}, "memory": {"start", "end", "patch"}}
    for sec, keys in known.items():
        if sec == "neutrino" and sec not in t: continue
        extra = set(t if not sec else need(sec)) - keys
        if extra: raise BadGame(f"{path}: unknown entry {sorted(extra)[0]!r} in [{sec or 'top level'}]")
    for k in ("id", "name", "serial", "crc"):
        if not isinstance(t.get(k), str): raise BadGame(f"{path}: {k} is missing")
        if re.search(r'["\\\n]', t[k]): raise BadGame(f"{k}: no quotes, backslashes or line breaks")
    g = dict(id=t["id"], name=t["name"], serial=t["serial"], crc=t["crc"].upper())
    if not re.fullmatch(r"[a-z0-9_-]{1,24}", g["id"]): raise BadGame("id: use 1-24 of a-z 0-9 _ -")
    if g["id"] != os.path.basename(os.path.dirname(os.path.abspath(path))): raise BadGame("id must equal the folder name")
    if not re.fullmatch(r"[0-9A-F]{8}", g["crc"]): raise BadGame("crc: eight hex digits")
    f, l, m = need("functions"), need("loader"), need("memory")
    g["entry"] = _word(f, "entry", "functions")
    c = f.get("entry_code")
    if not (isinstance(c, list) and len(c) == 2 and all(isinstance(w, int) and 0 <= w <= 0xFFFFFFFF for w in c)):
        raise BadGame("functions.entry_code: expected two instruction words")
    if any(map(is_branch, c)): raise BadGame("functions.entry_code: a branch or jump can't be moved, pick another entry")
    g["entry_code"] = c
    g["load_module"] = _word(f, "load_module", "functions")
    g["load_module_hook"] = _word(f, "load_module_hook", "functions") if "load_module_hook" in f else g["load_module"]
    g["trigger"] = _word(l, "trigger", "loader")
    g["late_trigger"] = _word(l, "late_trigger", "loader") if "late_trigger" in l else None
    for k in ("trigger", "late_trigger"):
        if g[k] is not None and abs(g[k] - g["entry"]) < 8: raise BadGame(f"loader.{k} overlaps functions.entry")
    g["neutrino"] = None
    if "neutrino" in t:
        n = t["neutrino"]; c = n.get("trigger_code")
        if not isinstance(n.get("elf"), str) or not re.fullmatch(r"[A-Z]{4}_[0-9]{3}\.[0-9]{2}", n["elf"]): raise BadGame("neutrino.elf: expected a name like SLUS_123.45")
        if not (isinstance(c, list) and len(c) == 2 and all(isinstance(w, int) and 0 <= w <= 0xFFFFFFFF for w in c)):
            raise BadGame("neutrino.trigger_code: expected two instruction words")
        g["neutrino"] = dict(elf=n["elf"], hook=_word(n, "hook", "neutrino"), hook_code=_word(n, "hook_code", "neutrino", 1, False), trigger_code=c)
        if g["neutrino"]["hook_code"] >> 26 != 3: raise BadGame("neutrino.hook_code: must be a jal, its return address gets overwritten")
    start, end = _word(m, "start", "memory", 16), _word(m, "end", "memory", 16)
    g["ee_loader"], g["ee_core"] = start, start + LOADER_SIZE
    g["ee_core_end"] = g["ee_heap"] = g["ee_core"] + CORE_SIZE
    g["ee_heap_end"] = end
    if end < g["ee_heap"] + MIN_PLUGINS:
        raise BadGame(f"memory: {end - start:#x} bytes are too few, at least {LOADER_SIZE + CORE_SIZE + MIN_PLUGINS:#x} are needed")
    g["patches"] = []
    for i, p in enumerate(m.get("patch", [])):
        w = f"memory.patch[{i}]"
        g["patches"].append((_word(p, "address", w), _word(p, "old", w, 1, False), _word(p, "new", w, 1, False), str(p.get("note", "")).replace("\n", " ")))
    return g

def header(g):
    X = lambda n, v: f"#define {n:<24} 0x{v:08X}\n"
    return ("/* Generated by tools/game.py from game.toml. Do not edit. */\n#ifndef IRXME_GAME_H\n#define IRXME_GAME_H\n"
        "/* A plugin built with ANY_GAME must not know any of this. */\n#ifndef IRXME_ANY_GAME\n"
        f'#define IRXME_GAME_ID           "{g["id"]}"\n#define IRXME_GAME_ID_SIZE      {len(g["id"]) + 1}\n'
        f'#define IRXME_GAME_NAME         "{g["name"]}"\n#define IRXME_GAME_CRC          0x{g["crc"]}\n' +
        X("IRXME_ENTRY", g["entry"]) + X("IRXME_ENTRY_CODE0", g["entry_code"][0]) + X("IRXME_ENTRY_CODE1", g["entry_code"][1]) +
        X("IRXME_LOAD_MODULE", g["load_module"]) + X("IRXME_LOAD_MODULE_HOOK", g["load_module_hook"]) +
        (X("IRXME_TRIGGER_CODE0", g["neutrino"]["trigger_code"][0]) + X("IRXME_TRIGGER_CODE1", g["neutrino"]["trigger_code"][1]) if g["neutrino"] else "") +
        X("IRXME_EE_LOADER", g["ee_loader"]) + X("IRXME_EE_CORE", g["ee_core"]) + X("IRXME_EE_CORE_END", g["ee_core_end"]) +
        X("IRXME_EE_HEAP", g["ee_heap"]) + X("IRXME_EE_HEAP_END", g["ee_heap_end"]) + "#endif\n#endif\n")

def make(g):
    H = lambda v: f"0x{v:08X}"
    return (f"IRXME_NEUTRINO := {1 if g['neutrino'] else ''}\nGAME_CRC := {g['crc']}\nIRXME_TRIGGER := {H(g['trigger'])}\n"
        f"IRXME_LATE_TRIGGER := {H(g['late_trigger']) if g['late_trigger'] is not None else ''}\n"
        f"IRXME_EE_LOADER := {H(g['ee_loader'])}\nIRXME_EE_CORE := {H(g['ee_core'])}\nIRXME_EE_CORE_END := {H(g['ee_core_end'])}\n"
        f"IRXME_EE_HEAP := {H(g['ee_heap'])}\nIRXME_EE_HEAP_END := {H(g['ee_heap_end'])}\n")

def check_elf(g, path):
    d = open(path, "rb").read()
    if d[:4] != b"\x7fELF": raise BadGame(f"{path}: not an ELF file")
    crc = 0
    for (w,) in struct.iter_unpack("<I", d[:len(d) & ~3]): crc ^= w
    off, (n,) = struct.unpack_from("<I", d, 28)[0], struct.unpack_from("<H", d, 44)
    seg = [struct.unpack_from("<8I", d, off + 32 * i) for i in range(n)]
    def word(a):
        for s in seg:
            if s[0] == 1 and s[2] <= a and a + 4 <= s[2] + s[4]: return struct.unpack_from("<I", d, s[1] + a - s[2])[0]
    T = [("CRC", crc, int(g["crc"], 16)), ("entry, 1st instruction", word(g["entry"]), g["entry_code"][0]),
         ("entry, 2nd instruction", word(g["entry"] + 4), g["entry_code"][1])]
    T += [(f"memory patch at {a:08X}", word(a), old) for a, old, _, _ in g["patches"]]
    if g["neutrino"]:
        q = g["neutrino"]
        T += [("neutrino hook", word(q["hook"]), q["hook_code"])] + [(f"trigger, instruction {i + 1}", word(g["trigger"] + 4 * i), q["trigger_code"][i]) for i in (0, 1)]
    bad = 0
    for n, have, want in T:
        ok = have == want; bad += not ok
        print(f"{'ok  ' if ok else 'BAD '} {n}: {want:08X}" + ("" if ok else f" expected, the file has {'nothing' if have is None else f'{have:08X}'}"))
    for k in ("load_module", "load_module_hook", "trigger", "late_trigger"):
        if g[k] is not None and word(g[k]) is None: bad += 1; print(f"BAD  {k}: {g[k]:08X} is outside the file")
    for s in seg:
        if s[0] == 1 and s[2] < g["ee_heap_end"] and s[2] + s[5] > g["ee_loader"]:
            bad += 1; print(f"BAD  memory: the program itself occupies {s[2]:08X}-{s[2] + s[5]:08X}")
    return bad

if __name__ == "__main__":
    if len(sys.argv) != 4 or sys.argv[2] not in ("--out", "--elf"): raise SystemExit(__doc__)
    g = load(sys.argv[1])
    if sys.argv[2] == "--elf": sys.exit(bool(check_elf(g, sys.argv[3])))
    os.makedirs(sys.argv[3], exist_ok=True)
    for n, s in (("irxme_game.h", header(g)), ("game.mk", make(g))): open(os.path.join(sys.argv[3], n), "w").write(s)
