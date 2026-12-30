# PS2-IRX-ME

Mods for PS2 games as loadable modules instead of pnach patches, on **unmodified PCSX2**.

A 4 KB pnach loads modules (IRX files) from a folder next to your game. Those modules can
replace files, read and write game memory, call and hook the game's functions, and add new
code without squeezing it into gaps in the original executable.

| Supported game | |
|---|---|
| [Persona 3 FES](games/p3fes) (US, SLUS-21621) | Everything, including file replacement |
| [Ratchet & Clank](games/rac1) (US, SCUS-97199) | Everything, file replacement without speech and music |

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

```cpp
#include <irxme.hpp>
using namespace irxme;

static void before_load(Context &ctx)
{
	char name[128];
	if (read_string(name, ctx.r[A0], sizeof(name)) > 0)
		printf("the game loads %s\n", name);
}

IRXME_PLUGIN("taste", 1, 0)
{
	hook(game.load_module_hook, before_load);
	return MODULE_RESIDENT_END;
}
```

Everything is C++23: the loader, the SDK, the plugins, the build tool and the tests.

## Status

Tested on PCSX2 2.6.3 with [Persona 3 FES](games/p3fes#tested) and [Ratchet & Clank](games/rac1#tested); details
are in their folders. Support for a real console through Neutrino is experimental: both games ran with
mods on an SCPH-50001, Persona 3 FES from an ISO on USB and Ratchet & Clank from its disc, see [Real console](docs/HARDWARE.md). Not tested: other PCSX2 versions and consoles.

## Credits

- **TGE** for the original HostFS pnach, which `hostfs.irx` reimplements and which
  supplied the loading method and most of the known Persona 3 FES addresses.
- **[ps2dev](https://github.com/ps2dev)** for the toolchain and PS2SDK.

## License

[MIT](LICENSE).

This repository contains no game data. You need your own copy of the game. Not
affiliated with Sony or any game publisher.
