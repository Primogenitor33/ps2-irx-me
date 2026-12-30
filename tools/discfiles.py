#!/usr/bin/env python3
"""Get files out of your own Persona 3 FES disc image, and put replacements into
PAK archives (.BIN/.PAK). Needs an .iso; convert a .chd with
    chdman extractdvd -i game.chd -o game.iso

  discfiles.py ls  game.iso [DIR]                       e.g. DATA.CVM/FIELD/SCRIPT
  discfiles.py get game.iso PATH OUT                    e.g. BTL.CVM/SND_BENC/PANEL/BP_ALL.BIN
  discfiles.py pak-ls  ARCHIVE
  discfiles.py pak-set ARCHIVE NAME FILE [NAME FILE...] -o OUT
"""
import os, struct, sys

class Image:
    """ISO 9660, either the disc or a CVM container inside it."""
    def __init__(s, f, base=0):
        s.f, s.base = f, base
        pvd = s.sectors(16, 2048)
        if pvd[1:6] != b"CD001": raise SystemExit("not an ISO image (convert a .chd first)")
        s.root = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0], True
    def sectors(s, lba, n): s.f.seek(s.base + lba * 2048); return s.f.read(n)
    def entries(s, e):
        d, i, out = s.sectors(e[0], e[1]), 0, {}
        while i < len(d):
            if not d[i]: i = (i // 2048 + 1) * 2048; continue
            name = d[i + 33:i + 33 + d[i + 32]]
            if name not in (b"\0", b"\1"):
                out[name.decode("latin1").split(";")[0].upper()] = (
                    struct.unpack_from("<I", d, i + 2)[0], struct.unpack_from("<I", d, i + 10)[0], bool(d[i + 25] & 2))
            i += d[i]
        return out
    def find(s, path):
        img, e = s, s.root
        for part in [p.upper() for p in path.replace("\\", "/").split("/") if p]:
            if not e[2]:                                   # a CVM: continue inside it
                img = Image(img.f, img.base + e[0] * 2048 + 0x1800); e = img.root
            d = img.entries(e)
            if part not in d: raise SystemExit(f"{part} not found in {path}")
            e = d[part]
        return img, e

def unpack(d):
    out, i = [], 0
    while i + 256 <= len(d) and d[i]:
        n, = struct.unpack_from("<I", d, i + 252); end = i + 256 + (n + 63 & ~63)
        out.append([d[i:i + 252], d[i + 256:i + 256 + n], d[i + 256 + n:end]]); i = end
    if not out: raise SystemExit("not a PAK archive")
    return out, d[i:]
name = lambda e: e[0].split(b"\0")[0].decode("latin1")

def main(a):
    if len(a) >= 2 and a[0] == "ls":
        img, e = Image(open(a[1], "rb")).find(a[2] if len(a) > 2 else "")
        if not e[2]: img = Image(img.f, img.base + e[0] * 2048 + 0x1800); e = img.root
        for k, v in sorted(img.entries(e).items()): print(f"{'<dir>' if v[2] else v[1]:>12}  {k}")
    elif len(a) == 4 and a[0] == "get":
        img, e = Image(open(a[1], "rb")).find(a[2])
        if e[2]: raise SystemExit("that is a directory")
        os.makedirs(os.path.dirname(os.path.abspath(a[3])), exist_ok=True)
        open(a[3], "wb").write(img.sectors(e[0], e[1]))
    elif len(a) == 2 and a[0] == "pak-ls":
        for e in unpack(open(a[1], "rb").read())[0]: print(f"{len(e[1]):>12}  {name(e)}")
    elif len(a) >= 6 and a[0] == "pak-set" and a[-2] == "-o" and len(a) % 2 == 0:
        files, tail = unpack(open(a[1], "rb").read())
        for want, src in zip(a[2:-2:2], a[3:-2:2]):
            hit = [e for e in files if want.lower() in (name(e).lower(), name(e).lower().split("/")[-1])]
            if len(hit) != 1: raise SystemExit(f"{want}: {len(hit)} matches in {a[1]}")
            hit[0][1] = open(src, "rb").read(); hit[0][2] = b"\0" * (-len(hit[0][1]) % 64)
        os.makedirs(os.path.dirname(os.path.abspath(a[-1])), exist_ok=True)
        open(a[-1], "wb").write(b"".join(h + struct.pack("<I", len(b)) + b + p for h, b, p in files) + tail)
    else: raise SystemExit(__doc__)
main(sys.argv[1:])
