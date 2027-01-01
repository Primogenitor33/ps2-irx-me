# Add a game

A game needs one description, `games/<id>/game.hpp`. The loader, core, SDK and the plugins in
`plugins/` are built from it. Replacing the game's own data files takes a plugin on top.

Persona 3 FES and Ratchet & Clank have been done so far, and they needed quite different things. Expect
to find more that this page doesn't cover.

## What to look for

You need the game's executable (the `SLUS_`, `SLES_`, ... file on the disc), a disassembler such
as Ghidra with an R5900 extension, and PCSX2 with its debugger.

| Entry | What it is | How to find it |
|---|---|---|
| `crc` | The executable's CRC | PCSX2 shows it in the log at boot |
| `entry` | A function that runs once, before any module is loaded. Normally `main()` | The start-up code at the ELF entry point ends with a `jal` to it |
| `entry_code` | Its first two instructions, as words | Must not be branches or jumps |
| `load_module` | `sceSifLoadModule(path, arglen, args)` | Follow the references to a string like `cdrom0:\...\SIO2MAN.IRX;1` |
| `load_file` | Only if `load_module` is 0, because the game loads its modules from memory: the addresses of `sceSifLoadFileInit`, `sceSifCallRpc` and the client data between them | Start at `sceSifLoadModuleBuffer` |
| `load_module_hook` | The function all module loads pass through, path as first argument. Use the same as `load_module` if there is no better one | `load_module` usually only calls this one |
| `trigger` | The first call of this starts the core. Normally the same as `load_module_hook` | It must run **after** the game resets the IOP, or the core is wiped again |
| `code_loader`, `code_start`, `code_end` | Only if the game replaces part of its own code, for each level for example: the function that puts it in place, and where it goes | Compare the memory at two moments |
| `iop_needed` | IOP memory the game itself needs once plugins are loaded | Let a plugin log `QueryTotalFreeMemSize()` from an `on_loaded` callback on, and take the largest difference plus a little. Some drivers take whatever is free for a moment, which looks like need: then take memory away step by step until the game breaks |
| `late_load`, `iop_needed_late` | Optional: a function that runs once, soon after the drivers are in place, and how much IOP memory has to stay free then, counted like `iop_needed` | See [IOP memory](HARDWARE.md#iop-memory) |
| `neutrino.accent` | Optional: the game's colour in the launcher, as `0xRRGGBB`. A light one, the text on it is black | |
| `neutrino.savings` | Optional, for a game that leaves mods little IOP memory on a console | See [IOP memory](HARDWARE.md#iop-memory) |
| `late_trigger` | Optional second loader, for when the first doesn't work | Something later in the boot |
| `memory_start`, `memory_end` | Memory that will be ours: at least 133 KB, 1 MB is comfortable | See below |
| `patches` | Words that must change so the game keeps out of it | See below |

For a [real console](HARDWARE.md), fill in `neutrino`:

| Entry | What it is |
|---|---|
| `elf` | Name of the executable, `SLUS_123.45` |
| `hook`, `hook_code` | Address and word of the start-up code's `jal main`. The start-up code must flush the data cache (`FlushCache(0)`) before it |
| `trigger_code` | The first two instructions of `trigger` |

## Making room in memory

**Try this first:** `00095000`-`00100000` lies below the program and is left over from the console's start-up. Most
games don't touch it. It leaves 359 KB for plugins and needs no patch. Look for code that uses addresses in
there, and let a plugin fill it with a pattern and watch it while you play. If you need more room, read on.

Most games give everything after the program to their heap. The start-up code passes the
address to the kernel (`SetupHeap`), and the game's own allocator may keep a copy. Raise that
start by 1 MB, and what lies between the old and the new start is yours:

```cpp
.memory_start = 0x009ACD00,        // 16-byte aligned, at or after the old heap start
.memory_end   = 0x00AACC80,        // the new heap start
.patches = {                       // up to 8: address, old word, new word, note
	{ 0x0077F494, 0x009ACC80, 0x00AACC80, "heap start" },
},
```

If the game also stores the heap's *size*, lower it by the same amount in another
patch. A `lui`/`addiu` pair that builds the address needs two patches. The game now
has less memory, so test the places where it needs the most.

## Steps

1. Create `games/<id>/game.hpp`. Use `games/p3fes/game.hpp` as the model and keep its last lines:
   the `static_assert` refuses a description that can't work. `<id>` is a short name in lower case,
   becomes the folder players see, and has to be a valid C++ name. Add the game to `games/games.cpp`.
2. Compare it with the executable:

   ```bash
   ./irxme check <id> SLUS_123.45
   ```

   It checks the CRC, the entry code, every old word, and that the program doesn't already
   occupy the memory. It can't tell whether `load_module` is the right function.
3. Copy the folder `games/_synthetic/test` to `games/<id>/test`. Change
   `_synthetic` to your id in `checks.hpp`, and take out the addresses that only apply to that game.
4. Run the simulator. It proves that your description builds a working loader, **not** that the
   addresses are right:

   ```bash
   ./irxme build && ./irxme test <id>
   ```
5. Copy `dist/<id>/next_to_game/irxme` next to the game, install the pnach from
   `dist/<id>/patches`, and enable `template.irx` in `plugins.txt`. The PCSX2 log should show
   `core ready for <id>` and then every module the game loads.

## Replacing files

The general `hostfs.irx` replaces IOP modules only. For everything else, find the functions
the game opens files with, then create `games/<id>/plugins/hostfs`. A plugin there takes the
place of the one with the same name in `plugins/`.

`lib/hostfs.hpp` has the parts that don't change: building the path, checking whether the file
exists, handing it to the game. What you write is which functions to hook and how the game's
names map to folders. [Persona 3 FES](../games/p3fes/plugins/hostfs/main.cpp) is an example for a
game with CRI's file system. The game must also be able to *open* a `host:` path; that one
needed CRI's own `HOST` device switched on.

## Optional parts of a game folder

| | |
|---|---|
| `README.md` | What players need to know. Goes into the download for PCSX2 as `games/<id>.md` |
| `<id>.hpp` | Known addresses, for `#include <<id>/<id>.hpp>` |
| `plugins/*` | Plugins for this game only |
| `plugins.txt` | Default list. `plugins/plugins.txt` is used without it |
| `test/scenario_*.cpp`, `test/checks.hpp` | Tests for this game |

Folders starting with `_` are left out of releases. `games/_synthetic` isn't a real game: it
makes the tests fail when shared code depends on one game's addresses.
