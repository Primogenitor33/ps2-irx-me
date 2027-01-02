# Changelog

## Unreleased

**Plugins**

- EE code in an `.irx` no longer needs a fixed address. `install()` puts it wherever there is room, so two mods can't want the same place.
  Take `IRXME_EE_SLOT` or `IRXME_EE_ADDRESS` out and build again. It works with older versions of `irxme.irx` too. `ee::name` is no `constexpr`
  any more then. Plugins that keep the line, and those already built, work as before.
- New functions `publish()` and `published()`: a plugin finds another one by name, in any order, and notices if it isn't there. Plugins
  that use them need this version of `irxme.irx`.
- A `.ram` plugin only asks for a newer `irxme.irx` if it uses something new.
- 4 KB less memory for plugins: 955 KB in Persona 3 FES, 359 KB in Ratchet & Clank.
- In Ratchet & Clank the loader has moved. Replace the pnach and `irxme.irx` together, or on a console the whole `neutrino` folder.

**Real consoles**

- The launcher has a new look: black, with a colour for each game, larger text and a PS2 that watches what you do.
- Its messages are shorter. "Hard disk, installed" is called "HDD" now, and "Hard disk, ISO on exFAT" is "HDD (exFAT)". Files with settings stay
  as they are.
- A game's colour is `neutrino.accent` in its description.

**Mods on the disc (prototype)**

- `irxme disc build` makes a copy of your disc image that has the mods in it and loads them by itself, meant for a PS3's PS2 emulator. Persona 3
  FES starts that way on a real PS3 too, with its plugins. See "Mods on the disc" in `docs/HARDWARE.md`.
- `irxme disc hdd` makes the image of a PS2 hard disk with the mods on it. That disc image uses it if there is one, so mods can change
  without a new disc image, and can save.

- A first launcher for the PS3, in `ps3/launcher`. It shows what is ready and starts the disc image through webMAN. An earlier
  version ran on a real PS3, mounting the disc image from there still has to be tried again.
- A patch for the PS3's PS2 emulator, which reads mods from the PS3's hard drive. The launcher installs it and prepares the mods by itself. How to build it yourself is in
  `ps3/README.md`. Mods can save there: on the PS3, or directly on a USB drive. Both work on a real PS3.
  Saving was very slow there. It now takes a tenth of the commands or less, which still has to be tried on a PS3.

## 1.1.0

Plugins built for 1.0.0 keep working, with one rare exception, see "Plugins". On a real PS2, replace the launcher and the
`neutrino` folder together.

**Real consoles**

- An ISO can have any name, on every drive. The launcher finds it by the game's program, such as `SLUS_216.21`, and also looks into
  the folders `DVD` and `CD`. `p3fes.iso` and `rac1.iso` still work.
- Mods on the PS2's own hard disk: in a partition called `mods` or `+mods`, the game's folder can be at the top, as `p3fes`. Capitals
  don't matter in any of these names. New in the documentation: how to make such a partition from a PC, on Linux and Windows. See
  [The PS2's own hard disk](docs/HARDWARE.md#the-ps2s-own-hard-disk-apa).
- With many files on that hard disk, the list of files is made much faster. A slow disk could take so long that all mods were
  switched off.
- The launcher also makes `overlay.vfs` on an exFAT or FAT32 hard disk, on MX4SIO and on iLink. "Hard disk" for the mods works with
  these formats too.
- If a game's mods folder is missing, the launcher stops, names it and shows what it found instead. Before, only
  `cannot open host:...` showed up later.
- A game from disc: the launcher waits until the drive has recognised the disc. Shortly after switching on, Neutrino could stop with
  "Unable to open SYSTEM.CNF from disk".
- The launcher stops its drivers and the USB controller before it goes back to the PS2 menu. Opening it again from there could hang.
- The loader and mods could read old values from the IOP's data cache instead of what the game's side had just written. PCSX2 doesn't
  have this cache.
- The core and the console's file driver set their variables to zero themselves when they start, and log it if that was needed. On a
  real PS2, Persona 3 FES sometimes froze at the start after a session of another game, with signs of leftovers in them.
- The list of loaded mods stays on the TV for 15 seconds instead of 5. The self-test shows the values it got when the hook check fails.

**Games**

- Ratchet & Clank could freeze when a frame took too long, for example while a plugin copied a lot of memory at once. The game keeps
  other data in the stack pointer while it draws, and its registers were lost if the core interrupted it there. The core now waits
  for the next frame then.
- Ratchet & Clank: `on_frame` and `IRXME_EVERY_FRAME` did nothing after "Load Game" on the first title screen, because the game turns
  the vertical blank interrupt off after a movie.
- Ratchet & Clank: `bolts_collected` is one counter per level, and `level` is new.

**Plugins**

- Hooks in EE code (`hook_native`, and `hook` in main RAM plugins) keep the registers that the original might have left alone. Two
  mods could disturb each other before: with Widescreen 1.1, the entries of Quick Travel+'s list were drawn on top of each other.
  Finished plugins don't have to be built again, with one exception: if a replacement reads its return address or its caller's stack,
  it now has to be placed with `hook_jump`.
- New: `hook_jump`, for assembly that goes on elsewhere instead of returning, or needs the return address or the caller's stack. It
  keeps no registers, as `hook_native` did before. Plugins that use it also work with 1.0.0.
- New folder `compiler`: compiles plugins on 64-bit Windows, Linux and WSL without installing anything. For mod managers, which can
  use this repository as a submodule.
- If the game goes on without mods, the loader no longer tries to load them into the running game.

## 1.0.0

The first full release. Plugins built for 0.9.x and 0.10.0 keep working.

Two downloads: `pcsx2` for the emulator and `console` for a real PS2. Both have all supported games.

**Real consoles**

- **Playing on a real PS2 is no longer experimental.** Through Neutrino, with the game from disc, USB or the hard disk.
- **A launcher.** The console package has `irxme.elf`, Neutrino with our drivers and the HostFS plugin where no mod
  manager brings it. It shows the supported games, and the settings for where each game and its mods are. See
  [The launcher](docs/HARDWARE.md#the-launcher).
- **Plugins can write files.** They go into one container, `overlay.vfs`, that is laid over the mods folder. The launcher makes
  it, `irxme vfs` opens it on a PC. No other file on the drive changes. See [Writing files](docs/HARDWARE.md#writing-files).
- **Mods from the PS2's internal hard disk** in its own format: APA partitions with PFS. The game can be installed
  there too. See [Real console](docs/HARDWARE.md#the-ps2s-own-hard-disk-apa).
- A log on the TV shows which mods were loaded, problems first.
- Fixed: playing from the original disc with Neutrino wrote to address 0, which a real console may
  not survive. The launcher takes care of it. Without it, use `-cfg=irxme-<game>-disc`.

**Games**

- **Second game: Ratchet & Clank** (US), with file replacement by disc position.
- Games that load their modules from memory instead of by path.
- Games that replace their own code: `on_code_change()` and `find()`.
- `irxme disc entries`, `entry`, `unwad` and `wad` for Ratchet & Clank's disc.

**Plugins**

- **Plugins can live in main RAM and take no IOP memory.** Put everything in `ee/`, include `irxme_ram.hpp`, get a
  `.ram` file. `plugins/ram_template` is a starting point. They can load and save files, with `File`.
- **No limit on hooks any more**, nor on per-frame callbacks and memory blocks. The tables grow as needed.
- `find()` sees the game's own code where other plugins have hooks, so several mods can look for the same function.
- New functions `on_loaded()`, `spare_iop_memory()` and `on_message()`.
- The log says when hooked calls ran without the mods' code, and how much memory is left.

**Memory**

- A plugin that would take the IOP memory the game needs is refused, with a message, instead of freezing the game.
- Mods that don't fit before the game's drivers can load after them, in games that have room again then.
- A game can list smaller drivers for a console. The first is a USB driver that leaves 31 KB more in Ratchet & Clank. See
  [IOP memory](docs/HARDWARE.md#iop-memory).
- 76 KB more main RAM for plugins in every game, and plugin memory below `00100000`, which needs no patch to the game.

## 0.10.0

- **Everything is C++23 now**: loader, core, SDK, plugins, build tool, simulator and tests. Before it was
  C, assembly, Python, Make, shell, linker scripts and TOML.
- **Plugins already built with 0.9.x keep working.** They only have to be ported to be built again.
- **Plugin source has to be ported.** `irxme.h` is now `irxme.hpp`, `irxme_ee.h` and `irxme_ee.inc` are now
  `irxme_ee.hpp`, and the plugin guide shows the new form. The last version for C is 0.9.1.
- Plugins need no Makefile and no `imports.lst`.
- `irxme` replaces `make` and the Python tools. Python and make are no longer required.
- Game descriptions are `games/<id>/game.hpp` and are checked while compiling.

## 0.9.1

- **Fixed: plugins with C code on the EE could freeze the game at random.** Their stack was
  sometimes only 8-byte aligned. If the game switched threads at that moment, `gp` and `at` came
  back damaged. **Rebuild every plugin that has a `.c` file in `EE_SRC`**; the source needs no
  change. Found by alexankitty.
- The simulator checks the alignment, and knows float math and multiply-add.

## 0.9.0

First public version.

- One description file per game (`games/<id>/game.toml`). Persona 3 FES is the first.
- Loader pnach that starts `irxme.irx` from `host:`, with an optional late variant.
- SDK: memory access, EE heap, calls, function hooks, mid-function hooks, native EE
  hooks, per-frame callbacks, in-place patches, EE payloads in C or assembly.
- `hostfs.irx`: replaces IOP modules in any game, and all files in Persona 3 FES, where it
  reimplements TGE's HostFS pnach.
- Experimental support for a real console through Neutrino, from disc or ISO, with mods on USB.
- `tools/discfiles.py` to extract files from your disc image and edit PAK archives.
