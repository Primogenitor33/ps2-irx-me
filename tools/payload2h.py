#!/usr/bin/env python3
"""payload2h.py payload.elf out.h - emit ee_payload[] (the plugin's own memory)
and ee_patches[]: {address, bytes, words...}, ..., 0 for in-place edits."""
import struct, sys
d = open(sys.argv[1], "rb").read()
shoff, = struct.unpack_from("<I", d, 32); n, si = struct.unpack_from("<HH", d, 48)
S = [struct.unpack_from("<10I", d, shoff + 40 * i) for i in range(n)]
nm = lambda s: d[S[si][4] + s[0]:d.index(0, S[si][4] + s[0])].decode()
text, at = b"", []
for s in S:
    if nm(s) == ".text": text = d[s[4]:s[4] + s[5]] if s[1] == 1 else b"\0" * s[5]
    elif nm(s).startswith(".at.") and s[5]:
        a = int(nm(s)[4:], 16)
        assert s[3] == a and s[5] % 4 == 0, f"{nm(s)}: placed at {s[3]:#x}, {s[5]} bytes"
        at.append((a, d[s[4]:s[4] + s[5]]))
at.sort()
for (a, x), (b, _) in zip(at, at[1:]): assert a + len(x) <= b, f"patches overlap at {b:#x}"
text += b"\0" * (-len(text) % 16)
W = lambda b: [x for x, in struct.iter_unpack("<I", b)]
def arr(name, w):
    r = f"static const unsigned int {name}[] __attribute__((aligned(16), unused)) = {{\n"
    for i in range(0, len(w), 8): r += "\t" + ", ".join(f"0x{x:08x}" for x in w[i:i + 8]) + ",\n"
    return r + "};\n"
p = []
for a, x in at: p += [a, len(x)] + W(x)
open(sys.argv[2], "w").write(arr("ee_payload", W(text) or [0]) + f"enum {{ ee_payload_size = {len(text)} }};\n" + arr("ee_patches", p + [0, 0]))
