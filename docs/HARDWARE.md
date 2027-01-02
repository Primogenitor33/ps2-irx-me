# Real console

Mods run on a real PS2 as they do in PCSX2. **To play, download the console package** from the
[latest release](https://github.com/Primogenitor33/ps2-irx-me/releases/latest) and follow its `README.txt`. This page has the details.
Back up your memory cards before you play with mods.

A console can't read pnach files and has no `host:`. [Neutrino](https://github.com/rickgaiser/neutrino)
fills both gaps: it applies the patches, loads the core, and keeps the drivers for your drive
running during the game. Its own files stay as they are.

You need:

- Neutrino **1.9.0-beta6** or a later version with cheat support. 1.8.0 can't apply the patches. The console package
  contains it.
- A way to start homebrew, for example uLaunchELF.
- A drive formatted as FAT32 or exFAT (an ISO over 4 GB needs exFAT), or the PS2's internal hard disk in its own format (APA).
- The game as an original disc or an ISO.

## The launcher

The console package has everything for a drive: `irxme.elf`, `neutrino/` with our files, and `mods/`. To make it yourself,
use `irxme console --neutrino FOLDER`. The
output of a mod manager with the folders `mods` and `neutrino` is copied over it. [`console/README.txt`](../console/README.txt)
is the guide for players.

`irxme.elf` shows the supported games. For each, its settings say where the game is (disc, USB, "HDD" for
a game installed on the hard disk, "HDD (exFAT)" for an ISO on an exFAT or FAT32 hard disk, MX4SIO, iLink) and where the mods are.
Game and mods can be on two drives if the mods are on USB or the hard disk.

An ISO can have any name. The launcher looks into the files on the chosen drive for the one that has the game's program, such
as `SLUS_216.21`: next to itself, at the top of the drive, and in OPL's folders `DVD` and `CD`. An installed game is found the
same way. If looking doesn't work on some drive, `p3fes.iso` at its top is tried, and a path in `irxme.cfg` is taken as it is.
Mods are always in `mods/p3fes`, next to the launcher or at the top of another drive.

"Opening", "Looking for", "Waiting for Disc" and "Starting" show what it is doing. If something is wrong, it stops and says what, for example
"No Mods in /mods/p3fes", with what it found on that drive instead.

It writes the settings into `irxme.cfg`. That file also takes what the menu doesn't offer:

```ini
# no menu, start this one right away:
start = p3fes

[p3fes]
game = usb:/games/persona.iso
mods = hdd:/other/p3fes
# log, none, or test with the files of "irxme console --test":
screen = none
# only if a game with smaller drivers has trouble with your drive, see "IOP memory":
memory = normal
# an option for Neutrino:
-gsm=fp2
```

The launcher makes this file when settings are changed for the first time. Programs that write it should leave one that is
there already alone, and `overlay.vfs` too: both belong to the player.

The rest of this page is for using Neutrino without the launcher.

## Set it up

1. Use the `neutrino` folder of the console package. Or copy its `modules/irxme-<game>.irx`, `modules/irxmefs.irx` and
   `config/irxme-*.toml` into the folders of the same name of another Neutrino.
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

Use `-bsd=mx4sio` or `-bsd=ilink` for other drives, and `-bsd=ata` also for a FAT32 or exFAT hard disk. Without
the launcher, ISO and mods must be on the same drive. The network and MMCE drivers don't work with this yet, because
they are not block devices.

The `-disc` file is needed because Neutrino 1.9.0-beta6 writes to address 0 when it runs a game from its
original disc. It works around that.

Launchers for Neutrino usually have a place for extra arguments. Add `-cfg=irxme-p3fes`.

To use another folder than `/mods/p3fes`, change `root=` in `config/irxme-p3fes.toml`.

## The PS2's own hard disk (APA)

- **The game** is installed the usual way, for example with hdl-dump or OPL's PC tools. After `hdl:` comes its title exactly
  as it was installed, or the name of its partition, such as `PP.SLUS-21621..PERSONA_3_FES`.
- **The mods** go into the folder `mods/p3fes` of any normal (PFS) partition, such as `+OPL` or `__common`. wLaunchELF can copy
  them there from a USB drive, and pfsshell [from a PC](#a-partition-for-the-mods-from-a-pc). The first partition that has the folder is used.
  In a partition called `mods` or `+mods`, in capitals or not, `p3fes` can also be at the top, without the folder `mods`.
- Neutrino itself can stay on a USB drive or memory card.

### A partition for the mods, from a PC

The disk has to be connected to the PC, and it needs the PS2's format already: a disk that OPL, wLaunchELF or hdl-dump works with has it.
If there is a `+OPL` partition with some space left, you don't need another one. Copy the mods there.

[pfsshell](https://github.com/ps2homebrew/pfsshell/releases) makes the partition, on Linux and on Windows with the same commands.
**Look twice at which disk you choose.** pfsshell writes to any disk you name, also to the one with your system. Never use
`initialize`: it erases the whole disk.

**1. Find the disk and start pfsshell**

Linux:

```bash
lsblk -d -o NAME,SIZE,MODEL            # for example sdb
chmod +x pfsshell
sudo ./pfsshell
```

Windows, in PowerShell as administrator. If Windows offers to initialize or format the disk, say no:

```powershell
Get-Disk | Select-Object Number, FriendlyName, Size      # for example 2
.\pfsshell.exe
```

**2. Make the partition**

Type this in pfsshell. The first line is `device /dev/sdb` on Linux and `device \\.\PhysicalDrive2` on Windows, with the name or number of your disk:

```
device /dev/sdb
ls
mkpart +MODS 1G PFS
```

`ls` has to show the PS2's partitions, such as `__system` and `__common`. If it doesn't, this is the wrong disk or it has another format: stop here
with `exit`. `mkpart` also formats the new partition. 512M is enough for most mods. With another name than `+MODS`, the partition
needs a folder `mods`, and `p3fes` goes in there.

**3. Copy the mods**

`put` copies one file at a time, from the folder where pfsshell was started or the one chosen with `lcd`, on Windows for example
`lcd "C:\my mods\p3fes\irxme\p3fes"`. Names with spaces need the quotation marks. This is enough for a few plugins:

```
mount +MODS
mkdir p3fes
cd p3fes
mkdir irxme
cd irxme
mkdir p3fes
cd p3fes
lcd /home/me/mods/p3fes/irxme/p3fes
put hostfs.irx
put plugins.txt
umount
exit
```

To replace a file, delete it with `rm` first. If the new one is shorter, the end of the old one would stay otherwise.

For whole folders, `pfsfuse` from the same page shows the partition as a normal folder or drive. Close pfsshell before.

Linux. It needs version 2 of the FUSE library, on Ubuntu the package `libfuse2t64` (`libfuse2` before 24.04):

```bash
chmod +x pfsfuse
mkdir ps2
sudo ./pfsfuse --partition=+MODS /dev/sdb ps2
sudo cp -r mods/p3fes ps2/
sudo umount ps2
```

Windows, with [Dokany](https://github.com/dokan-dev/dokany/wiki/Installation) installed, as administrator. `M` is a free drive letter:

```powershell
.\pfsfuse.exe --partition=+MODS \\.\PhysicalDrive2 M -o volname=MODS
```

Copy the folder `p3fes` out of `mods` to `M:` in the Explorer. Then, in a second window: `dokanctl.exe /u M`. It is in Dokany's folder.

Without `pfsfuse`, copy `p3fes` to a USB drive and let wLaunchELF on the PS2 paste it into `hdd0:/+MODS/`.

**4. On the PS2**

Choose "HDD" for the mods in the launcher. It finds the partition by the folder `p3fes` (or `rac1`), and makes `overlay.vfs` there. If it doesn't find it,
it shows what is in each partition instead.

## Writing files

Everything that is written goes into one file, `overlay.vfs` in the mods folder, next to `irxme/`. The launcher makes it when
a game is started and there is none, on every drive. Without the launcher, or for another size than 1 MB, make it on a PC:

```bash
irxme vfs create overlay.vfs 1024      # KB, from 64 to 65536
```

It is laid over the folder. `host:` shows both together, and everything that is written goes into this one file:

- A new file is created in it.
- A changed file is copied into it first. The one in the mods folder stays as it is.
- A deleted file is only hidden.

The drive's own file system is never changed, so a power cut can't damage it. Inside the container, every file has
either its old or its new contents afterwards: a new version counts from the moment it is closed.

`irxme vfs list`, `get`, `put` and `remove` look inside on a PC. `remove` undoes a change, the mods folder's file counts
again. Copy the file to the drive as a whole, never create it there with a tool that leaves it unwritten. It works on
FAT32, exFAT and APA drives, for up to 64 files with paths of up to 51 letters. It takes 7 KB of IOP memory, but only once
something has been written.

PCSX2 doesn't need it: there `host:` writes ordinary files.

## IOP memory

The game's drivers, Neutrino and the mods share 2 MB. A game that has little left can list ways to save some, as `savings` in
its `game.hpp`. What each one does is in [`tools/savings.cpp`](../tools/savings.cpp). There is one so far:

| | Saves | Used by | How |
|---|---|---|---|
| `SMALL_USB` | 31 KB | Ratchet & Clank | A copy of Neutrino's USB driver with room for 6 devices and 32 requests at a time instead of 16 and 256 |

The HostFS of Ratchet & Clank keeps its list of files in main RAM and only 4 KB of buffer for good. When all mods are loaded,
it takes up to 16 KB of what is left, because small pieces make reading over USB slow. Other mods should do the same with
memory they can do without: ask for it in [`on_loaded()`](API.md#after-loading), when every mod has got what it needs.

`irxme console` makes the smaller driver and `bsd-usb-small.toml` next to Neutrino's own files, which stay as they are. The
launcher uses it for games that list it. Without the launcher, use `-bsd=usb-small`. In PCSX2 it reads as fast as the normal
one.

A game can also have room again once its drivers have what they need. Ratchet & Clank does: its sound driver wants 240 KB in one
piece, and whatever keeps that free can be used afterwards. A plugin that doesn't fit at first then waits, and loads right
after the drivers, before the first picture. The log says so. Nothing has to be set for it, but the order in `plugins.txt`
decides who waits, so put plugins that replace files or change the game's start first. A plugin whose file is large itself
may not find two pieces of memory at that point, one for the file and one for the module: then it isn't loaded, and only the
log tells. For a game, this is `late_load` and `iop_needed_late` in its `game.hpp`.

## Tested

On an SCPH-50001:

| | |
|---|---|
| Persona 3 FES from an ISO on a USB drive | The self-test, and mods |
| An ISO with a name of its own, found by the launcher, ISO and mods on USB | The game starts, and mods |
| Ratchet & Clank from its disc, mods on USB | The self-test, replaced files, and a plugin in main RAM |
| Ratchet & Clank from its disc, mods on the internal hard disk (APA) | The same, writing files, and 37 minutes on three planets |
| Persona 3 FES installed on the internal hard disk, mods there too (APA) | The self-test, 5 starts with 15 mods, a replaced file, and 15 minutes with two battles |
| Ratchet & Clank from its disc right after switching on | 3 times, started by a command over the network |
| Back to the PS2 menu and into the launcher again | 3 times, started by a command over the network |
| Persona 3 FES after Ratchet & Clank from its disc, without switching off in between | It starts |
| The launcher with its new look | Both games start |

In PCSX2 with emulated drives, which are more forgiving than real ones, so far: finding such an ISO on a
FAT32 hard disk, the smaller USB driver, plugins that load after the game's drivers, and EE code without a fixed address. MX4SIO, iLink and FAT32 or exFAT hard disks have not been tried on a console yet.

If something doesn't work, a [bug report](https://github.com/Primogenitor33/ps2-irx-me/issues) with the console's model number and
what the TV shows with `screen = log` or `screen = test` helps.

## Mods on the disc

A prototype for the PS2 emulator of a PS3, which has neither `host:` nor Neutrino. Only Persona 3 FES. It starts on a real PS3
(custom firmware, `ps2_netemu` build 17495) and its plugins run there. Longer play hasn't been checked, everything else only ran in PCSX2.
Mods in a folder on the PS3's hard drive are the plan instead, see [`ps3/launcher`](../ps3/launcher/README.md).

    irxme build p3fes
    irxme disc build p3fes game.iso MODS new.iso

`MODS` is the folder you'd have next to the game for PCSX2, with `irxme` and the replaced files in it. The result is a copy of your image, with:

- the loader inside the game's program, so no pnach or cheat is needed
- `DISCFS.IRX` (`hw/discfs`), which makes the mods readable as `host:` through the game's own disc driver
- `DEV9.IRX`, `ATAD.IRX` and `HDDFS.IRX` (`hw/hddfs`), which do the same for mods on a [PS2 hard disk](#mods-on-a-hard-disk-image)
- the mods in `mods/<game>`, after the game's files. Those stay where they were.

An image larger than a DVD5 gets a header for a second layer. Nothing can be written to such a disc: mods can't save settings, and to change
mods, build the image again. The emulator may know a game by its program, which is a different one now.

What the PS3 Developer wiki says about that emulator (`ps2_netemu`), none of it tried with this yet:

- It only runs image files, and its own image descriptor has an example of 5.3 GB, more than a DVD5.
- It translates the game's code, and notices changed code only when the game empties the instruction cache, which our core does after each change.
  Command 0x21 with 0 takes part of that away, and games that load code while running have trouble with it. Sony's own config for Persona
  3 FES (it was sold for the PS3) has that command, so leave it out. The rest of that config fits our program.
- If hooks still fail, command 0x01 with 0x0E makes the emulator translate everything again when the game reaches an address.
- It has no virtual PS2 hard disk: build 17495 has nothing in it about one. Only the emulator of the first PS3s, with a PS2's chips inside, knows
  `IMAGE.DAT`. So "Mods on a hard disk image" is no way for newer PS3s.
- Command 0x28 with 0 makes seeking instant. Mods and game files lie far apart on the disc.

### Mods on a hard disk image

    irxme disc hdd p3fes MODS IMAGE.DAT [GB]

makes the image of a PS2 hard disk with the mods in a partition `mods`. Half of its size, 1 to 128 GB, is for them. The disc image looks for
them there first, and takes the ones on the disc only if there is no disk or it has no mods. So the disc image can be made once, with an empty
folder as `MODS`, and only the disk changes. Mods can write, the image has an [`overlay.vfs`](#writing-files) of 1 MB unless your folder
has one.

This only ran in PCSX2, where the file can be chosen as the hard disk in the settings. Build a new image only while nothing uses the
old one, and note that what mods saved in the old one is lost.

`tools/iso.cpp` builds the disc image, `tools/disk.cpp` the hard disk. `discfs.irx` holds the disc driver's lock for each read, like the system does for the game. Otherwise the
game's own reading fails when a mod reads at the same moment.

## Limits

- Plugins can only write if the mods folder has an [`overlay.vfs`](#writing-files).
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

`irxme console --neutrino FOLDER --test` adds a self-test. Set `screen = test` in `irxme.cfg`: before the game starts, it checks
hooks, calls, reading and writing, and shows the results on the TV.

## Testing in PCSX2

PCSX2 can start `neutrino.elf` and emulate a USB drive (`[USB1]`, `Type = Msd`). It always answers
`host:` itself, even with Host Filesystem off, so `irxmefs.irx` never sees a request unless that is
prevented.
