# Real console (experimental)

**Works on a real console**, an SCPH-50001 with a USB drive:

- Persona 3 FES from an ISO on the USB drive: the self-test passed, and mods worked.
- Ratchet & Clank from its disc: the self-test passed, and replaced files and a plugin in main RAM worked.

Hard disks have only been checked in PCSX2 with emulated drives, which are more forgiving. Back up your memory cards
before you try it.

A console can't read pnach files and has no `host:`. [Neutrino](https://github.com/rickgaiser/neutrino)
fills both gaps: it applies the patches, loads the core, and keeps the drivers for your drive
running during the game. Its own files stay as they are.

You need:

- Neutrino **1.9.0-beta6** or a later version with cheat support. 1.8.0 can't apply the patches.
- A way to start homebrew, for example uLaunchELF.
- A drive formatted as FAT32 or exFAT (an ISO over 4 GB needs exFAT), or the PS2's internal hard disk in its own format (APA).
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
| Hard disk, installed as for HDLoader or OPL | the same disk | `neutrino.elf -bsd=ata -bsdfs=hdl "-dvd=hdl:Persona 3 FES" -cfg=irxme-p3fes` |
| Disc | hard disk | `neutrino.elf -bsd=ata -cfg=irxme-p3fes-disc` |

Use `-bsd=mx4sio` or `-bsd=ilink` for other drives, and `-bsd=ata` also for a FAT32 or exFAT hard disk. These have not been tried. ISO and
mods must be on the same drive. The network and MMCE drivers don't work with this yet, because
they are not block devices.

The `-disc` file is needed because Neutrino 1.9.0-beta6 writes to address 0 when it runs a game from its
original disc. It works around that.

Launchers for Neutrino usually have a place for extra arguments. Add `-cfg=irxme-p3fes`.

To use another folder than `/mods/p3fes`, change `root=` in `config/irxme-p3fes.toml`.

## The PS2's own hard disk (APA)

- **The game** is installed the usual way, for example with hdl-dump or OPL's PC tools. After `hdl:` comes its title exactly
  as it was installed, or the name of its partition, such as `PP.SLUS-21621..PERSONA_3_FES`.
- **The mods** go into the folder `mods/p3fes` of any normal (PFS) partition, such as `+OPL` or `__common`. wLaunchELF can copy
  them there from a USB drive, and pfsshell from a PC. The first partition that has the folder is used.
- Neutrino itself can stay on a USB drive or memory card.

Tested in PCSX2 with a disk made by pfsshell and hdl-dump: both games with mods from the disk, and Ratchet & Clank from
its disc with mods from the disk. Not tested on a real console.

## Limits

- Read only. Plugins can't write files.
- At most 1024 files in the mods folder, 8 folders deep, up to 4 GB each.
- Names may only contain ASCII characters.
- Drives with 512-byte sectors, partitioned as MBR, as APA, or not at all. GPT isn't supported.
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

## Test it

[`hwtest`](../hwtest) makes a ready-to-copy kit with a self-test that shows its results on the TV.

## Testing in PCSX2

PCSX2 can start `neutrino.elf` and emulate a USB drive (`[USB1]`, `Type = Msd`). It always answers
`host:` itself, even with Host Filesystem off, so `irxmefs.irx` never sees a request unless that is
prevented.
