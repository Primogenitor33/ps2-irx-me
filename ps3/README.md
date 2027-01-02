# Persona 3 FES with mods on a PS3, built by yourself (prototype)

The disc image stays as it is, the mods are in a folder on the PS3's hard drive. **The patched emulator hasn't run on a PS3 yet, and mods can't
save.** The same mods did run on a real PS3 from a disc image that had them in it.

You need:

- a PS3 with custom firmware, Cobra and webMAN MOD
- your own disc image (`.iso`) of Persona 3 FES, US, `SLUS_216.21`
- `ps2_netemu.self` from your own PS3, in `/dev_flash/ps2emu`: build 17495 with Cobra's patch, which is 2,605,472 bytes large
- a scetool keyfile with your PS3's LV2 key, on a USB drive at `irxme/keys`. The launcher reads it once. This project ships no keys and no part
  of Sony's emulator; please don't add them, also not in issues or pull requests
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

The launcher patches the console's own `ps2_netemu.self` itself: it decrypts it with your LV2 key, puts our code in (the same code as in
[`emulator`](emulator/README.md#building), built into the launcher), and signs it again, keeping a backup first. If your emulator is another
version, the launcher says so and changes nothing. The only thing you bring is the key, once, on a USB drive. Nobody checks the signature with
custom firmware, but the PS3 loads the emulator only from an encrypted file, which is why the key is needed.

## 4. On the PS3

| | |
|---|---|
| `/dev_hdd0/PS2ISO` | The unchanged disc image |
| next to it, `<its whole name>.CONFIG` | e.g. `game.iso.CONFIG`, may be an empty file. Without it, webMAN takes Sony's settings for this game. Those contain a command that can stop mods from working, see [`docs/HARDWARE.md`](../docs/HARDWARE.md#mods-on-the-disc) |
| `/dev_hdd0/irxme/disc.map` | |
| `/dev_hdd0/irxme/mods/p3fes` | What is in `MODS`, nothing else |
| on a USB drive, `irxme/keys` | a scetool keyfile with the LV2 key, for the first Install Patch only |

Keep a copy of the original `ps2_netemu.self` on your PC to be safe. Install the package and start PS2-IRX-ME. The first time, put in the USB
drive with your key and choose Install Patch: it keeps the key for later and makes a backup of the emulator first. Don't switch the PS3 off
meanwhile. Then choose Start, and start the game in the PS3's menu. A later Update Patch needs no USB drive. If PS2 games don't start anymore,
choose Restore Original.
