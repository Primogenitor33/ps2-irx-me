# Add a game

A game needs one file, `games/<id>/game.toml`. The loader, core, SDK and the plugins in
`plugins/` are built from it. Replacing the game's own data files takes a plugin on top.

Only Persona 3 FES has been done so far. Expect to find things this page doesn't cover.

## What to look for

You need the game's executable (the `SLUS_`, `SLES_`, ... file on the disc), a disassembler such
as Ghidra with an R5900 extension, and PCSX2 with its debugger.

| Entry | What it is | How to find it |
|---|---|---|
| `crc` | The executable's CRC | PCSX2 shows it in the log at boot |
| `entry` | A function that runs once, before any module is loaded. Normally `main()` | The start-up code at the ELF entry point ends with a `jal` to it |
| `entry_code` | Its first two instructions, as words | Must not be branches or jumps |
| `load_module` | `sceSifLoadModule(path, arglen, args)` | Follow the references to a string like `cdrom0:\...\SIO2MAN.IRX;1` |
| `load_module_hook` | The function all module loads pass through, path as first argument. Leave it out if there is no better one than `load_module` | `load_module` usually only calls this one |
| `trigger` | The first call of this starts the core. Normally the same as `load_module_hook` | It must run **after** the game resets the IOP, or the core is wiped again |
| `late_trigger` | Optional second loader, for when the first doesn't work | Something later in the boot |
| `start`, `end` | Memory that will be ours: at least 205 KB, 1 MB is comfortable | See below |
| `memory.patch` | Words that must change so the game keeps out of it | See below |

For a [real console](HARDWARE.md), add a `[neutrino]` section:

| Entry | What it is |
|---|---|
| `elf` | Name of the executable, `SLUS_123.45` |
| `hook`, `hook_code` | Address and word of the start-up code's `jal main`. The start-up code must flush the data cache (`FlushCache(0)`) before it |
| `trigger_code` | The first two instructions of `trigger` |

## Making room in memory

Most games give everything after the program to their heap. The start-up code passes the
address to the kernel (`SetupHeap`), and the game's own allocator may keep a copy. Raise that
start by 1 MB, and what lies between the old and the new start is yours:

```toml
[memory]
start = 0x009ACD00        # 16-byte aligned, at or after the old heap start
end   = 0x00AACC80        # the new heap start

[[memory.patch]]          # as many as necessary
address = 0x0077F494
old     = 0x009ACC80
new     = 0x00AACC80
```

If the game also stores the heap's *size*, lower it by the same amount in another
`memory.patch`. A `lui`/`addiu` pair that builds the address needs two patches. The game now
has less memory, so test the places where it needs the most.

## Steps

1. Create `games/<id>/game.toml`. Use `games/p3fes/game.toml` as the model. `<id>` is a short
   name in lower case and becomes the folder players see.
2. Compare it with the executable:

   ```bash
   python3 tools/game.py games/<id>/game.toml --elf SLUS_123.45
   ```

   It checks the CRC, the entry code, every `old` value, and that the program doesn't already
   occupy the memory. It can't tell whether `load_module` is the right function.
3. Create `games/<id>/test/fns.h` and `impl.inc`. Empty files are enough to start.
4. Run the simulator. It proves that your description builds a working loader, **not** that the
   addresses are right:

   ```bash
   make all-games && make test GAME=<id>
   ```
5. Copy `dist/<id>/next_to_game/irxme` next to the game, install the pnach from
   `dist/<id>/patches`, and enable `template.irx` in `plugins.txt`. The PCSX2 log should show
   `core ready for <id>` and then every module the game loads.

## Replacing files

The general `hostfs.irx` replaces IOP modules only. For everything else, find the functions
the game opens files with, then create `games/<id>/plugins/hostfs`. A plugin there takes the
place of the one with the same name in `plugins/`.

`lib/hostfs.h` has the parts that don't change: building the path, checking whether the file
exists, handing it to the game. What you write is which functions to hook and how the game's
names map to folders. [Persona 3 FES](../games/p3fes/plugins/hostfs/main.c) is an example for a
game with CRI's file system. The game must also be able to *open* a `host:` path; that one
needed CRI's own `HOST` device switched on.

## Optional parts of a game folder

| | |
|---|---|
| `README.md` | What players need to know. Goes into the download as `GAME.md` |
| `include/*.h` | Known addresses. On the include path of every plugin |
| `plugins/*` | Plugins for this game only |
| `plugins.txt` | Default list. `plugins/plugins.txt` is used without it |
| `test/scenario_*.c`, `test/checks.py` | Tests for this game |

Folders starting with `_` are left out of releases. `games/_synthetic` isn't a real game: it
makes the tests fail when shared code depends on one game's addresses.
