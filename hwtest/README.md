# Hardware test kit

For testing on a real console. Nothing in here is part of the SDK, of `irxme build` or of a release.

```bash
./irxme kit p3fes --neutrino FOLDER [--mods FOLDER]
```

writes `release/ps2-irx-me-<version>-p3fes-hardware-test.zip` with Neutrino, the drivers, the self-test
and programs that start everything from uLaunchELF. `--neutrino` is an unpacked Neutrino release with its
`LICENSE` file added. `--mods` is copied to `mods/p3fes` on the drive.

| | |
|---|---|
| [`INSTRUCTIONS-p3fes.md`](INSTRUCTIONS-p3fes.md) | For the person at the console. `README.txt` in the kit |
| `p3fes/` | The self-test for Persona 3 FES. Another game needs a folder of its own |
| `start/` | The program that starts Neutrino with options from a text file |

`tools/kit.cpp` packs it.
