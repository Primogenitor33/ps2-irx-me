# API reference

Everything is in namespace `irxme`, in `irxme.hpp`. EE side: `irxme_ee.hpp`. Addresses that differ per
game: `games/<id>`.

Functions that return `int` give 0 or a positive value on success and an `ERR_` code on failure.
EE addresses are `u32`.

## Memory

| Function | |
|---|---|
| `T get<T>(u32 ee)`, `int put(u32 ee, T value)` | One value of any plain type. `get` returns zero on error |
| `int read(void *dst, u32 ee_src, u32 len)` | EE to your buffer |
| `int write(u32 ee_dst, const void *src, u32 len)` | Your buffer to the EE |
| `int fill(u32 ee_dst, int byte, u32 len)` | Fill EE memory |
| `int read_string(char *dst, u32 ee_src, u32 max)` | Copy a string, at most `max-1` characters. Always terminated. Returns the length |
| `int patch_code(u32 ee_dst, const void *src, u32 len)` | `write` that also flushes the instruction cache. Use it for code |

Any alignment and length is fine. Valid ranges are main RAM from `00080000`, its
uncached mirrors, the scratchpad and the hardware registers.

## The game

`irxme::game` is the description in `games/<id>/game.hpp`. Not available with `IRXME_ANY_GAME`.

| Member | |
|---|---|
| `id`, `name`, `serial`, `crc` | Which game this build is for |
| `load_module` | `sceSifLoadModule(path, arglen, args)` |
| `load_module_hook` | Hook this one to see every module load. The path is `A0`. 0 if the game loads modules without a path |
| `any_module_load()` | Runs for every module in every game, with or without a path |
| `code_start`, `code_end` | The part of the program the game replaces, or 0 |
| `heap()`, `heap_end()` | Memory for plugins |

## EE heap

| Function | |
|---|---|
| `u32 alloc(u32 size)` | 16-byte aligned memory, 0 when full. Not cleared |
| `int reserve(u32 addr, u32 size)` | Claim a fixed range. `ERR_FULL` if any of it is taken |
| `int free(u32 addr)` | Release a block from either |

`game.heap_end() - game.heap()` bytes in total (955 KB in Persona 3 FES, 359 KB in Ratchet & Clank). The core takes
some of it when plugins need more hooks, see [Limits](#limits).

## Calling game functions

```cpp
u32 v = call(0x00123456, 1, 2.5f, 3);     // up to 8 integers and 8 floats
```

returns the function's result, or 0 if the call could not be made. For error codes, float results
or more than eight integers:

```cpp
Call c{};
c.func = 0x00123456;
c.a[0] = 1;                               // integers 1 to 8: a[0]..a[7]; later ones: stack[]
c.f[0] = bits(1.5f);                      // first float
if (call(c) == 0)
	result = real(c.f0);                  // c.v0 for an integer result
```

## Hooks

| Function | |
|---|---|
| `int hook(u32 func, Callback *before, Callback *after, void *user)` | Callback before and/or after a function. Returns an id |
| `int hook_instruction(u32 addr, Callback *cb, void *user)` | Callback at any instruction |
| `int hook_native(u32 func, u32 ee_replacement, u32 ee_slot)` | Redirect a function to EE code. The slot (or 0) receives the address of the original. Your code may change any register, see [EE code](PLUGIN_GUIDE.md#ee-code) |
| `int hook_jump(u32 at, u32 ee_code, u32 ee_slot)` | For EE code that goes on elsewhere instead of returning, or reads its return address or the caller's stack: a plain jump, no registers are kept |
| `int unhook(int id)` | Remove a hook. `ERR_BUSY` if another was placed on top: a callback hook is then muted, a native one stays |
| `u32 temporary_string(Context &ctx, const char *s)` | Copy a string to EE memory until the hooked function returns. 512 bytes per call of the function, 0 when full |

A callback is `void(Context &ctx)`. `Context` holds:

| Member | |
|---|---|
| `r[32]` | General registers, low 32 bits. Index with `V0`, `A0`..`A3`, `T0`..`T3`, `RA`. Changes are written back, except to `SP` |
| `f[32]` | Float registers as raw bits |
| `user` | The pointer you passed |
| `cookie` | A `u32` of yours, carried from before to after |
| `skip_and_return(value)` | In "before": don't run the original, return `value` |
| `frame` | EE address of the full register frame |

Registers you don't change keep all their 128 bits.

## Per frame

`int on_frame(void (*cb)(void *user), void *user)` calls `cb` once per vertical blank
with the game frozen.

## Games that replace their own code

Some games load other code over part of the program, for each level for example. Hooks and patches there are
gone then, and functions may have moved. This is for games whose description has a `code_loader`.

| Function | |
|---|---|
| `int on_code_change(void (*cb)(u32 result))` | Calls `cb` now, and again each time new code is in place and hasn't run yet. Hooks in the replaced part have been removed by then. `result` is what the game's code loader returned, 0 the first time |
| `u32 find(u32 from, u32 to, const Pattern (&pattern)[N])` | Looks for instructions, returns their address or 0. `Pattern` is `{ word, mask }`; without a mask the whole word has to match. At most 32 words. It sees the game's own code also where other plugins have hooks. Works in every game |

```cpp
static void find_it(u32)
{
	static const Pattern start[] = { { 0x27BDFFD0 }, { 0x3C020000, 0xFFFF0000 }, { 0xAFB00010 } };
	if (u32 at = find(game.code_start, game.code_end, start)) hook(at, before);
}
IRXME_PLUGIN("mymod", 1, 0) { on_code_change(find_it); return MODULE_RESIDENT_END; }
```

## After loading

`void on_message(void (*cb)(const char *text))` passes on what the core says about loading plugins. Only a module that
Neutrino loads is there early enough; the hardware test uses it.

`int on_loaded(void (*cb)())` calls `cb` once when every plugin has been loaded and before the game
continues.

## Installing EE code

`int install(Payload &p)` finds a place in the memory for plugins, uploads the code, then applies the in-place
edits. Always called as `install(ee::payload)`, with `ee.hpp` from the build. `ERR_FULL` if there is no room.

The addresses `ee::name` are known after that. They can be used like a `u32`, but not in a `constexpr`, or before `install()`. For `printf`
write `u32(ee::name)`.

## Plugins that work together

| Function | |
|---|---|
| `int publish(const char *name, u32 ee_addr)` | Gives an address a name, up to 23 characters. `ERR_BUSY` if another plugin has that name, `ERR_FULL` after 64 names |
| `u32 published(const char *name)` | The address, or 0 if no plugin has published that name |

Look in `on_loaded()` or later: every plugin is there by then, whatever the order in `plugins.txt`. See
[Find another plugin](PLUGIN_GUIDE.md#find-another-plugin). Needs version 1.2.0 of the core.

## Diagnostics

`u32 dropped_events()` counts events lost because all four callback channels were busy.

## Limits

| | |
|---|---|
| Hooks | No limit but memory. The first 32 are free, each further 32 take 20 KB of the memory for plugins |
| Per-frame callbacks, memory blocks | No limit but memory |
| Callbacks running at the same time | 4 |
| Hooked calls in progress | 8, and 4 more with each further 32 hooks. Beyond that the original runs without callbacks |
| Callback stack | 4 KB |

## Out of memory

- **Memory for plugins (EE):** `alloc` returns 0, `reserve`, `install` and the hook functions return `ERR_FULL`. What
  is already in use keeps working. Check the results and unload your plugin with `MODULE_NO_RESIDENT_END` if it can't work.
- **IOP memory:** the core refuses a plugin that would take what the game's own drivers need, says so in the log, and
  goes on with the next one. It only knows the size of the module. Memory and threads you create later count too, so keep
  them small.
- `int spare_iop_memory()` tells how much nobody needs, neither the game nor plugins that still wait. In
  [`on_loaded()`](#after-loading) a plugin can take a part of it for something it could do without, such as a larger buffer.
- In a game with [`late_load`](HARDWARE.md#iop-memory), a plugin that doesn't fit is loaded after the game's drivers.
- The log says how much is left after all plugins are loaded, and when hooked calls had to run without callbacks.

## Errors

| Code | Meaning |
|---|---|
| `ERR_FAULT` | Not a valid EE address |
| `ERR_RELOC` | The instructions at the hook address can't be moved |
| `ERR_LINK` | The EE side has given up. No further call will work |
| `ERR_ARG` | Bad argument |
| `ERR_FULL` | Out of hooks, blocks or memory, or the range is taken |
| `ERR_BUSY` | Another hook sits on top, or the name is taken |

## Plugins in main RAM

For [`.ram` plugins](PLUGIN_GUIDE.md#plugins-in-main-ram), from `irxme_ram.hpp`. The macros under [EE side](#ee-side) work
there as well, except `IRXME_EE_SLOT`, `IRXME_EE_ADDRESS`, `IRXME_EXPORT` and `IRXME_SHARED`, which they don't need.

| | |
|---|---|
| `IRXME_RAM_PLUGIN("name") { }` | Runs once, before the game continues |
| `IRXME_EVERY_FRAME { }` | Optional. Once per vertical blank, between two moments of the game. Keep it short |
| `IRXME_CODE_CHANGE { }` | Optional. At the start and after the game [replaced its code](#games-that-replace-their-own-code). `result` is what the game's code loader returned, 0 at the start |
| `hook(addr, function, original_slot)` | Replace a game function. Only in `IRXME_RAM_PLUGIN` and `IRXME_CODE_CHANGE`; placed when that function ends. At most 64 per run, or `IRXME_MAX_REQUESTS` if you define it before the include. The slot may be left out |
| `hook_jump(addr, code, original_slot)` | For code that goes on elsewhere instead of returning, or reads its return address or the caller's stack: a plain jump, no registers are kept |
| `print(format, ...)` | To the log. `%d %u %x %c %s`, with a width such as `%08x`. No floats |
| `find(from, to, pattern)` | As above |
| `write_code(addr, words)` | Change the game's instructions |
| `publish("name", &thing)` | Lets other plugins find it. The results are [as above](#plugins-that-work-together) |
| `published<Type>("name")` | A pointer to it, or `nullptr`. Look in `IRXME_EVERY_FRAME` or in a hook, not in `IRXME_RAM_PLUGIN`, where later plugins are still missing |
| `File f; f.save("mymod/a.bin", &data, bytes)` | Write a file next to the game, or into the [`overlay.vfs`](HARDWARE.md#writing-files) of a console. Folders are made as needed. The game goes on meanwhile |
| `f.load("mymod/a.bin", &data, room)` | The same for reading |
| `f.busy()`, `f.result` | Until `busy()` is false, `f` and the data must stay where they are. Then `result` is the number of bytes, or negative. Nothing is read or written before the game has started, so ask in a later frame |
| `argument(n)`, `argument(n, otherwise)` | Word `n` after the file name in `plugins.txt`, as text or as a number |

A hook that can't be placed is reported in the log. Hooks can't be removed again.

## EE side

| Macro | |
|---|---|
| `IRXME_FUNCTION(ret, name, addr, args...)` | Declare a game function |
| `IRXME_ORIGINAL(ret, name, args...)` | Declare the hooked original; pass `ee::name_slot` to `hook_native` |
| `IRXME_VARIABLE(type, addr)` | A game variable |
| `IRXME_EXPORT` | In front of a function: `main.cpp` can use it as `ee::name` |
| `IRXME_SHARED(type, name);` | The same for a variable |
| `IRXME_REPLACE(addr, type, value);` | Replace one word of the game. `addr` is eight hex digits without `0x` |
| `IRXME_EE_SLOT(n)`, `IRXME_EE_ADDRESS(addr)` | A fixed place for the code. Only needed with `IRXME_FIRST_VARIABLES` |
| `IRXME_CODE`, `IRXME_PATCH`, `IRXME_FIRST_VARIABLES`, `HI`, `LO` | Assembly, see [Port a pnach](PORTING_PNACH.md) |
