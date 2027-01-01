// For plugins that live in main RAM only and use no IOP memory. A plugin folder
// with an "ee" folder and no .cpp files of its own becomes one: <name>.ram.
//
//   IRXME_RAM_PLUGIN("mymod") { ... }      runs once, before the game continues
//   IRXME_EVERY_FRAME { ... }              optional: once per vertical blank, the game stands still
//   IRXME_CODE_CHANGE { ... }              optional: at start and after the game replaced code. "result" is
//                                          what its code loader returned, 0 at the start
//
// hook() works in IRXME_RAM_PLUGIN and IRXME_CODE_CHANGE.
#pragma once
#include <irxme_ee.hpp>
#include <irxme/ram.hpp>
#ifdef IRXME_EE_BASE
#error This plugin has a .cpp file outside its ee folder. Move everything into ee, or include irxme_ee.hpp
#endif
#ifndef IRXME_MAX_REQUESTS
#define IRXME_MAX_REQUESTS 64                      // hooks per call of one of the functions above
#endif

extern "C" {
void irxme_ram_start();
__attribute__((weak)) void irxme_ram_frame();
__attribute__((weak)) void irxme_ram_changed(u32 result);
}
#define IRXME_RAM_PLUGIN(name) extern "C" __attribute__((used)) const char irxme_ram_name[] = name; extern "C" void irxme_ram_start()
#define IRXME_EVERY_FRAME extern "C" void irxme_ram_frame()
#define IRXME_CODE_CHANGE extern "C" void irxme_ram_changed([[maybe_unused]] u32 result)

namespace irxme {
inline RamRequest ram_requests[IRXME_MAX_REQUESTS];
inline char ram_arguments[96];
extern "C" {
extern RamInfo irxme_ram_info;
__attribute__((weak, used)) RamInfo irxme_ram_info{ nullptr, nullptr, irxme_ram_start, irxme_ram_frame, irxme_ram_changed,
	ram_requests, 0, IRXME_MAX_REQUESTS, ram_arguments, sizeof(ram_arguments) };
}

// Sends every call of the function at "at" to yours. To call the original, declare it
// with IRXME_ORIGINAL(ret, name, args...) and pass name_slot.
template <class R, class... A> void hook(u32 at, R (*function)(A...), volatile u32 &original_slot)
{
	RamInfo &i = irxme_ram_info;
	if (i.requested < i.room) i.requests[i.requested] = { at, reinterpret_cast<u32>(function), reinterpret_cast<u32>(&original_slot) };
	i.requested = i.requested + 1;                 // the core says so if there are too many
}
template <class R, class... A> void hook(u32 at, R (*function)(A...))
{
	static volatile u32 unused;
	hook(at, function, unused);
}
// For code that goes on elsewhere instead of returning, or reads its return address or the caller's stack: a plain jump
// that keeps no registers.
// With hook(), the core keeps those that the game or another mod may count on.
template <class R, class... A> void hook_jump(u32 at, R (*code)(A...), volatile u32 &original_slot)
{
	hook(at, reinterpret_cast<R (*)(A...)>(reinterpret_cast<u32>(code) | 1), original_slot);
}
template <class R, class... A> void hook_jump(u32 at, R (*code)(A...))
{
	static volatile u32 unused;
	hook_jump(at, code, unused);
}

// To the PCSX2 log. %d %u %x %c %s, with a width such as %08x. No floats.
template <class... A> void print(const char *format, A... values)
{
	const u32 list[sizeof...(A) + 1] = { (u32)values..., 0 };
	irxme_ram_info.api->print(format, list, sizeof...(A));
}
// Looks for instructions in [from, to). A bit only counts if it is set in the mask.
// Sees the game's own code also where other plugins have hooks.
struct Pattern { u32 word, mask = 0xFFFFFFFF; };
template <int N> u32 find(u32 from, u32 to, const Pattern (&pattern)[N]) { return irxme_ram_info.api->find(from, to, pattern, N); }
// Changes the game's code. For data a plain assignment to IRXME_VARIABLE is enough.
inline void write_code(u32 to, const void *from, u32 bytes) { irxme_ram_info.api->write_code(to, from, bytes); }
template <int N> void write_code(u32 to, const u32 (&words)[N]) { write_code(to, words, sizeof(words)); }

// For plugins that work together: one gives something a name, others look it up. An .irx can do both too.
//   publish("mymod.state", &state);                 up to 23 characters, a plain text like this. ERR_BUSY: the name is taken
//   if (auto *s = published<State>("mymod.state"))  nullptr: that plugin isn't there, or not yet
// Plugins load in the order of plugins.txt, so look in IRXME_EVERY_FRAME or in a hook: all are there by then.
#define IRXME_NEEDS_API_6 asm(".weak irxme_ram_api_6\n .set irxme_ram_api_6, 1")
inline int publish(const char *name, const volatile void *what)
{
	IRXME_NEEDS_API_6;
	return irxme_ram_info.api->publish(name, reinterpret_cast<u32>(what));
}
template <class T> T *published(const char *name)
{
	IRXME_NEEDS_API_6;
	return reinterpret_cast<T *>(irxme_ram_info.api->published(name));
}

// Files next to the game, or in the mods folder on a console (saving needs an overlay.vfs there).
//
//   static File file;                             has to stay where it is until busy() is false
//   file.save("mymod/score.bin", &score, sizeof(score));
//   if (!file.busy() && file.result == sizeof(score)) ...
//
// Nothing waits: the work is done while the game goes on, and never before it has started.
// The data must stay as it is as long as busy() is true.
struct File : FileRequest {
	bool busy() const { return state == FILE_BUSY; }
	void load(const char *file, void *to, u32 room) { start(file, to, room, 0); }
	void save(const char *file, const void *from, u32 bytes) { start(file, from, bytes, 1); }
	void start(const char *file, const void *data, u32 bytes, u32 write)
	{
		u32 n = 0;
		for (; n < sizeof(name) - 1 && file[n]; n++) name[n] = file[n];
		name[n] = 0;
		at = reinterpret_cast<u32>(data); size = bytes; saving = write; result = 0;
		irxme_ram_info.api->file(this);
	}
};

// The words after the file name in plugins.txt. The first one has number 0.
inline const char *argument(int number)
{
	const char *c = ram_arguments;
	for (;; number--) {
		while (*c == ' ') c++;
		if (!number || !*c) return c;
		while (*c && *c != ' ') c++;
	}
}
inline int argument(int number, int otherwise)
{
	const char *c = argument(number);
	bool minus = *c == '-';
	if (minus) c++;
	if (*c < '0' || *c > '9') return otherwise;
	int v = 0;
	for (; *c >= '0' && *c <= '9'; c++) v = v * 10 + *c - '0';
	return minus ? -v : v;
}
} // namespace irxme
