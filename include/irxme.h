/*
 * irxme - write IOP modules (IRX) that read, write, call and hook the
 * EE side of a PS2 game.
 *
 * An IRX runs on the IOP, a separate CPU with its own RAM. Game addresses
 * are therefore plain u32 values here, never pointers you can dereference.
 */
#ifndef IRXME_H
#define IRXME_H
#include <types.h>
#include <irx.h>
#include "irxme_shared.h"

/* Addresses differ between games, so a plugin only loads in the game it was
 * built for. Set ANY_GAME := 1 in its Makefile if it uses none; the IRXME_EE_*,
 * IRXME_LOAD_* and IRXME_GAME_* names are not available then. */
#if !defined(IRXME_ANY_GAME) && !defined(IRXME_NO_TAG)
static const char irxme_game_tag[] __attribute__((used)) = "IRXME=" IRXME_GAME_ID;
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- memory ---------------------------------------------------------- */
int irxme_read(void *dst, u32 ee_src, u32 len);
int irxme_write(u32 ee_dst, const void *src, u32 len);
int irxme_fill(u32 ee_dst, int byte, u32 len);
/* Copies at most max-1 chars plus NUL; returns the copied length. */
int irxme_read_str(char *dst, u32 ee_src, u32 max);
/* Like irxme_write but also makes the change visible to instruction fetch. */
int irxme_patch_code(u32 ee_dst, const void *src, u32 len);

/* EE heap for your data and code, 16-byte aligned. 0 on failure. */
u32 irxme_alloc(u32 size);
/* Claim a fixed range (for EE payloads linked at a known address). */
int irxme_reserve(u32 ee_addr, u32 size);
int irxme_free(u32 ee_addr);

/* ---- calling game functions ------------------------------------------ */
typedef struct IrxmeCall {
	u32 func;
	u32 a[8];      /* a0-a3, t0-t3 (32-bit, sign-extended)  */
	u32 f[8];      /* f12-f19, raw IEEE-754 bits            */
	u32 stack[8];  /* 9th and later integer args            */
	u32 v0, v1;    /* results                               */
	u32 f0;        /* float result, raw bits                */
} IrxmeCall;
/* Returns 0 or a IRXME_ERR_*. */
int irxme_callx(IrxmeCall *c);
/* Shorthand, returns v0. Use irxme_callx when you must see link errors. */
u32 irxme_call(u32 func, u32 a0, u32 a1, u32 a2, u32 a3);

/* ---- hooking --------------------------------------------------------- */
typedef struct IrxmeCtx {
	volatile unsigned int *r;     /* 32 GPRs, low 32 bits; use IRXME_A0.. below  */
	volatile unsigned int *f;     /* 32 FPRs, raw bits                        */
	u32 frame;           /* EE address of the full register frame    */
	void *user;          /* the pointer you gave irxme_hook()           */
	volatile unsigned int *cookie;/* yours, carried from PRE to POST          */
	volatile unsigned int *skip;  /* PRE: set to 1 to not run the original    */
	IrxmeChan *ch;
} IrxmeCtx;
typedef void (*IrxmeHookFn)(IrxmeCtx *ctx);

enum { IRXME_V0 = 2, IRXME_V1, IRXME_A0, IRXME_A1, IRXME_A2, IRXME_A3,
       IRXME_T0, IRXME_T1, IRXME_T2, IRXME_T3, IRXME_S0 = 16, IRXME_GP = 28, IRXME_SP, IRXME_FP, IRXME_RA };

/* Hook a function. Either callback may be NULL. Returns id >= 0 or error.
 * The game thread that hit the hook is frozen while a callback runs, and
 * every irxme_* call made inside the callback executes on that thread. */
int irxme_hook(u32 func, IrxmeHookFn pre, IrxmeHookFn post, void *user);
/* Hook any instruction; all 32 GPRs and FPRs can be read and changed
 * (except sp). Address and address+4 must not be a branch or its slot. */
int irxme_hook_mid(u32 addr, IrxmeHookFn cb, void *user);
/* Redirect a function to EE code you uploaded. No IOP round trip.
 * ee_orig_slot (EE address of a function pointer, or 0) receives an address
 * that calls the original. It is written before the hook goes live. */
int irxme_hook_native(u32 func, u32 ee_replacement, u32 ee_orig_slot);
/* IRXME_ERR_BUSY: another hook was placed on top. A callback hook is then muted;
 * a native hook stays active, so unhook in reverse order. */
int irxme_unhook(int id);

/* Inside a callback: copy a string to EE memory, valid until the
 * hooked function returns. Returns its EE address, 0 if out of room
 * (512 bytes per hook invocation). */
u32 irxme_ctx_str(IrxmeCtx *ctx, const char *s);
/* PRE only: skip the original and return this value instead. */
#define irxme_ctx_return(ctx, val) do { (ctx)->r[IRXME_V0] = (val); *(ctx)->skip = 1; } while (0)

/* Called once per vblank with the game frozen. Returns 0 or error. */
int irxme_on_frame(void (*cb)(void *user), void *user);

/* Events that never reached a callback because all channels were busy. */
u32 irxme_dropped(void);

/* ---- typed helpers --------------------------------------------------- */
static inline u32 irxme_read32(u32 ee) { u32 v = 0; irxme_read(&v, ee, 4); return v; }
static inline u16 irxme_read16(u32 ee) { u16 v = 0; irxme_read(&v, ee, 2); return v; }
static inline u8  irxme_read8 (u32 ee) { u8  v = 0; irxme_read(&v, ee, 1); return v; }
static inline int irxme_write32(u32 ee, u32 v) { return irxme_write(ee, &v, 4); }
static inline int irxme_write16(u32 ee, u16 v) { return irxme_write(ee, &v, 2); }
static inline int irxme_write8 (u32 ee, u8  v) { return irxme_write(ee, &v, 1); }
static inline u32 irxme_f2u(float f) { union { float f; u32 u; } x; x.f = f; return x.u; }
static inline float irxme_u2f(u32 u) { union { float f; u32 u; } x; x.u = u; return x.f; }

/* Upload the plugin's EE payload and apply its PATCH / IRXME_POKE edits. Call it
 * from _start: the game is frozen then, so it never sees a half-done patch.
 * Usage: irxme_install(EE_BASE, ee_payload, ee_payload_size, ee_patches) */
static inline int irxme_install(u32 base, const void *image, u32 size, const unsigned int *patches)
{
	int r;
	if (size) {
		if ((r = irxme_reserve(base, size)) < 0) return r;
		if ((r = irxme_patch_code(base, image, size)) < 0) return r;
	}
	for (; patches[0]; patches += 2 + patches[1] / 4)
		if ((r = irxme_patch_code(patches[0], patches + 2, patches[1])) < 0) return r;
	return 0;
}

/* ---- import table (for imports.lst) ---------------------------------- */
#define irxme_IMPORTS_start DECLARE_IMPORT_TABLE(irxme, 1, 1)
#define irxme_IMPORTS_end END_IMPORT_TABLE
#define I_irxme_read        DECLARE_IMPORT(4, irxme_read)
#define I_irxme_write       DECLARE_IMPORT(5, irxme_write)
#define I_irxme_fill        DECLARE_IMPORT(6, irxme_fill)
#define I_irxme_read_str    DECLARE_IMPORT(7, irxme_read_str)
#define I_irxme_patch_code  DECLARE_IMPORT(8, irxme_patch_code)
#define I_irxme_alloc       DECLARE_IMPORT(9, irxme_alloc)
#define I_irxme_reserve     DECLARE_IMPORT(10, irxme_reserve)
#define I_irxme_free        DECLARE_IMPORT(11, irxme_free)
#define I_irxme_callx       DECLARE_IMPORT(12, irxme_callx)
#define I_irxme_call        DECLARE_IMPORT(13, irxme_call)
#define I_irxme_hook        DECLARE_IMPORT(14, irxme_hook)
#define I_irxme_hook_mid    DECLARE_IMPORT(15, irxme_hook_mid)
#define I_irxme_hook_native DECLARE_IMPORT(16, irxme_hook_native)
#define I_irxme_unhook      DECLARE_IMPORT(17, irxme_unhook)
#define I_irxme_ctx_str     DECLARE_IMPORT(18, irxme_ctx_str)
#define I_irxme_on_frame    DECLARE_IMPORT(19, irxme_on_frame)
#define I_irxme_dropped     DECLARE_IMPORT(20, irxme_dropped)

#ifdef __cplusplus
}
#endif
#endif
