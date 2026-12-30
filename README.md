# PS2-IRX-ME

Mods for PS2 games as loadable modules instead of pnach patches, on **unmodified PCSX2**.

A 4 KB pnach loads modules (IRX files) from a folder next to your game. Those modules can
replace files, read and write game memory, call and hook the game's functions, and add new
code without squeezing it into gaps in the original executable.

| Supported game | |
|---|---|
| [Persona 3 FES](games/p3fes) (US, SLUS-21621) | Everything, including file replacement |

Each game needs a short description with its addresses. [Add a game](docs/ADDING_A_GAME.md)
explains how.

| Included | What it does |
|---|---|
| `IrxLoader` pnach | Loads the core from `host:` |
| `irxme.irx` | The SDK library and plugin loader |
| `hostfs.irx` | Replaces game files with files from folders next to your game |
| Examples | [`plugins/template`](plugins/template), [`plugins/ee_payload`](plugins/ee_payload) |

## Guides

- **Players:** [Install and troubleshoot](docs/INSTALL.md) · [Real console (experimental)](docs/HARDWARE.md)
- **Modders:** [Set up the toolchain](docs/TOOLCHAIN.md) · [Write a plugin](docs/PLUGIN_GUIDE.md) ·
  [API reference](docs/API.md) · [Port a pnach](docs/PORTING_PNACH.md) ·
  [Add a game](docs/ADDING_A_GAME.md)
- **Contributors:** [How it works](docs/ARCHITECTURE.md) · [Testing and releases](docs/TESTING.md) ·
  [Changelog](CHANGELOG.md)

## A taste

```c
static void before_load(IrxmeCtx *ctx)
{
	char name[128];
	if (irxme_read_str(name, ctx->r[IRXME_A0], sizeof(name)) > 0)
		printf("the game loads %s\n", name);
}

int _start(int argc, char *argv[])
{
	irxme_hook(IRXME_LOAD_MODULE_HOOK, before_load, NULL, NULL);
	return MODULE_RESIDENT_END;
}
```

## Status

Tested on PCSX2 2.6.3 with Persona 3 FES; details are in [its folder](games/p3fes#tested).
No second real game has been done yet, so support for more games is designed in and tested
in a simulator only. Support for a real console through Neutrino is experimental and has only run in PCSX2.
Not tested: other PCSX2 versions, a real console.

## Credits

- **TGE** for the original HostFS pnach, which `hostfs.irx` reimplements and which
  supplied the loading method and most of the known Persona 3 FES addresses.
- **[ps2dev](https://github.com/ps2dev)** for the toolchain and PS2SDK.

## Licensing

**To be decided before release.** See the checklist in
[docs/TESTING.md](docs/TESTING.md#before-the-first-public-release).

This repository contains no game data. You need your own copy of the game. Not
affiliated with Sony or any game publisher.
