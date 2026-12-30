// Turns the linked loader into a pnach for PCSX2 or a config for Neutrino, and
// compares a game description with the game's executable.
#include "tool.hpp"
using irxme::Game;

static std::vector<u32> image(const Elf &loader)
{
	Bytes b = loader.contents(*loader.section(".text"));
	b.resize((b.size() + 3) & ~std::size_t{3});
	if (b.size() > Game::LOADER_SIZE) fail("the loader is too large: {} bytes", b.size());
	std::vector<u32> w(b.size() / 4);
	std::memcpy(w.data(), b.data(), b.size());
	return w;
}
static u32 jump(u32 to) { return 0x08000000 | (to & 0x0FFFFFFF) >> 2; }

std::string make_pnach(const Game &g, const Elf &loader, u32, std::string_view title, std::string_view description)
{
	std::string s;
	auto line = [&](std::string_view l) { s += l; s += "\r\n"; };
	auto word = [&](u32 a, u32 v) { line(std::format("patch=0,EE,{:08X},word,{:08X}", a, v)); };
	line(std::format("[Patches\\{}]", title));
	line(std::format("gametitle={} ({})", g.name, g.serial));
	line(std::format("description={}", description));
	line("author=PS2-IRX-ME (loading method from TGE's HostFS patch)");
	line("");
	line(std::format("// Memory for the loader and mods: {:08X}-{:08X}", g.memory_start, g.memory_end));
	for (auto &p : g.patches)
		if (p.at) { line(std::format("// was {:08X}: {}", p.before, p.note)); word(p.at, p.after); }
	line("");
	line("// Entry point: jump to the loader");
	word(g.entry, jump(loader.symbol("loader_entry")));
	word(g.entry + 4, 0);
	line("");
	line("// Loader");
	u32 a = g.loader();
	for (u32 w : image(loader)) { word(a, w); a += 4; }
	return s;
}

// Codes for Neutrino's cheat engine: 9 = run the others when this instruction is
// reached, 2 = write a word.
std::string make_neutrino(const Game &g, const Elf &loader)
{
	std::string codes;
	int n = 0;
	auto code = [&](u32 a, u32 v, std::string_view note = {}) {
		codes += std::format("    0x{:08X}, 0x{:08X},{}{}\n", a, v, note.empty() ? "" : " # ", note);
		n++;
	};
	code(0x90000000 | g.neutrino.hook, g.neutrino.hook_code, "run the patches when the start-up code calls main()");
	for (auto &p : g.patches) if (p.at) code(0x20000000 | p.at, p.after, p.note);
	u32 a = g.loader();
	for (u32 w : image(loader)) { code(0x20000000 | a, w, a == g.loader() ? "loader" : ""); a += 4; }
	code(0x20000000 | g.trigger, jump(loader.symbol("on_trigger")), "first module load: jump to the loader");
	code(0x20000000 | (g.trigger + 4), 0);
	if (n > 250) fail("{} codes are too many for Neutrino", n);
	return std::format(R"(# {0} ({1}) with PS2-IRX-ME. Generated, needs Neutrino 1.9 or newer.
name = "PS2-IRX-ME for {2}"

eecore.cheats = [
{3}]

# Shares the drive with Neutrino. root= is the folder with the mods.
[[module]]
file = "irxmefs.irx"
load_order = 11  # after fhi_bd, before the drivers
args = ["root=/mods/{2}"]
env = ["EE"]

[[module]]
file = "irxme-{2}.irx"
load_order = 32  # last
env = ["EE"]
)", g.name, g.serial, g.id, codes);
}

// Neutrino 1.9.0-beta6 writes to address 0 when it doesn't emulate the disc: it looks
// for the settings inside cdvdman_emu.irx without having loaded that file. Here the
// file is loaded, but for a slot of the IOP image that doesn't exist, so it never runs.
std::string make_neutrino_disc(std::string_view base)
{
	return std::format(R"(# The same as {0}.toml, for playing from the original disc. Generated.
depends = ["{0}"]

[[module]]
file = "cdvdman_emu.irx"  # never started, only keeps Neutrino from writing to address 0
ioprp = "UNUSED"
env = ["EE"]
)", base);
}

bool check_game(const Game &g, const fs::path &path)
{
	Elf e(load(path));
	bool ok = true;
	auto compare = [&](std::string_view what, bool found, u32 have, u32 want) {
		bool same = found && have == want;
		ok &= same;
		say("{} {}: {:08X}{}", same ? "ok  " : "BAD ", what, want, same ? "" : found ? std::format(" expected, the file has {:08X}", have) : " expected, the file has nothing there");
	};
	auto word = [&](std::string_view what, u32 a, u32 want) { u32 have = 0; bool found = e.word(a, have); compare(what, found, have, want); };
	u32 crc = 0;
	for (std::size_t i = 0; i + 4 <= e.data.size(); i += 4) crc ^= at<u32>(e.data, i);
	compare("CRC", true, crc, g.crc);
	word("entry, 1st instruction", g.entry, g.entry_code[0]);
	word("entry, 2nd instruction", g.entry + 4, g.entry_code[1]);
	for (auto &p : g.patches) if (p.at) word(std::format("memory patch at {:08X}", p.at), p.at, p.before);
	if (g.has_neutrino()) {
		word("neutrino hook", g.neutrino.hook, g.neutrino.hook_code);
		word("trigger, 1st instruction", g.trigger, g.neutrino.trigger_code[0]);
		word("trigger, 2nd instruction", g.trigger + 4, g.neutrino.trigger_code[1]);
	}
	for (auto [what, a] : { std::pair{ "load_module", g.load_module }, { "load_module_hook", g.load_module_hook }, { "load_file.init", g.load_file.init }, { "load_file.call_rpc", g.load_file.call_rpc }, { "load_file.client", g.load_file.client }, { "trigger", g.trigger }, { "late_trigger", g.late_trigger } })
		if (u32 v; a && !e.word(a, v)) { ok = false; say("BAD  {}: {:08X} is outside the file", what, a); }
	for (auto &s : e.segments)
		if (s.type == 1 && s.address < g.memory_end && s.address + s.memory_size > g.memory_start) {
			ok = false;
			say("BAD  memory: the program itself occupies {:08X}-{:08X}", s.address, s.address + s.memory_size);
		}
	return ok;
}
