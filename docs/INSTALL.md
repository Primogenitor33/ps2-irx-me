# Install on PCSX2

For a real PS2, use the console package instead, see [Real console](HARDWARE.md).

You need PCSX2 2.x (tested with 2.6.3) and a supported game in the exact version the
download is for. An unmodified PCSX2 is all it takes.

1. Copy the `irxme` folder from `next_to_game` into **the folder that contains your
   game's .iso or .chd**. It has one subfolder per game, so several games can share it.
2. Copy the `....IrxLoader.pnach` files from `patches` into PCSX2's `patches` folder.
3. In PCSX2, right-click the game > **Properties > Patches** and enable **IrxLoader**.
4. Turn on **Settings > Emulation > Enable Host Filesystem** (it can also be set for
   this game only).
5. Read the page of your game in the folder `games`. It says which patches must be off.
6. Start the game normally. Don't resume a save state made without the loader.

```
D:\Games\PS2\
    Persona 3 FES.chd
    irxme\
        p3fes\
            irxme.irx
            hostfs.irx
            plugins.txt
    DATA\...        replacement files (optional, see games\p3fes.md)
```

The PCSX2 log should now contain:

```
[irxme] core ready for p3fes, mailbox at 52650
[irxme] hostfs.irx: loaded
[irxme] left for more mods: 957 KB of main RAM, 755 KB of IOP memory
```

## plugins.txt

One plugin per line, loaded in order, with optional arguments. `#` starts a comment.

```
hostfs.irx -v
mymod.irx
```

Plugins are `.irx` or `.ram` files. A plugin that uses another one, such as a settings reader, goes below it.

`hostfs.irx` accepts:

| | |
|---|---|
| `-v` | Log replaced files |
| `-vv` | Log every lookup |
| `root=mods/p3` | Look in that folder instead of directly next to the game. Use it when two games in one folder have the same file names |

## Where `host:` points

PCSX2 maps `host:` to the folder of **the file you boot**. Nothing here stores a path.

- Booting an extracted ELF makes it the ELF's folder, so `irxme` goes there. You can
  use this to keep several mod setups: put the ELF and `irxme` in a folder of
  their own and set the disc image as that entry's **Disc Path**. (This variant is
  untested.)
- A physical disc has no folder, so nothing can be loaded.
- Files outside that folder are not reachable. PCSX2 blocks it.

## Troubleshooting

| Symptom | Cause |
|---|---|
| No `[irxme]` lines in the log | Patch not enabled, Host Filesystem off, or `irxme` in the wrong folder. The log line `HLE Host: Set 'host:' root path to` shows the right one |
| `[irxme] cannot open host:irxme/<game>/plugins.txt` | The file is missing |
| `[irxme] foo.irx: load failed` | Name typo in `plugins.txt`, or the module needs a library that isn't loaded |
| `it was built for ... and this is ...` | The plugin is for another game or version |
| `wrong game: loader is for ...` | Folders were mixed up. Copy `irxme.irx` from the right download |
| `foo.irx: not loaded, it needs ... KB` | Too many mods for this game's IOP memory. Take one out, or see if there is a `.ram` version |
| `foo.irx: waits for the game's drivers` | Normal. It doesn't fit at first and is loaded a little later |
| A file isn't replaced | Use `hostfs.irx -vv` and compare the path it looks for with yours |
| `[irxme] the EE gave up waiting` | A plugin blocked for 10 s. The next lines name the hook. The game continues without mods |
| Crash after enabling several mods | Two mods may patch the same code. Try them one at a time |

`IrxLoaderLate`, where a game has it, is a fallback that starts later in the boot. Never
enable both loaders.
