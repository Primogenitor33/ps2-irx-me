# Changelog

## Unreleased

- **A launcher for real consoles.** `irxme console` packs `irxme.elf` with Neutrino and the drivers. It shows the supported
  games, and the settings for where each game and its mods are. See [The launcher](docs/HARDWARE.md#the-launcher).
- **Plugins can write files on a real console.** They go into one container, `overlay.vfs`, that is laid over the mods
  folder. The launcher makes it, `irxme vfs` opens it on a PC. No other file on the drive changes. See
  [Writing files](docs/HARDWARE.md#writing-files).
- **More IOP memory for mods in games that have little.** A game can list smaller drivers for a console. The first is a USB
  driver that leaves 31 KB more in Ratchet & Clank. See [IOP memory](docs/HARDWARE.md#iop-memory).
- HostFS for Ratchet & Clank leaves other mods 13 KB more IOP memory, and can replace 255 files instead of 128.
- Mods for Ratchet & Clank may use 40 KB more IOP memory. The game needs less than was kept free for it.
- **Mods that don't fit before the game's drivers can load after them**, in games that have room again then. In Ratchet &
  Clank that is another 50 KB.
- Fixed: Ratchet & Clank from the hard disk with mods on USB stopped at a black screen.
- The mod log shows problems first, and has room for more than 16 mods.
- **Mods from the PS2's internal hard disk** in its own format: APA partitions with PFS. The game can be installed
  there too. See [Real console](docs/HARDWARE.md#the-ps2s-own-hard-disk-apa).
- **Plugins can live in main RAM and take no IOP memory.** Put everything in `ee/`, include `irxme_ram.hpp`, get a
  `.ram` file. `plugins/ram_template` is a starting point.
- The example mod `bolts` for Ratchet & Clank is no longer part of this repository. Mods live on their own.
- Plugins in main RAM can load and save files, with `File`.
- `find()` sees the game's own code where other plugins have hooks, so several mods can look for the same function.
- **Second game: Ratchet & Clank** (US), with file replacement by disc position.
- Games that load their modules from memory instead of by path.
- Games that replace their own code: `on_code_change()` and `find()`.
- Plugin memory below `00100000`, which needs no patch to the game: 363 KB.
- **No limit on hooks any more**, nor on per-frame callbacks and memory blocks. The tables grow as needed.
- A plugin that would take the IOP memory the game needs is refused, with a message, instead of freezing the game.
- The log says when hooked calls ran without the mods' code, and how much memory is left.
- 76 KB more memory for plugins in every game.
- `irxme disc entries`, `entry`, `unwad` and `wad` for Ratchet & Clank's disc.
- **Fixed: playing from the original disc with Neutrino wrote to address 0**, which a real console may
  not survive. Use `-cfg=irxme-<game>-disc` there.
- New function `on_loaded()`.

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
