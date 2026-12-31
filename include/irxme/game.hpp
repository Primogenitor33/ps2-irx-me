// What the shared code has to know about a game. One of these per game, in
// games/<id>/game.hpp. Works on the PC, the EE and the IOP.
#pragma once

namespace irxme {

using address = unsigned int;

struct MemoryPatch {
	address at;
	unsigned int before, after;
	const char *note;
};

// Ways to leave more IOP memory for mods on a real console, for a game that has little of
// it. Each may cost something, so a game only lists what it needs and was tested with.
// What they do is in tools/savings.cpp.
enum Saving : unsigned int {
	NO_SAVINGS = 0,
	SMALL_USB = 1,                      // a USB driver for just a drive and a hub, 31 KB
};

struct Neutrino {                       // optional, for a real console
	const char *elf;                    // "SLUS_123.45"
	address hook;                       // the start-up code's "jal main"
	unsigned int hook_code;             // that instruction
	unsigned int trigger_code[2];       // first two instructions of Game::trigger
	unsigned int savings;               // see Saving
	unsigned int accent;                // 0xRRGGBB, its colour in the launcher, or 0. A light one: the text on it is black
};

// For a game that loads its IOP modules from memory and has no function that takes
// a path. The loader then asks the IOP itself, through the game's own library.
struct LoadFile {
	address init;                       // sceSifLoadFileInit()
	address call_rpc;                   // sceSifCallRpc(client, function, mode, ...)
	address client;                     // the client data that init fills in
};

struct Game {
	const char *id;                     // equals the folder name, players see it
	const char *name, *serial;
	unsigned int crc;                   // as PCSX2 shows it

	address entry;                      // runs once before any module is loaded, normally main()
	unsigned int entry_code[2];         // its first two instructions
	address load_module;                // sceSifLoadModule(path, arglen, args), or 0: use load_file
	LoadFile load_file;                 // only without load_module
	address load_module_hook;           // every module load by path passes through this, or 0
	address trigger;                    // its first call starts the core
	address late_trigger;               // optional second loader, or 0

	// For a game that replaces part of its program while it runs, such as the code of
	// a level: the function that puts new code in place, or 0. See on_code_change().
	address code_loader;
	address code_start, code_end;       // the part of memory where that code goes

	address memory_start, memory_end;   // everything in between is ours
	MemoryPatch patches[8];             // words that keep the game out of it
	// Bytes of IOP memory the game's own drivers and sound need after ours. The core
	// refuses plugins that would take it away. 0: not measured, a guess is used.
	unsigned int iop_needed;
	// Optional. Some games need one large piece of IOP memory for a driver and leave room again once it
	// has it. late_load is a function that runs soon after the drivers are in place, once and before anything
	// else happens. A plugin that doesn't fit before them is then loaded there, if this much stays free,
	// counted from the same moment as iop_needed.
	address late_load;
	unsigned int iop_needed_late;
	Neutrino neutrino;

	constexpr unsigned int iop_reserve() const { return iop_needed ? iop_needed : 0x100000; }
	// A function that runs for each module, whether by path or from memory.
	constexpr address any_module_load() const { return load_module_hook ? load_module_hook : trigger; }

	static constexpr unsigned int LOADER_SIZE = 0x300;
	static constexpr unsigned int AGENT_SIZE = 0x10000;
	static constexpr unsigned int MIN_HEAP = 0x10000;
	// Below 0x100000 lies memory of the console's start-up program, which most games
	// never touch. The kernel uses the first part. From here on it is Neutrino's until
	// the game resets the IOP, which is before plugins are loaded. What has to be
	// there earlier, the loader and the agent, goes to the top, where Neutrino never is.
	static constexpr address LOW_MEMORY = 0x00095000, NEUTRINO_END = 0x000D0000;
	constexpr bool low() const { return memory_start < 0x00100000; }
	constexpr address loader() const { return low() ? memory_end - AGENT_SIZE - LOADER_SIZE : memory_start; }
	constexpr address agent() const { return loader() + LOADER_SIZE; }
	constexpr address heap() const { return low() ? memory_start : agent() + AGENT_SIZE; }
	constexpr address heap_end() const { return low() ? loader() : memory_end; }
	// Size of an IRXME_EE_SLOT
	constexpr unsigned int ee_slot() const { return heap_end() - heap() >= 0xA0000 ? 0x10000 : 0x4000; }
	constexpr bool has_neutrino() const { return neutrino.elf != nullptr; }
};

constexpr bool is_branch(unsigned int w)
{
	unsigned int op = w >> 26, fn = w & 63, rs = w >> 21 & 31;
	return (op >= 1 && op <= 7) || (op >= 0x14 && op <= 0x17) || (op == 0 && (fn == 8 || fn == 9)) ||
	       (op >= 0x10 && op <= 0x12 && rs == 8) || w == 0x42000018;
}

// nullptr when the description makes sense, otherwise what is wrong with it.
constexpr const char *problem(const Game &g)
{
	auto code = [](address a) { return a >= 0x00100000 && a < 0x02000000 && a % 4 == 0; };
	int n = 0;
	if (!g.id || !g.name || !g.serial) return "id, name and serial are required";
	for (; g.id[n]; n++) {
		char c = g.id[n];
		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return "id: use a-z 0-9 _ -";
	}
	if (n < 1 || n > 24) return "id: use 1 to 24 characters";
	if (!g.crc) return "crc is missing";
	if (!code(g.entry)) return "entry: not a code address";
	if (is_branch(g.entry_code[0]) || is_branch(g.entry_code[1])) return "entry_code: a branch or jump can't be moved, pick another entry";
	if (g.load_module) {
		if (!code(g.load_module)) return "load_module: not a code address";
		if (!code(g.load_module_hook)) return "load_module_hook: not a code address";
	} else {
		if (!code(g.load_file.init) || !code(g.load_file.call_rpc) || !code(g.load_file.client)) return "load_module or all of load_file is required";
		if (g.load_module_hook) return "load_module_hook: needs load_module";
	}
	if (!code(g.trigger)) return "trigger: not a code address";
	if (g.late_trigger && !code(g.late_trigger)) return "late_trigger: not a code address";
	if (g.code_loader) {
		if (!code(g.code_loader)) return "code_loader: not a code address";
		if (!code(g.code_start) || g.code_end <= g.code_start || g.code_end > 0x02000000) return "code_start, code_end: not a range";
		if (g.code_start < g.memory_end && g.code_end > g.memory_start) return "code_start, code_end: overlaps the memory for plugins";
		if (g.code_loader >= g.code_start && g.code_loader < g.code_end) return "code_loader: must not be in the part that is replaced";
	}
	const address triggers[] = { g.trigger, g.late_trigger };
	for (address t : triggers)
		if (t && t + 8 > g.entry && t < g.entry + 8) return "trigger overlaps entry";
	if (g.memory_start % 16 || g.memory_end % 16) return "memory: must be 16-byte aligned";
	if (g.memory_start < Game::LOW_MEMORY || g.memory_end > 0x02000000) return "memory: outside the game's RAM";
	if (g.memory_end < g.memory_start + Game::LOADER_SIZE + Game::AGENT_SIZE + Game::MIN_HEAP) return "memory: at least 0x20300 bytes are needed";
	if (g.low() && (g.memory_end > 0x00100000 || g.loader() < Game::NEUTRINO_END)) return "memory: below 0x100000 it has to end near 0x100000";
	if (g.iop_needed > 0x1C0000) return "iop_needed: more than there is";
	if (g.late_load && !code(g.late_load)) return "late_load: not a code address";
	if (g.late_load && (!g.iop_needed_late || g.iop_needed_late >= g.iop_needed)) return "iop_needed_late: has to be less than iop_needed";
	for (const auto &p : g.patches)
		if (p.at && !code(p.at)) return "patches: bad address";
	if (g.has_neutrino()) {
		if (!code(g.neutrino.hook)) return "neutrino.hook: not a code address";
		if (g.neutrino.hook_code >> 26 != 3) return "neutrino.hook_code: must be a jal, its return address gets overwritten";
	}
	return nullptr;
}

} // namespace irxme
