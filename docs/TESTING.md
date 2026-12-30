# Testing and releases

## Co-simulator

```bash
./irxme test                  # every game
./irxme test p3fes -v         # one, with details
./irxme test p3fes --reference /path/to/94A82AAA.HostFS.pnach
```

`tools/sim.cpp` interprets both processors and runs the real pnach words and IRX files against
a small fake game whose functions sit at the real addresses. It needs neither BIOS nor game.
The general tests run for every game, including `games/_synthetic`, which is invented and shares
no address with a real one. A game can add its own in `games/<id>/test`.
With `--reference`, the original HostFS pnach for Persona 3 FES runs in it as well and must cause the same function
calls. The simulator is strict where bugs hide: caches go stale, calls destroy registers, and
EE writes to IOP memory get dropped.

## Stand-in game on PCSX2

Real emulator and BIOS, no game needed:

```bash
./irxme stand-in p3fes
```

This creates `build/p3fes/pcsx2/{basic,sdk,hostfs}/game.elf`, small programs with the game's CRC, so the shipped pnach applies to them. Put the `irxme` folder from `dist` next to one, for
`sdk` with `build/p3fes/test/testplug/testplug.irx` and the line `testplug.irx one two` in `plugins.txt`, and
boot it with `pcsx2-qt -elf .../game.elf`. The log ends with `late: 86 checks, 0 bad` and
`GAME done`.

Two things to know when automating PCSX2:

- In its ini files the patch is called `Patches\IrxLoader`, not `IrxLoader`.
- Its PINE interface can read game memory from outside without changing the timing, which
  helped to find most of the harder bugs.

## With the real game

At least: boot through the opening movie with `hostfs.irx`, `template.irx` and `ee_payload.irx`
all enabled. This combination exposed bugs that no single plugin did.

## Release

1. Update `VERSION` and `CHANGELOG.md`.
2. `./irxme release` builds, tests and writes the download for PCSX2, `release/*-pcsx2.zip`. `./irxme console --neutrino FOLDER` adds the
   one for real consoles, [`release/*-console.zip`](../console).
3. Try the zips with the real games.
4. Create the tag `v<version>` on GitHub or with git. The workflow in `.github/workflows/build.yml` builds everything again, tests it and
   publishes the files, with this version's part of the changelog as the text. If you create the release on GitHub yourself, it adds the
   files to it.

The workflow downloads the Neutrino release named in it. After changing the version there, check that `tools/patches.cpp` and
`tools/savings.cpp` still find what they change.

Never commit or attach game files, BIOS files, or archives edited from the disc.
