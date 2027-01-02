# Persona 3 FES with mods on a PS3, built by yourself (prototype)

The disc image stays as it is, the mods are in a folder on the PS3's hard drive. **The patched emulator hasn't run on a PS3 yet, and mods can't
save.** The same mods did run on a real PS3 from a disc image that had them in it.

You need:

- a PS3 with custom firmware, Cobra and webMAN MOD
- your own disc image (`.iso`) of Persona 3 FES, US, `SLUS_216.21`
- `ps2_netemu.self` from your own PS3, in `/dev_flash/ps2emu`: build 17495 with Cobra's patch, which is 2,605,472 bytes large
- a program that decrypts and encrypts `.self` files, with its keys. This project has neither, and no part of Sony's emulator. Please don't add
  them, also not in issues or pull requests
- Linux or WSL with the toolchain for the PS2, see [`docs/TOOLCHAIN.md`](../docs/TOOLCHAIN.md), and the
  [one for the PS3](launcher/README.md#building)

All commands are for the repository's folder.

## 1. The launcher

See [`launcher`](launcher/README.md#building). The result is `irxme-ps3.pkg`.

## 2. The list for the disc

`MODS` is the folder you'd have next to the game for PCSX2, with `irxme/p3fes/plugins.txt` in it.

    g++ -std=c++23 -O2 -Iinclude -Igames -o irxme tools/*.cpp games/games.cpp
    ./irxme build p3fes
    ./irxme disc map p3fes game.iso MODS disc.map

`disc.map` has the game's program in it, so don't share it either. It only fits this disc image and these mods: make it again when a mod
changes, otherwise the game may not start.

## 3. The emulator

1. Decrypt `ps2_netemu.self` to `ps2_netemu.elf`.
2. Put our code in, as in [`emulator`](emulator/README.md#building). The result is `ps2_netemu.irxme.elf`. If yours is another version, the program says so
   and writes nothing.
3. Encrypt that to `ps2_netemu.irxme.self`, with your original as the template, or with these values:

| | |
|---|---|
| File type | SELF, compressed |
| Program type | LV2 |
| Key revision | 00 |
| Auth ID | 1020000401000001 |
| Vendor ID | 02000003 |
| Version | 0004009000000000 (4.90) |

Nobody checks the signature with custom firmware. But the PS3 only loads this program from an encrypted file.

## 4. On the PS3

| | |
|---|---|
| `/dev_hdd0/PS2ISO` | The unchanged disc image |
| next to it, `<its whole name>.CONFIG` | e.g. `game.iso.CONFIG`, may be an empty file. Without it, webMAN takes Sony's settings for this game. Those contain a command that can stop mods from working, see [`docs/HARDWARE.md`](../docs/HARDWARE.md#mods-on-the-disc) |
| `/dev_hdd0/irxme/disc.map` | |
| `/dev_hdd0/irxme/mods/p3fes` | What is in `MODS`, nothing else |
| `/dev_hdd0/irxme/ps2_netemu.irxme.self` | |

Keep a copy of the original `ps2_netemu.self` on your PC. Install the package, start PS2-IRX-ME and choose Install Patch: it makes a backup
first. Don't switch the PS3 off meanwhile. Then choose Start, and start the game in the PS3's menu. If PS2 games don't start anymore, choose
Restore Original.
