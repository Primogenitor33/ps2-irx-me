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

struct Neutrino {                       // optional, for a real console
	const char *elf;                    // "SLUS_123.45"
	address hook;                       // the start-up code's "jal main"
	unsigned int hook_code;             // that instruction
	unsigned int trigger_code[2];       // first two instructions of Game::trigger
};

struct Game {
	const char *id;                     // equals the folder name, players see it
	const char *name, *serial;
	unsigned int crc;                   // as PCSX2 shows it

	address entry;                      // runs once before any module is loaded, normally main()
	unsigned int entry_code[2];         // its first two instructions
	address load_module;                // sceSifLoadModule(path, arglen, args)
	address load_module_hook;           // the function every module load passes through
	address trigger;                    // its first call starts the core
	address late_trigger;               // optional second loader, or 0

	address memory_start, memory_end;   // everything in between is ours
	MemoryPatch patches[8];             // words that keep the game out of it
	Neutrino neutrino;

	static constexpr unsigned int LOADER_SIZE = 0x300;
	static constexpr unsigned int AGENT_SIZE = 0x23000;
	static constexpr unsigned int MIN_HEAP = 0x10000;
	constexpr address loader() const { return memory_start; }
	constexpr address agent() const { return memory_start + LOADER_SIZE; }
	constexpr address heap() const { return agent() + AGENT_SIZE; }
	constexpr address heap_end() const { return memory_end; }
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
	if (!code(g.load_module)) return "load_module: not a code address";
	if (!code(g.load_module_hook)) return "load_module_hook: not a code address";
	if (!code(g.trigger)) return "trigger: not a code address";
	if (g.late_trigger && !code(g.late_trigger)) return "late_trigger: not a code address";
	const address triggers[] = { g.trigger, g.late_trigger };
	for (address t : triggers)
		if (t && t + 8 > g.entry && t < g.entry + 8) return "trigger overlaps entry";
	if (g.memory_start % 16 || g.memory_end % 16) return "memory: must be 16-byte aligned";
	if (g.memory_start < 0x00100000 || g.memory_end > 0x02000000) return "memory: outside the game's RAM";
	if (g.memory_end < g.heap() + Game::MIN_HEAP) return "memory: at least 0x33300 bytes are needed";
	for (const auto &p : g.patches)
		if (p.at && !code(p.at)) return "patches: bad address";
	if (g.has_neutrino()) {
		if (!code(g.neutrino.hook)) return "neutrino.hook: not a code address";
		if (g.neutrino.hook_code >> 26 != 3) return "neutrino.hook_code: must be a jal, its return address gets overwritten";
	}
	return nullptr;
}

} // namespace irxme
