# Changelog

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
