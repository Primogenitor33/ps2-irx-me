# Write a plugin

First [set up the toolchain](TOOLCHAIN.md) and run `make` once in the repository.

## 1. Start from the template

```bash
cp -r plugins/template plugins/mymod
```

A plugin for one game only can go to `games/<id>/plugins/` instead (with
`include ../../../../mk/plugin.mk`). Set the name in `plugins/mymod/Makefile`:

```make
NAME := mymod
include ../../mk/plugin.mk
```

| File | Contents |
|---|---|
| `main.c` | Your code. `_start` runs when the plugin loads |
| `imports.lst` | Every library function you use |
| `Makefile` | Name and options |

A plugin can live outside this repository. Point the `include` at `mk/plugin.mk`.

## 2. Write it

This example is for Persona 3 FES.

<!-- test:main.c -->
```c
#include <loadcore.h>
#include <stdio.h>
#include <irxme.h>
#include <p3fes.h>

IRX_ID("mymod", 1, 0);

/* Runs each time the game opens a file, before the game's own function. */
static void before_open(IrxmeCtx *ctx)
{
	char name[128];

	if (irxme_read_str(name, ctx->r[IRXME_A0], sizeof(name)) > 0)
		printf("[mymod] %s\n", name);
}

int _start(int argc, char *argv[])
{
	(void)argc; (void)argv;
	if (irxme_hook(P3F_cvFsOpen, before_open, NULL, NULL) < 0)
		return MODULE_NO_RESIDENT_END;
	return MODULE_RESIDENT_END;
}
```

## 3. List the imports

An IRX has no linker to find functions for it. Each one must be in `imports.lst`,
grouped by library:

<!-- test:imports.lst -->
```
irxme_IMPORTS_start
I_irxme_read_str
I_irxme_hook
irxme_IMPORTS_end

stdio_IMPORTS_start
I_printf
stdio_IMPORTS_end
```

Forgetting one gives `undefined reference to 'irxme_hook'`. The inline helpers use
`irxme_read` and `irxme_write`, so `irxme_read32()` needs `I_irxme_read`. `irxme_install()` needs
`I_irxme_reserve` and `I_irxme_patch_code`.

For other libraries, look for `I_name` in `$PS2SDK/iop/include`. Common ones are
`sysclib` (strings, memory), `ioman` (files) and `thbase` (threads). For files on
`host:`, use `ioman`, not `iomanX`: PCSX2 only provides `host:` through the former.
If you include a library that `include/irx_imports.h` doesn't, add its header there.

## 4. Build and run

```bash
make -C plugins/mymod GAME=p3fes
```

Copy `plugins/mymod/build/p3fes/mymod.irx` to `irxme/p3fes/` next to the game and add a line to `plugins.txt`:

```
mymod.irx
```

`printf` output appears in the PCSX2 log if **Tools > Debug console options** (or the
log settings of your version) include the IOP console.

Words after the file name become `argv[1]`, `argv[2]` and so on.

## The one thing to understand

Your plugin runs on the **IOP**, a separate processor with its own 2 MB of RAM. The game
runs on the **EE**. Game addresses are plain numbers to you:

```c
u32 *p = (u32 *)0x0077F494;          /* WRONG: that is IOP memory */
u32 v  = irxme_read32(0x0077F494);      /* right */
```

It works the other way round too. To hand the game a string, put it in EE memory first:

```c
u32 s = irxme_alloc(16);                /* for good */
irxme_write(s, "hello", 6);
u32 t = irxme_ctx_str(ctx, "hello");    /* until the hooked function returns */
```

## One plugin, several games

Addresses differ between games, so a plugin is built for one game and the core refuses it in
any other. The names `IRXME_LOAD_MODULE_HOOK`, `IRXME_EE_HEAP` and so on come from the game's
description, and `make GAME=<id>` picks the game.

A plugin that uses no address at all can say `ANY_GAME := 1` in its Makefile. One build then
runs everywhere, and those names are not available to it.

## Hooks

```c
static void before(IrxmeCtx *ctx)
{
	ctx->r[IRXME_A1] = 5;               /* change an argument */
	*ctx->cookie = ctx->r[IRXME_A0];    /* keep something for after() */
	/* irxme_ctx_return(ctx, 0);           don't call the function, return 0 */
}
static void after(IrxmeCtx *ctx)
{
	if (ctx->r[IRXME_V0] == 0)          /* the result */
		ctx->r[IRXME_V0] = 1;
}
irxme_hook(ADDRESS, before, after, NULL);
```

- Arguments 1 to 4 are `IRXME_A0`..`IRXME_A3`, 5 to 8 are `IRXME_T0`..`IRXME_T3`. The game counts
  float arguments separately: the first float is `ctx->f[12]`, the second `f[13]`.
  Convert with `irxme_u2f` and `irxme_f2u`.
- The game thread waits while your callback runs. `irxme_*` calls you make inside it run on
  that thread, so calling game functions there is safe.
- `irxme_hook_mid()` hooks a single instruction and exposes all registers.
- Several plugins can hook the same function. The last one installed runs first.

## Pick the right tool

| You want to | Use |
|---|---|
| Change a value or instruction once | `irxme_write32`, `irxme_patch_code` |
| React to something that happens now and then | `irxme_hook` |
| Keep a value pinned, check something every frame | `irxme_on_frame` |
| Hook something that runs many times per frame | `irxme_hook_native` with an EE payload |
| Port a pnach with code caves | [EE payload with `PATCH`](PORTING_PNACH.md) |

A callback costs a round trip between the processors, probably some tenths of a
millisecond. That is nothing for a file open, and far too much for something called a
thousand times per frame.

## EE payloads

Code that runs on the EE, inside the game, at full speed. List it in the Makefile:

```make
NAME    := mymod
EE_SRC  := payload.c
EE_SLOT := 1
include ../../mk/plugin.mk
```

`EE_SLOT` says which 64 KB block at the top of the plugin memory it will live in: 0, 1, 2 and so
on, different for every plugin used together. The `ee_payload` example uses 0. For a larger
payload, give an exact address with `EE_BASE := 0x...` instead.

```c
/* payload.c */
#include <irxme_ee.h>
IRXME_FN(int, game_printf, 0x00541760, const char *, ...);   /* a game function */
IRXME_ORIG(void *, orig_open, const char *, void *, int);    /* the hooked original */
IRXME_EXPORT volatile u32 count;

IRXME_EXPORT void *my_open(const char *name, void *dir, int mode)
{
	count++;
	return orig_open(name, dir, mode);
}
```

The build creates `ee_payload.h` with the code and an `EE_name` address for each symbol:

```c
/* main.c */
#include "ee_payload.h"
if (irxme_install(EE_BASE, ee_payload, ee_payload_size, ee_patches) < 0) ...
irxme_hook_native(P3F_cvFsOpen, EE_my_open, EE_orig_open_slot);
u32 n = irxme_read32(EE_count);
```

Three rules:

- **Reach game functions only through `IRXME_FN` and `IRXME_ORIG`**, never through a plain
  function pointer. They align the stack the way the game expects.
- **Build with `mk/plugin.mk`.** The PS2 needs `$sp` to be a multiple of 16 at all times, or a
  thread switch damages `$gp`. The compiler doesn't guarantee that, so the build corrects its
  output (`tools/align_stack.py`). `alloca` and variable-length arrays can't be corrected and stop
  the build. In assembly you have to take care of it yourself: only move `$sp` by multiples of 16.
- **Keep the compiler flags from `mk/plugin.mk`.** The game uses the EABI calling
  convention. The compiler's default would pass mixed int and float arguments in the
  wrong registers.

If the plugin only installs EE code, return `MODULE_NO_RESIDENT_END` from `_start`. The
module is then unloaded and its IOP memory freed; the EE code stays.

## Rules

1. Return `MODULE_RESIDENT_END` once a callback hook is installed. It points into your
   module.
2. Install hooks and patches in `_start`. The game is frozen until all plugins are loaded.
3. Callbacks have a 4 KB stack. Make large buffers `static`.
4. Outside a callback, `irxme_call()` runs on a high-priority thread that can interrupt the
   game anywhere. Prefer calling from a hook.
5. Don't hook functions that run inside interrupt handlers.
6. Don't block for long. After 10 s without a `irxme_*` call, the EE gives up and all mods
   are switched off.
7. The first two instructions of a hooked function are moved. Branches there are refused
   with `IRXME_ERR_RELOC`. Nothing checks whether other code jumps to the second one.

## Finding addresses

`games/<id>/include` lists what is known. For more, load the ELF from your disc into Ghidra with an R5900 extension, or use PCSX2's debugger.
Additions to the header are welcome.
