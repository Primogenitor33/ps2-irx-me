# Write a plugin

Plugins are C++23. First [set up the toolchain](TOOLCHAIN.md) and compile the build tool:

```bash
g++ -std=c++23 -O2 -Iinclude -Igames -o irxme tools/*.cpp games/games.cpp
```

## 1. Start from the template

```bash
cp -r plugins/template plugins/mymod
```

The folder's name becomes the plugin's name. Every `.cpp` in it is compiled; there is nothing
to configure and no list of imported functions to keep. A plugin can live anywhere, also outside
this repository. One for a single game can go to `games/<id>/plugins/`.

## 2. Write it

This example is for Persona 3 FES.

<!-- test:main.cpp -->
```cpp
#include <irxme.hpp>
#include <p3fes/p3fes.hpp>
using namespace irxme;

// Runs each time the game opens a file, before the game's own function.
static void before_open(Context &ctx)
{
	char name[128];

	if (read_string(name, ctx.r[A0], sizeof(name)) > 0)
		printf("[mymod] %s\n", name);
}

IRXME_PLUGIN("mymod", 1, 0)          // name and version, then what runs when it loads
{
	if (hook(p3f::cvFsOpen, before_open) < 0)
		return MODULE_NO_RESIDENT_END;
	return MODULE_RESIDENT_END;
}
```

## 3. Build and run

```bash
./irxme plugin plugins/mymod --game p3fes
```

Copy `plugins/mymod/build/p3fes/mymod.irx` to `irxme/p3fes/` next to the game and add a line to
`plugins.txt`:

```
mymod.irx
```

Words after the file name become `argv[1]`, `argv[2]` and so on. `printf` output appears in the
PCSX2 log if **Tools > Debug console options** (or the log settings of your version) include the
IOP console.

## The one thing to understand

Your plugin runs on the **IOP**, a separate processor with its own 2 MB of RAM. The game
runs on the **EE**. Game addresses are plain numbers to you:

```cpp
u32 *p = (u32 *)0x0077F494;            // WRONG: that is IOP memory
u32 v  = get<u32>(0x0077F494);         // right
put(0x0077F494, v + 1);
```

It works the other way round too. To hand the game a string, put it in EE memory first:

```cpp
u32 s = alloc(16);                     // for good
write(s, "hello", 6);
u32 t = temporary_string(ctx, "hello");// until the hooked function returns
```

## Hooks

```cpp
static void before(Context &ctx)
{
	ctx.r[A1] = 5;                     // change an argument
	ctx.cookie = ctx.r[A0];            // keep something for after()
	// ctx.skip_and_return(0);            don't call the function, return 0
}
static void after(Context &ctx)
{
	if (ctx.r[V0] == 0)                // the result
		ctx.r[V0] = 1;
}
hook(ADDRESS, before, after);
```

- Arguments 1 to 4 are `A0`..`A3`, 5 to 8 are `T0`..`T3`. The game counts float arguments
  separately: the first float is `ctx.f[12]`, the second `ctx.f[13]`. Convert with `real` and
  `bits`.
- The game thread waits while your callback runs. Calls into `irxme` you make inside it run on
  that thread, so calling game functions there is safe.
- `hook_instruction()` hooks a single instruction and exposes all registers.
- Several plugins can hook the same function. The last one installed runs first.

## One plugin, several games

Addresses differ between games, so a plugin is built for one game and the core refuses it in
any other. `irxme::game` describes the game: `game.load_module_hook`, `game.heap()` and so on, and
`--game` picks it.

A plugin that uses no address at all can say so before the include. One build then runs
everywhere, and `irxme::game` is not available to it:

```cpp
#define IRXME_ANY_GAME
#include <irxme.hpp>
```

## Pick the right tool

| You want to | Use |
|---|---|
| Change a value or instruction once | `put`, `patch_code` |
| React to something that happens now and then | `hook` |
| Keep a value pinned, check something every frame | `on_frame` |
| Hook something that runs many times per frame | `hook_native` with EE code |
| Jump out of a function and go on elsewhere | [`hook_jump`](#ee-code) with assembly |
| Change how the game plays, or save IOP memory | [A plugin in main RAM](#plugins-in-main-ram) |
| Port a pnach with code caves | [EE code with `IRXME_PATCH`](PORTING_PNACH.md) |

A callback costs a round trip between the processors, probably some tenths of a
millisecond. That is nothing for a file open, and far too much for something called a
thousand times per frame.

## Plugins in main RAM

A console has little IOP memory left once a game runs: about 150 KB in Ratchet & Clank from disc. Main RAM has much
more room, so if your plugin mainly changes what the game does, let it live there. It takes **no IOP memory at all**,
and its hooks cost little.

```bash
cp -r plugins/ram_template plugins/mymod
```

Its code is in `ee/` and there is no `.cpp` outside that folder. That is what makes it a main RAM plugin.

<!-- test:ram ee/mymod.cpp -->
```cpp
#include <irxme_ram.hpp>
#include <p3fes/p3fes.hpp>
using namespace irxme;

static int opened, frames, limit;

IRXME_ORIGINAL(void *, original_open, const char *, void *, int);
static void *my_open(const char *name, void *dir, int mode)
{
	if (opened++ < limit) print("[mymod] %s\n", name);
	return original_open(name, dir, mode);
}

IRXME_RAM_PLUGIN("mymod")            // runs once, before the game continues
{
	limit = argument(0, 20);         // "mymod.ram 50" in plugins.txt; 20 without a number
	hook(p3f::cvFsOpen, my_open, original_open_slot);
}

IRXME_EVERY_FRAME                    // optional
{
	if (++frames == 600) print("[mymod] %d files so far\n", opened);
}
```

`./irxme plugin` builds `mymod.ram`. It goes to the same folder as the others, with a line in `plugins.txt`. Both kinds
can be mixed. List `.ram` plugins **after** older mods that write their code to a fixed address: the core picks a free
place for a `.ram`, and it can only see what is loaded already.

It runs on the EE, so game memory is yours to use directly: `IRXME_VARIABLE(int, 0x0077F494) = 5;`. The rules of the
next section apply too. It can [load and save files](API.md#plugins-in-main-ram). What it can't do: start IOP threads, or use the IOP side of the SDK. Those need
an `.irx`. All functions are in the [API reference](API.md#plugins-in-main-ram).

## Find another plugin

Plugins have no fixed address, so one that wants to be found gives a part of its memory a name:

```cpp
publish("mymod.state", ee::state);            // .irx, after install()
publish("mymod.state", &state);               // .ram, in IRXME_RAM_PLUGIN
```

Others ask for it once all plugins are loaded. Then the order in `plugins.txt` doesn't matter, and 0 means it isn't there:

```cpp
static void everyone_is_here()                // .irx, with on_loaded(everyone_is_here)
{
	put(ee::other_state, published("mymod.state"));     // for the EE code
}

IRXME_EVERY_FRAME                             // .ram, here or in a hook
{
	State *s = published<State>("mymod.state");
	if (s) s->wanted = 1;
}
```

Put your mod's name in front, and a version number first in the structure if it may change. Both plugins have to agree on what is there.
A program outside the PS2 can't ask, so what it reads still needs a fixed address, or a mark to search for.

## EE code

Code that runs on the EE, inside the game, at full speed. Put it in a folder called `ee` in your
plugin:

<!-- test:ee/payload.cpp -->
```cpp
// ee/payload.cpp
#include <irxme_ee.hpp>

IRXME_FUNCTION(int, game_printf, 0x00541760, const char *, ...);   // a game function
IRXME_ORIGINAL(void *, original_open, const char *, void *, int);  // the hooked original
IRXME_SHARED(u32, opened);                                         // visible to main.cpp

IRXME_EXPORT void *my_open(const char *name, void *dir, int mode)  // this too
{
	opened = opened + 1;
	return original_open(name, dir, mode);
}
```

The build creates `ee.hpp` with the code and everything shared. `install()` puts the code wherever there is room, so
the addresses are known after it:

```cpp
// main.cpp
#include <ee.hpp>
if (install(ee::payload) < 0) ...
hook_native(p3f::cvFsOpen, ee::my_open, ee::original_open_slot);
u32 n = get<u32>(ee::opened);
```

Older plugins choose a fixed place with `IRXME_EE_SLOT(n)` or `IRXME_EE_ADDRESS(0x...)`, and two with the same one can't be used together.
To change that, take the line out and build again. List plugins that still have one before all others.

Two rules:

- **Reach game functions only through `IRXME_FUNCTION` and `IRXME_ORIGINAL`**, never through a plain
  function pointer. They align the stack the way the game expects.
- **Build with `./irxme`.** Games use the EABI calling convention; the compiler's default would pass
  mixed int and float arguments in the wrong registers. The PS2 also needs `$sp` to be a multiple
  of 16 at all times, or a thread switch damages `$gp` and the game can freeze. The compiler
  doesn't guarantee that, so the build corrects its output. `alloca` and variable-length arrays
  can't be corrected and stop the build. In assembly you have to take care of it yourself.

A hooked function may change any register. The core keeps those that the original might have left alone, because code
patched in by another mod can count on them: all but the results, `$1`, `$4` to `$15`, `$24`, `$25` (the lower 64 bits) and
`$f1` to `$f19`. That takes about 130 instructions per call. Up to eight arguments on the stack are carried over.

Not kept are `HI` and `LO`, the result of the last float comparison, the float accumulator, and the upper 64 bits of the registers.
If the code around the hooked function counts on one of them, save it yourself.

Use `hook_jump` instead, here and in main RAM plugins, if your code

- jumps somewhere else instead of returning: it can't get its registers back,
- or reads its return address (`$ra`, `__builtin_return_address`) or its caller's stack: with `hook_native` it sees the core's.

It is a plain jump: nothing is kept, and return address and stack are the caller's. `hook_native` was like that in version 1.0.0.
Plugins with `hook_jump` work there too.

If the plugin only installs EE code, return `MODULE_NO_RESIDENT_END`. The module is then unloaded
and its IOP memory freed; the EE code stays.

## What C++ can do here

The language is all there: templates, lambdas without captures as callbacks, `constexpr`,
`if constexpr`, structured bindings, `#embed`. The standard library is not, neither are exceptions,
RTTI and `new`. PS2SDK's C headers work, inside `extern "C" { }`. The common ones are `sysclib.h`
(strings, memory), `ioman.h` (files) and `thbase.h` (threads). `host:` can also be written: `open("host:mymod/settings.bin", O_WRONLY | O_CREAT | O_TRUNC)`. On a console the mods folder needs an
[`overlay.vfs`](HARDWARE.md#writing-files) for that, otherwise `open` returns an error. In PCSX2 the folder has to exist, so call `mkdir`
first. Check what `close` returns: only then the file is saved. For files on `host:`, use `ioman`, not
`iomanX`.

Global variables that need a constructor at start-up stop the build, because nothing would run it.
Make them `constexpr` or `constinit`.

## Rules

1. Return `MODULE_RESIDENT_END` once a callback hook is installed. It points into your
   module.
2. Install hooks and patches while the plugin loads. The game is frozen until all plugins are
   loaded.
3. Callbacks have a 4 KB stack. Make large buffers `static`.
4. Outside a callback, `call()` runs on a high-priority thread that can interrupt the
   game anywhere. Prefer calling from a hook.
5. Don't hook functions that run inside interrupt handlers.
6. Don't block for long. After 10 s without a call into `irxme`, the EE gives up and all mods
   are switched off.
7. The first two instructions of a hooked function are moved. Branches there are refused
   with `ERR_RELOC`. Nothing checks whether other code jumps to the second one.

## Finding addresses

`games/<id>/<id>.hpp` lists what is known. For more, load the ELF from your disc into Ghidra with an
R5900 extension, or use PCSX2's debugger. Additions are welcome.
