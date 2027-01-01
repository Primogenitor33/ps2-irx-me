# Persona 3 FES

US version, `SLUS-21621`, ELF CRC `94A82AAA`. Other versions have other addresses and
need a description of their own.

| | |
|---|---|
| Folder next to the game | `irxme\p3fes` |
| Memory for plugins | 955 KB, `009BE000`-`00AACC80` |
| Addresses | [`p3fes.hpp`](p3fes.hpp) |
| Plugins | [`hostfs`](plugins/hostfs) replaces files, [`filelog`](plugins/filelog) logs what the game opens |

## Replacing files

| Archive on the disc | Folder |
|---|---|
| `DATA.CVM` | `DATA\` |
| `BTL.CVM` | `BTL\` |
| `BGM.CVM` | `BGM\` |
| Modules on the disc (`LIB31\*.IRX`) | the same path, for example `LIB31\SIO2D.IRX` |

The game's `ENV:` device maps to `ENV\`.

This is the layout of TGE's original HostFS pnach, so mods built for it work as they are,
including the output of a mod manager. Files that exist only as source, such as `.flow`
scripts, have to be compiled first. **Turn the original HostFS pnach off**: both use the
same memory.

`irxme disc` gets files out of your disc image and edits PAK archives.

## Late loader

`IrxLoaderLate` starts at the CRI file system's start-up. IRX files the game loads before
that point are then not replaced. It is a fallback; never enable both.

## Tested

PCSX2 2.6.3: boot, opening movie, file and module replacement, exploring and fighting in Tartarus, saving and loading,
several days between April and March, and The Answer. Not tested: long sessions, other PCSX2 versions.

On an SCPH-50001 through Neutrino, from an ISO on a USB drive: the self-test passed, and mods worked.
