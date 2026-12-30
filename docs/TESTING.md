# Testing and releases

## Co-simulator

```bash
make test-all                 # every game, and the checks of tools/game.py
make all-games && make test GAME=p3fes
make test REF=/path/to/94A82AAA.HostFS.pnach
```

`test/sim.py` interprets both processors and runs the real pnach words and IRX files against
a small fake game whose functions sit at the real addresses. It needs neither BIOS nor game.
The general tests run for every game, including `games/_synthetic`, which is invented and shares
no address with a real one. A game can add its own in `games/<id>/test`.
With `REF`, the original HostFS pnach for Persona 3 FES runs in it as well and must cause the same function
calls. The simulator is strict where bugs hide: caches go stale, calls destroy registers, and
EE writes to IOP memory get dropped.

## Stand-in game on PCSX2

Real emulator and BIOS, no game needed:

```bash
make all-games && make test && test/pcsx2/build.sh p3fes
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
2. `tools/release.sh` builds, tests and writes one `release/*.zip` per game.
3. Try the zip with the real game.
4. Tag `v<version>` and push. The workflow in `.github/workflows/build.yml` creates a draft
   release with the files.

Never commit or attach game files, BIOS files, or archives edited from the disc.

## Before the first public release

- [ ] Choose a licence for the repository, add `LICENSE`, update the README.
- [ ] `hostfs.irx` reimplements TGE's HostFS pnach. Ask, or at least tell, the author.
- [ ] Push once and check that the workflow passes.
