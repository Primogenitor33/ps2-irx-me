"""Both loader and agent must sit where game.toml says, and nowhere a real game does."""
import struct
def run(t):
    m = t.machine(t.tree("hostfs.irx\n"), "basic", t.EARLY); m.run()
    W = lambda a: struct.unpack_from("<I", m.eemem, a)[0]
    t.ok("entry code of this game ran", W(0x300060) == 0x12345678, hex(W(0x300060)))
    t.ok("agent at this game's address", W(t.g["ee_core"]) == 0x4D585249 and not any(m.eemem[0x9AC000:0xAAD000]))
