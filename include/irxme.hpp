// PS2-IRX-ME: write IOP modules (IRX) in C++ that read, write, call and hook
// the EE side of a PS2 game.
//
// An IRX runs on the IOP, a separate CPU with its own RAM. Game addresses are
// therefore plain numbers here, never pointers you can dereference.
#pragma once
#include <initializer_list>
extern "C" {
#include <types.h>
#include <irx.h>
#define export export_                  // a parameter name in loadcore.h
#include <loadcore.h>
#undef export
#include <stdio.h>
}
#include <irxme/protocol.hpp>
#include <irxme/payload.hpp>

// Addresses differ between games, so a plugin only loads in the game it was
// built for. "#define IRXME_ANY_GAME" before the include if it uses none:
// irxme::game is not available then, and one build runs everywhere.
#ifdef IRXME_ANY_GAME
#include <irxme/game.hpp>
#else
#include <irxme/current.hpp>
#ifndef IRXME_NO_TAG
[[gnu::used]] static const char irxme_game_tag[] = "IRXME=" IRXME_GAME_ID;
#endif
#endif

// Name (8 characters are safe) and version of the module. Goes in front of
// "int _start(int argc, char *argv[])".
#define IRXME_PLUGIN(name, major, minor) \
	IRX_ID(name, major, minor) \
	extern "C" int _start(int argc, char *argv[])

namespace irxme {

// ---- memory ------------------------------------------------------------------
int read(void *dst, u32 ee_src, u32 len) asm("irxme_read");
int write(u32 ee_dst, const void *src, u32 len) asm("irxme_write");
int fill(u32 ee_dst, int byte, u32 len) asm("irxme_fill");
// Copies at most max-1 chars plus NUL; returns the copied length.
int read_string(char *dst, u32 ee_src, u32 max) asm("irxme_read_string");
// Like write, but also makes the change visible to instruction fetch.
int patch_code(u32 ee_dst, const void *src, u32 len) asm("irxme_patch_code");

// One value: get<u32>(address), put<u16>(address, 5), put(address, 1.5f).
// get returns zero on error.
template <class T> T get(u32 ee) { T v{}; read(&v, ee, sizeof(T)); return v; }
template <class T> int put(u32 ee, T v) { return write(ee, &v, sizeof(T)); }

// EE heap for your data and code, 16-byte aligned. 0 on failure.
u32 alloc(u32 size) asm("irxme_alloc");
int reserve(u32 ee_addr, u32 size) asm("irxme_reserve");   // claim a fixed range
int free(u32 ee_addr) asm("irxme_free");

// ---- calling game functions ----------------------------------------------------
constexpr u32 bits(float f) { return __builtin_bit_cast(u32, f); }
constexpr float real(u32 u) { return __builtin_bit_cast(float, u); }

struct Call {
	u32 func;
	u32 a[8];                           // a0-a3, t0-t3 (32-bit, sign-extended)
	u32 f[8];                           // f12-f19, raw bits
	u32 stack[8];                       // 9th and later integer arguments
	u32 v0, v1;                         // results
	u32 f0;                             // float result, raw bits
};
// Returns 0 or an ERR_*.
int call(Call &c) asm("irxme_call");
// call(address, 1, 2.5f, 3): up to 8 integers and 8 floats in any order.
// Returns v0, or 0 when the call could not be made.
template <class... A> u32 call(u32 func, A... args)
{
	Call c;
	[[maybe_unused]] int n = 0, m = 0;
	c.func = func;
	for (u32 *p = c.a; p < &c.v0; p++) *p = 0;
	([&] {
		if constexpr (__is_same(A, float)) c.f[m++] = bits(args);
		else c.a[n++] = static_cast<u32>(args);
	}(), ...);
	return call(c) ? 0 : c.v0;
}

// ---- hooking -------------------------------------------------------------------
enum Register { V0 = 2, V1, A0, A1, A2, A3, T0, T1, T2, T3, S0 = 16, GP = 28, SP, FP, RA };

struct Context {
	volatile unsigned int *r;           // 32 GPRs, low 32 bits: ctx.r[A0]
	volatile unsigned int *f;           // 32 FPRs, raw bits: ctx.f[12] is the first float argument
	u32 frame;                          // EE address of the full register frame
	void *user;                         // the pointer you gave hook()
	volatile unsigned int &cookie;      // yours, carried from before to after
	volatile unsigned int &skip;
	Channel *channel;

	// In "before": don't run the original, return this instead.
	void skip_and_return(u32 value) { r[V0] = value; skip = 1; }
};
using Callback = void(Context &ctx);

// Hook a function. Either callback may be nullptr. Returns id >= 0 or an error.
// The game thread that hit the hook is frozen while a callback runs, and every
// call into irxme made inside the callback executes on that thread.
int hook(u32 func, Callback *before, Callback *after = nullptr, void *user = nullptr) asm("irxme_hook");
// Hook any instruction; all registers can be read and changed (except sp).
// Address and address+4 must not be a branch or its slot.
int hook_instruction(u32 addr, Callback *cb, void *user = nullptr) asm("irxme_hook_instruction");
// Redirect a function to EE code you uploaded. No IOP round trip. ee_slot (EE
// address of a function pointer, or 0) receives an address that calls the
// original. It is written before the hook goes live.
int hook_native(u32 func, u32 ee_replacement, u32 ee_slot = 0) asm("irxme_hook_native");
// Your function may change any register: the core keeps those the game or another
// mod may count on, and carries over up to eight stack arguments.
//
// hook_jump: for code that goes on elsewhere instead of returning, or reads
// its return address or the caller's stack. A plain jump, nothing is kept. The slot receives an address that
// runs the two replaced instructions and continues behind them.
inline int hook_jump(u32 at, u32 ee_code, u32 ee_slot = 0) { return hook_native(at, ee_code | 1, ee_slot); }
// ERR_BUSY: another hook was placed on top. A callback hook is then muted; a
// native hook stays active, so unhook in reverse order.
int unhook(int id) asm("irxme_unhook");

// Inside a callback: copy a string to EE memory, valid until the hooked function
// returns. Returns its EE address, 0 if out of room (512 bytes per call).
u32 temporary_string(Context &ctx, const char *s) asm("irxme_temporary_string");

// Called once per vblank with the game frozen. Returns 0 or an error.
int on_frame(void (*cb)(void *user), void *user = nullptr) asm("irxme_on_frame");

// ---- games that replace their own code --------------------------------------------
// Some games load other code over part of the program, for each level for example.
// Hooks and patches in that part are gone then, and functions may have moved.
//
// find() looks for instructions in [from, to) and returns their EE address or 0. A
// bit of the word is only compared if it is set in the mask. It sees the game's own
// code also where other plugins have hooks. At most 32 words.
struct Pattern { u32 word, mask = 0xFFFFFFFF; };
u32 find(u32 from, u32 to, const Pattern *pattern, int count) asm("irxme_find");
template <int N> u32 find(u32 from, u32 to, const Pattern (&pattern)[N]) { return find(from, to, pattern, N); }
// Calls cb now, and again each time the game has put new code in place and not yet
// run it. Hooks that were overwritten have been removed by then. Only for games
// whose description has a code_loader, otherwise ERR_ARG.
// result: what the game's code loader returned, 0 for the call right away.
int on_code_change(void (*cb)(u32 result)) asm("irxme_on_code_change");

// Called once, after every plugin was loaded and before the game continues.
// Works even if the drive with plugins.txt can't be read, when
// something else than the core loads the module.
int on_loaded(void (*cb)()) asm("irxme_on_loaded");
// Bytes of IOP memory that nobody needs, neither the game nor plugins still to be loaded. In on_loaded()
// a plugin can take a part of it for something it could do without, such as a larger buffer. May be negative.
int spare_iop_memory() asm("irxme_spare_iop_memory");
// For plugins that work together: one gives an address in EE memory a name, others look it up. Nobody
// needs a fixed address, and the order in plugins.txt doesn't matter if you look in on_loaded(), or later.
//   publish("mymod.state", ee::state);              up to 23 characters. ERR_BUSY: the name is taken
//   u32 at = published("mymod.state");              0: that plugin isn't there
int publish(const char *name, u32 ee_addr) asm("irxme_publish");
u32 published(const char *name) asm("irxme_published");
// The core's own messages about loading plugins, for showing them on a console, which has no
// log. Runs in the thread that loads them, so only copy the text. For modules Neutrino loads.
void on_message(void (*cb)(const char *text)) asm("irxme_on_message");

// Events that never reached a callback because all channels were busy.
u32 dropped_events() asm("irxme_dropped_events");

// ---- EE code built with the plugin -----------------------------------------------
struct Payload {
	u32 base, size, align;              // base: 0 until install() has found a place
	unsigned char *image;               // followed by the edits: {address, bytes, words...}, ..., 0
	const unsigned short *moves;        // for move_code(). None if the plugin chose its address
};
// Finds a place for the plugin's EE code, uploads it and applies its in-place edits. Call it from
// _start: the game is frozen then, so it never sees a half-done patch. ee::<name> is known afterwards.
inline int install(Payload &p)
{
	int r = 0;
	if (p.size && !p.base) {
		const u32 block = alloc(p.size + p.align - 16);      // alloc aligns to 16
		if (!block) return ERR_FULL;
		p.base = (block + p.align - 1) & ~(p.align - 1);
		move_code(p.image, p.moves, p.base);
	} else if (p.size && (r = reserve(p.base, p.size)) < 0) return r;
	if (p.size && (r = patch_code(p.base, p.image, p.size)) < 0) return r;
	for (const unsigned int *q = reinterpret_cast<const unsigned int *>(p.image + p.size); q[0]; q += 2 + q[1] / 4)
		if ((r = patch_code(q[0], q + 2, q[1])) < 0) return r;
	return 0;
}
// An address in EE code that install() places. Use it like a u32, after install().
template <Payload &payload> struct Placed {
	u32 offset;
	operator u32() const { return payload.base + offset; }
};

} // namespace irxme
