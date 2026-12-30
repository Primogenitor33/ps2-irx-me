# Ratchet & Clank

The first game, US version, `SCUS-97199`, ELF CRC `CE4933D0`. Other versions have other addresses and need
a description of their own.

| | |
|---|---|
| Folder next to the game | `irxme\rac1` |
| Memory for plugins | 363 KB, `00095000`-`000EFD00`, below the game's own memory |
| IOP memory for plugins | About 150 KB from disc on a console, part of it only after the game's drivers. More from the hard disk. The game needs the rest |
| Addresses | [`rac1.hpp`](rac1.hpp) |
| Plugins | [`hostfs`](plugins/hostfs) replaces files |

## Replacing files

The disc has no file names, only a table of contents with positions and sizes. A replacement is called
after the position it replaces and goes to `disc\` next to the game:

| File | Replaces |
|---|---|
| `disc\1caffe.bin` | The captions in the opening ("Kyzil Plateau, Planet Veldin") |
| `disc\9ce5.bin` | The first movie |
| `disc\38f6.bin` | The title screen's data |

```bash
irxme disc entries game.iso              # everything, with position and size
irxme disc entry game.iso 1caffe out.bin # get one
irxme disc unwad out.bin out.raw         # most of them are compressed ("WAD")
irxme disc wad out.raw 1caffe.bin        # and back
```

A replacement may be larger than the original, but the game still has to have room for it in memory.
Pictures begin with `2FIP`: a 32-byte header, 256 colours, then one byte per pixel.
[Wrench](https://github.com/chaoticgd/wrench) knows many more of the formats inside.

**Not possible yet:** speech and music. The sound driver reads those from the disc by itself.

## For plugin authors

- Only `00100080`-`0015EF00` stays in place. The game replaces everything after that on each level change, code
  included, and functions move. Find them again with [`on_code_change()` and `find()`](../../docs/API.md#games-that-replace-their-own-code).
- Prefer a [plugin in main RAM](../../docs/PLUGIN_GUIDE.md#plugins-in-main-ram): the IOP has little room here.
- Modules come from memory, so `game.load_module_hook` is 0.

## Tested

PCSX2 2.6.3: start, menus, saving and loading, playing in the first level, going back to the title,
all 18 planets loaded, twelve plugins at once. Movie,
caption, title and level replacement. Through Neutrino in PCSX2: up to the title screen. On an SCPH-50001 through
Neutrino, from the disc with the mods on USB: the self-test, file replacement and a plugin in main RAM. Not
tested: playing the game through, long sessions.
