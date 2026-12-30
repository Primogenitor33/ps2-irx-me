#!/usr/bin/env python3
"""bin2h.py image.bin out.h symbol - embed an EE image, padded for SIF DMA."""
import sys
d = open(sys.argv[1], "rb").read()
d += b"\0" * (-len(d) % 16)
n = sys.argv[3]
w = [int.from_bytes(d[i:i+4], "little") for i in range(0, len(d), 4)]
with open(sys.argv[2], "w") as f:
    f.write(f"static unsigned int {n}[] __attribute__((aligned(16))) = {{\n")
    for i in range(0, len(w), 8):
        f.write("\t" + ", ".join(f"0x{x:08x}" for x in w[i:i+8]) + ",\n")
    f.write(f"}};\nenum {{ {n}_size = {len(d)} }};\n")
