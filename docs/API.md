# API reference

Header: `irxme.h`. Addresses that differ per game: `games/<id>/include`. EE side: `irxme_ee.h` (C), `irxme_ee.inc` (assembly).

Functions that return `int` give 0 or a positive value on success and a `IRXME_ERR_*` code
on failure. EE addresses are `u32`.

## Memory

| Function | |
|---|---|
| `int irxme_read(void *dst, u32 ee_src, u32 len)` | EE to your buffer |
| `int irxme_write(u32 ee_dst, const void *src, u32 len)` | Your buffer to the EE |
| `int irxme_fill(u32 ee_dst, int byte, u32 len)` | Fill EE memory |
| `int irxme_read_str(char *dst, u32 ee_src, u32 max)` | Copy a string, at most `max-1` characters. Always terminated. Returns the length |
| `int irxme_patch_code(u32 ee_dst, const void *src, u32 len)` | `irxme_write` that also flushes the instruction cache. Use it for code |
| `irxme_read8/16/32(ee)`, `irxme_write8/16/32(ee, value)` | Single values. Reads return 0 on error |

Any alignment and length is fine. Valid ranges are main RAM from `00080000`, its
uncached mirrors, the scratchpad and the hardware registers.

## The game

From `games/<id>/game.toml`, available in every plugin that isn't built with `ANY_GAME`:

| Name | |
|---|---|
| `IRXME_GAME_ID`, `IRXME_GAME_NAME`, `IRXME_GAME_CRC` | Which game this build is for |
| `IRXME_LOAD_MODULE` | `sceSifLoadModule(path, arglen, args)` |
| `IRXME_LOAD_MODULE_HOOK` | Hook this one to see every module load. The path is `IRXME_A0` |
| `IRXME_EE_HEAP`, `IRXME_EE_HEAP_END` | Memory for plugins |

## EE heap

| Function | |
|---|---|
| `u32 irxme_alloc(u32 size)` | 16-byte aligned memory, 0 when full. Not cleared |
| `int irxme_reserve(u32 addr, u32 size)` | Claim a fixed range. `IRXME_ERR_FULL` if any of it is taken |
| `int irxme_free(u32 addr)` | Release a block from either |

`IRXME_EE_HEAP_END - IRXME_EE_HEAP` bytes in total (883 KB in Persona 3 FES), at most 96 blocks.

## Calling game functions

```c
u32 irxme_call(u32 func, u32 a0, u32 a1, u32 a2, u32 a3);
int irxme_callx(IrxmeCall *c);
```

`irxme_call` returns the function's result, or 0 if the call could not be made. Use
`irxme_callx` for error codes, floats, or more than four arguments:

```c
IrxmeCall c;
memset(&c, 0, sizeof(c));
c.func = 0x00123456;
c.a[0] = 1;                  /* arguments 1 to 8: a[0]..a[7]; 9th and later: stack[] */
c.f[0] = irxme_f2u(1.5f);       /* first float argument */
if (irxme_callx(&c) == 0)
	result = c.v0;           /* c.f0 for a float result */
```

## Hooks

| Function | |
|---|---|
| `int irxme_hook(u32 func, IrxmeHookFn pre, IrxmeHookFn post, void *user)` | Callback before and/or after a function. Returns an id |
| `int irxme_hook_mid(u32 addr, IrxmeHookFn cb, void *user)` | Callback at any instruction |
| `int irxme_hook_native(u32 func, u32 ee_replacement, u32 ee_orig_slot)` | Redirect to EE code. The slot (or 0) receives the address of the original |
| `int irxme_unhook(int id)` | Remove a hook. `IRXME_ERR_BUSY` if another was placed on top: a callback hook is then muted, a native one stays |
| `u32 irxme_ctx_str(IrxmeCtx *ctx, const char *s)` | Copy a string to EE memory until the hooked function returns. 512 bytes per call of the function, 0 when full |
| `irxme_ctx_return(ctx, value)` | In a `pre` callback: skip the original and return `value` |

In a callback, `IrxmeCtx` holds:

| Field | |
|---|---|
| `r[32]` | General registers, low 32 bits. Index with `IRXME_V0`, `IRXME_A0`..`IRXME_A3`, `IRXME_T0`..`IRXME_T3`, `IRXME_RA`. Changes are written back, except to `sp` |
| `f[32]` | Float registers as raw bits |
| `user` | The pointer you passed |
| `*cookie` | A `u32` of yours, carried from `pre` to `post` |
| `*skip` | Set by `irxme_ctx_return` |
| `frame` | EE address of the full register frame |

Registers you don't change keep all their 128 bits.

## Per frame

`int irxme_on_frame(void (*cb)(void *user), void *user)` calls `cb` once per vertical blank
with the game frozen. At most 8 in total.

## Installing EE code

```c
int irxme_install(u32 base, const void *image, u32 size, const unsigned int *patches);
```

Reserves `base`, uploads the payload, then applies the in-place edits. Always called as
`irxme_install(EE_BASE, ee_payload, ee_payload_size, ee_patches)`.

## Diagnostics

`u32 irxme_dropped(void)` counts events lost because all four callback channels were busy.

## Limits

| | |
|---|---|
| Hooks | 64 |
| Callbacks running at the same time | 4 |
| Hooked calls in progress | 16. Beyond that the original runs without callbacks |
| Callback stack | 4 KB |

## Errors

| Code | Meaning |
|---|---|
| `IRXME_ERR_FAULT` | Not a valid EE address |
| `IRXME_ERR_RELOC` | The instructions at the hook address can't be moved |
| `IRXME_ERR_LINK` | The EE side has given up. No further call will work |
| `IRXME_ERR_ARG` | Bad argument |
| `IRXME_ERR_FULL` | Out of hooks, blocks or memory, or the range is taken |
| `IRXME_ERR_BUSY` | Another hook sits on top |

## EE side

`irxme_ee.h`, for C payloads:

| Macro | |
|---|---|
| `IRXME_FN(ret, name, addr, args...)` | Declare a game function |
| `IRXME_ORIG(ret, name, args...)` | Declare the hooked original; pass `EE_name_slot` to `irxme_hook_native` |
| `IRXME_VAR(type, addr)` | A game variable |
| `IRXME_EXPORT` | Keep a symbol so `main.c` can use `EE_name` |
| `IRXME_POKE(addr, type, value)` | Replace one word of the game. `addr` is eight hex digits without `0x` |

`irxme_ee.inc`, for assembly payloads: `NEWCODE`, `PATCH addr`, `FIRSTVARS`, `HI()`, `LO()`. See
[Port a pnach](PORTING_PNACH.md).
