# Real console (experimental)

**Nobody has run this on a real PS2 yet.** It works in PCSX2 with an emulated USB drive, which
is more forgiving than a console. Back up your memory cards before you try it.

A console can't read pnach files and has no `host:`. [Neutrino](https://github.com/rickgaiser/neutrino)
fills both gaps: it applies the patches, loads the core, and keeps the drivers for your drive
running during the game. Its own files stay as they are.

You need:

- Neutrino **1.9.0-beta6** or a later version with cheat support. 1.8.0 can't apply the patches.
- A way to start homebrew, for example uLaunchELF.
- A drive formatted as FAT32 or exFAT. An ISO over 4 GB needs exFAT.
- The game as an original disc or an ISO.

## Set it up

1. Copy the two files from `neutrino/modules` and the ones from `neutrino/config` into the folders
   of the same name in your Neutrino folder.
2. Create `mods/<game>` on the drive and put there what goes next to the game on a PC:

```
USB drive
    p3f.iso                         (not needed with a disc)
    mods/
        p3fes/
            irxme/p3fes/        hostfs.irx, plugins.txt, your plugins
            DATA/ BTL/ ...          replacement files
```

`plugins.txt` and plugins are the same files as for PCSX2.

## Choose the drive and the source

Neutrino's command line decides both, and only loads the drivers for the drive you name:

| Game from | Mods from | Command |
|---|---|---|
| ISO on USB | the same drive | `neutrino.elf -bsd=usb -dvd=mass:p3f.iso -cfg=irxme-p3fes` |
| Disc | USB | `neutrino.elf -bsd=usb -cfg=irxme-p3fes-disc` |

Use `-bsd=mx4sio`, `-bsd=ata` or `-bsd=ilink` for other drives. These have not been tried. ISO and
mods must be on the same drive. The network and MMCE drivers don't work with this yet, because
they are not block devices.

The `-disc` file is needed because Neutrino 1.9.0-beta6 writes to address 0 when it runs a game from its
original disc. It works around that.

Launchers for Neutrino usually have a place for extra arguments. Add `-cfg=irxme-p3fes`.

To use another folder than `/mods/p3fes`, change `root=` in `config/irxme-p3fes.toml`.

## Limits

- Read only. Plugins can't write files.
- At most 1024 files in the mods folder, 8 folders deep, up to 4 GB each.
- Names may only contain ASCII characters.
- Drives with 512-byte sectors, partitioned as MBR or not at all. GPT isn't supported.
- USB on the PS2 is slow. Large replaced files may load slowly or stutter.
- The drivers and the core take memory from the game's second processor. Persona 3 FES has about
  700 KB left in its opening. Other games may have less.

## How it works

- `tools/patches.cpp` turns the loader into codes for Neutrino's cheat engine. They run once,
  when the start-up code calls `main()`; `neutrino` in `game.hpp` says where that is.
- `irxmefs.irx` (`hw/irxmefs`) is loaded between Neutrino's `fhi_bd.irx` and the drivers. It takes over the
  function drivers report to, so it can share the drive with Neutrino, and offers the mods folder
  as `host:`.
- The core is loaded by Neutrino after each IOP reset, and waits for the game to reach the loader
  before it loads plugins.

## The test kit

```bash
./irxme kit p3fes --neutrino FOLDER [--mods FOLDER]
```

packs Neutrino, the drivers, a self-test and programs that start everything from uLaunchELF into one
zip. `FOLDER` is an unpacked Neutrino release with its `LICENSE` file added. The self-test
(`games/p3fes/plugins/hwtest`) shows its results on the TV. [Instructions](HARDWARE_TEST.md)

## Testing in PCSX2

PCSX2 can start `neutrino.elf` and emulate a USB drive (`[USB1]`, `Type = Msd`). It always answers
`host:` itself, even with Host Filesystem off, so `irxmefs.irx` never sees a request unless that is
prevented.
