# Console package

What a player copies to the drive of a real PS2. Nothing in here is needed for PCSX2.

```bash
./irxme console --neutrino FOLDER [--mods FOLDER] [--test]
```

writes `release/ps2-irx-me-<version>-console.zip`: a launcher, Neutrino with our drivers, and
the HostFS plugin for games no mod manager supports. `--neutrino` is an unpacked Neutrino release with its `LICENSE` file added.
`--mods` has a folder for each game (`p3fes`, `rac1`) with mods to include. `--test` adds the files for `screen = test`,
which checks every part of the SDK and the drive and shows the results on the TV.

| | |
|---|---|
| [`README.txt`](README.txt) | For the player |
| `start/` | `irxme.elf`: the launcher. `start/look.hpp` draws its screens, with the pictures in [`start/look`](start/look). `start/files` hands Neutrino what was chosen as a file |
| `screen/` | The module that shows on the TV how loading the mods went, and the checks |

`tools/console.cpp` packs it.
