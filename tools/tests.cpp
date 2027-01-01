#include "tests.hpp"
#include <algorithm>
#include <random>
#include <regex>
#include "../test/stand_ins.hpp"

#define ROW(name, address, id) { #name, address, id },
extern const std::vector<StandIn> common_stand_ins;
const std::vector<StandIn> common_stand_ins{ COMMON_STAND_INS(ROW) };

Tests::Tests(const Entry &e, std::optional<fs::path> ref, bool v) : entry(e), game(e.game), reference(std::move(ref)), verbose(v)
{
	auto f = folders(e);
	build = f.build; dist = f.dist;
	early = dist / "patches" / std::format("{:08X}.IrxLoader.pnach", game.crc);
	late = dist / "patches" / std::format("{:08X}.IrxLoaderLate.pnach", game.crc);
	folder = std::string("irxme/") + game.id;
}
void Tests::expect(std::string_view name, bool ok, const std::string &info)
{
	say("{} {}", ok ? "PASS" : "FAIL", name);
	if (!ok) { failed++; if (!info.empty()) say("     {}", info); }
}
Machine Tests::machine(const fs::path &host, std::string_view scenario, const fs::path &pnach, bool is_reference) const
{
	Machine m(host);
	m.verbose = verbose;
	m.names[0] = "load_module"; m.names[6] = "load_file_init"; m.names[7] = "call_rpc";
	for (auto *v : { &common_stand_ins, &entry.stand_ins }) for (auto &s : *v) m.names[s.id] = s.name;
	m.string_functions = string_functions;
	m.internal_loader = game.load_module && game.load_module != game.load_module_hook;
	m.reference = m.ee.loose = is_reference;
	m.load_elf(build / "test" / (std::string(scenario) + ".elf"));
	for (auto &p : game.patches) if (p.at) m.ee.set_word(p.at, p.before);
	if (!pnach.empty()) m.apply_pnach(pnach);
	return m;
}
fs::path Tests::host(std::string_view plugins, const std::vector<std::string> &files) const
{
	fs::path d = temporary_folder();
	fs::copy(dist / "next_to_game", d, fs::copy_options::recursive);
	fs::copy(build / "test/ramplug.ram", d / folder);
	for (auto p : { "testplug", "anyplug", "bigplug", "lateplug", "meetplug" }) fs::copy(build / "test" / (std::string(p) + ".irx"), d / folder);
	fs::copy(build / "test/wrong/template.irx", d / folder / "wrong.irx");
	save(d / folder / "plugins.txt", plugins);
	for (auto &f : files) save(d / f, std::string_view("x"));
	return d;
}
std::vector<GameCall> normal(const std::vector<GameCall> &calls)
{
	std::vector<GameCall> out;
	for (auto c : calls) {
		if (c.name == "load_module" && c.args[0].starts_with("host:irxme")) continue;
		for (auto &a : c.args) {
			std::ranges::replace(a, '\\', '/');
			for (auto from : { "host:./", "host://", "host:/" })
				if (a.starts_with(from)) a = "host:" + a.substr(std::strlen(from));
		}
		// Drop registers the caller never set.
		if (c.name != "load_module" && c.name != "check") c.args.resize(1);
		out.push_back(c);
	}
	return out;
}
std::string text(const std::vector<GameCall> &v) { std::string s; for (auto &c : v) s += "\n       " + c.text(); return s; }
std::function<bool(Machine &)> reboot_after(std::size_t n)
{
	return [n](Machine &m) { if (m.calls.size() < n) return false; m.reboot_iop(); return true; };
}
static bool contains(const std::string &s, std::string_view part) { return s.find(part) != std::string::npos; }

static void general_tests(Tests &t)
{
	const std::vector<std::string> files{ "IRX/SOUND.IRX", "mods/x/IRX/MISSING.IRX" };
	const irxme::Game &g = t.game;
	fs::path d = t.host("# comment\r\n\r\nhostfs.irx -v\r\n", files);
	Machine plain = t.machine(d, "basic", {});
	plain.run();
	const auto P = normal(plain.calls);
	auto simulate = [&](const fs::path &host, std::string_view scenario = "basic") { Machine m = t.machine(host, scenario, t.early); m.run(); return m; };

	Machine m = simulate(d);
	const auto N = normal(m.calls);
	std::vector<std::string> boots;
	for (auto &c : m.calls) if (c.name == "load_module" && c.args[0].starts_with("host:irxme")) boots.push_back(c.args[0]);
	t.expect("loader ran exactly once, from this game's own folder", boots == std::vector{ "host:" + t.folder + "/irxme.irx" }, text(m.calls));
	t.expect("displaced entry instructions still run", m.ee.word(0x300060) == plain.ee.word(0x300060));
	t.expect("memory patches applied", std::ranges::all_of(g.patches, [&](auto &p) { return !p.at || m.ee.word(p.at) == p.after; }));
	auto want = P;
	for (auto &c : want) if (c.name == "load_module" && c.args[0].starts_with("cdrom0") && contains(c.args[0], "SOUND")) c.args[0] = "host:IRX/SOUND.IRX";
	if (g.load_module_hook) t.expect("module replacement", N == want && N != P, text(N));
	t.expect("callee-saved registers kept (128 bit)", std::ranges::count(m.calls, GameCall{ "check", { "kept", "1" } }) == 1);

	m = simulate(t.host("hostfs.irx root=mods/x\n", files));
	want = P;
	for (auto &c : want) if (contains(c.args[0], "MISSING")) c.args[0] = "host:mods/x/IRX/MISSING.IRX";
	if (g.load_module_hook) t.expect("root= looks in another folder", normal(m.calls) == want, text(m.calls));
	m = simulate(t.host("nope.irx\nanyplug.irx\n"));
	t.expect("missing plugin: skipped, the next one loads", normal(m.calls) == P && contains(m.log, "load failed") && contains(m.log, "[any] works"), m.log);
	m = simulate(t.host("wrong.irx\nanyplug.irx\n"));
	t.expect("plugin for another game is refused",
		normal(m.calls) == P && contains(m.log, "wrong.irx: not loaded, it was built for") && !contains(m.log, "[template]") && contains(m.log, "[any] works"), m.log);

	{
		Machine dirty = t.machine(t.host("anyplug.irx\n"), "basic", t.early);
		dirty.leftovers = true;
		dirty.run();
		t.expect("the core starts with leftovers in its variables", normal(dirty.calls) == P && contains(dirty.log, "[any] works") && contains(dirty.log, "cleared leftovers"), dirty.log);
	}

	d = t.host("anyplug.irx\n");
	m = simulate(t.host("bigplug.irx\nanyplug.irx\n"));
	t.expect("plugin that takes the game's IOP memory is refused, the next one loads", contains(m.log, "bigplug.irx: not loaded, it needs") && !contains(m.log, "[big]") && contains(m.log, "[any]"), m.log);
	if (g.late_load == 0x00312000) {                      // the scenario calls it
		m = simulate(t.host("lateplug.irx one two\nanyplug.irx\nlateplug.irx\n"), "late");
		const auto one = normal(m.calls);
		std::size_t at = 0;
		bool order = true;
		for (std::string_view s : { "lateplug.irx: waits for", "[any] works", "lateplug.irx: not loaded, it needs", "[late] starts with 3: one two", "lateplug.irx: loaded", "[late] on_loaded" })
			order = order && (at = m.log.find(s, at)) != m.log.npos;
		t.expect("plugin that doesn't fit is loaded after the game's drivers, a second one is refused", order && m.log.find("[late] starts") == m.log.rfind("[late] starts"), m.log);
		m = simulate(t.host("anyplug.irx\n"), "late");
		t.expect("the game does the same without it", normal(m.calls) == one && contains(m.log, "[any] works"), text(m.calls) + text(one));
	}
	auto other = std::ranges::find_if(all_games, [&](auto &e) { return &e.game != &g && fs::exists(folders(e).build / "irxme.irx"); });
	if (other != all_games.end()) {
		fs::copy_file(folders(*other).build / "irxme.irx", d / t.folder / "irxme.irx", fs::copy_options::overwrite_existing);
		m = simulate(d);
		t.expect("core of another game: refuses, game runs unmodified", normal(m.calls) == P && contains(m.log, "wrong game") && !contains(m.log, "[any]"), m.log);
	} else say("SKIP core of another game (build every game first)");
	fs::remove(d / t.folder / "irxme.irx");
	m = simulate(d);
	t.expect("missing core (host fs off): game runs unmodified", normal(m.calls) == P);

	// The SDK's own functions
	m = simulate(t.host("testplug.irx one two"), "sdk");
	std::map<std::string, std::string> checks;
	for (auto &c : m.calls) if (c.name == "check") checks[c.args[0]] = c.args[1];
	const std::map<std::string, std::string> expected{ { "sum9", "385" }, { "sum9again", "145" }, { "pickf", std::to_string(0x41000000) }, { "nested", "40" }, { "mid", "101" }, { "changed", "0" },
		{ "skip", std::to_string(0x1234) }, { "kept", "1" }, { "native", std::to_string(0x7777) }, { "thread", "1" }, { "frames", "1" },
		{ "frames after data in $sp", "1" }, { "frames on a stack of the game's own", "1" } };
	if (g.code_loader) {
		const std::map<std::string, std::string> code{ { "code0", "1090" }, { "swap", "1" }, { "code1", "1091" }, { "code2", "1092" }, { "changes", "4" } };
		t.expect("hooks follow code that the game replaces", std::ranges::all_of(code, [&](auto &e) { return checks.contains(e.first) && checks.at(e.first) == e.second; }), m.log + text(m.calls));
	}
	bool all = std::ranges::all_of(expected, [&](auto &e) { return checks.contains(e.first) && checks.at(e.first) == e.second; });
	t.expect("SDK self-test: memory, alloc, call, hooks, threads, frames, data in $sp", all && !contains(m.log, "FAIL") && contains(m.log, "late:"), m.log + text(m.calls));
	std::smatch s;
	for (std::string rest = m.log; std::regex_search(rest, s, std::regex(R"(\w+: \d+ checks, \d+ bad)")); rest = s.suffix()) say("     {}", s[0].str());
	t.expect("skipped hooks are reported", contains(m.log, "hooked calls ran without the mods' code"), m.log);
	std::string where;
	for (u32 a : m.ee.unaligned) where += std::format(" {:08X}", a);
	t.expect("stack always 16-byte aligned, also in plugins' C++ code", m.ee.unaligned.empty(), where);
	t.expect("native hook reached original with changed argument", std::ranges::any_of(m.calls, [](auto &c) { return c.name == "tb" && c.args[0] == "43"; }));
	t.expect("nested callback saw inner function", std::ranges::any_of(m.calls, [](auto &c) { return c.name == "inner" && c.args[0] == "in-nested"; }));
	// Plugins in main RAM
	auto ram = [&](const Machine &x, int plugins) {
		int good = 0;
		for (std::size_t i = 0; (i = x.log.find("[ram] start: 10 checks, 0 bad", i)) != std::string::npos; i++) good++;
		std::map<std::string, std::string> got;
		for (auto &c : x.calls) if (c.name == "check") got[c.args[0]] = c.args[1];
		auto hooked = std::ranges::find_if(x.calls, [](auto &c) { return c.name == "ta"; });
		bool ok = good == plugins && !contains(x.log, "FAIL") && got["end"] == "1" && contains(x.log, "[ram] frames run") && contains(x.log, "[ram] files: 0 wrong") &&
			hooked != x.calls.end() && hooked->args[0] == std::to_string(1 + 500 * plugins);
		if (g.code_loader) for (int i = 0; i < 3; i++) ok = ok && got["code" + std::to_string(i)] == std::to_string(5 + 2000 * plugins + i + 0x55);
		return ok;
	};
	const std::string ramplug = "ramplug.ram 42 -7 x\n";
	m = simulate(t.host(ramplug), "ram");
	t.expect("plugin in main RAM: data, code, patches, hooks, frames, new code", ram(m, 1) && contains(m.log, "[ram] text -12 12 beef 0000beef z%    34\n"), m.log + text(m.calls));
	t.expect("its stack is always aligned too", m.ee.unaligned.empty());
	m = simulate(t.host("template.irx\n" + ramplug + "anyplug.irx\n" + ramplug), "ram");
	t.expect("the same one twice, next to others", ram(m, 2), m.log + text(m.calls));
	bool met = true;
	for (bool first : { false, true }) {
		m = simulate(t.host(first ? "meetplug.irx\n" + ramplug : ramplug + "meetplug.irx\n"), "ram");
		met = met && ram(m, 1) && contains(m.log, "[meet] sees 12") && contains(m.log, "[ram] sees 5");
	}
	t.expect("an .irx and a plugin in main RAM find each other, in any order", met, m.log);
	const Machine alone = simulate(t.host("meetplug.irx\n"), "ram");
	m = simulate(t.host(ramplug), "ram");
	t.expect("and notice if the other isn't there", contains(alone.log, "[meet] sees -1") && contains(m.log, "[ram] sees -1"), alone.log + m.log);
	d = t.host(ramplug + "anyplug.irx\n");
	const fs::path file = d / t.folder / "ramplug.ram";
	const Bytes good = load(file);
	int refused = 0;
	for (std::size_t n : { std::size_t{0}, std::size_t{50}, std::size_t{500}, good.size() / 2, good.size() - 8 }) {
		save(file, std::span(good).first(n));
		m = simulate(d);
		refused += contains(m.log, "ramplug.ram: not loaded, the file is damaged") && contains(m.log, "[any]") && normal(m.calls) == P;
	}
	t.expect("a damaged one is refused, the next one loads", refused == 5, std::to_string(refused));
	Bytes foreign = good;
	std::memcpy(&foreign[8], "elsewhere", 10);
	save(file, foreign);
	m = simulate(d);
	t.expect("one for another game is refused", contains(m.log, "ramplug.ram: not loaded, it was built for another game") && normal(m.calls) == P, m.log);
	std::string bad;
	for (unsigned seed = 0; seed < 20; seed++) {
		m = t.machine(t.host("testplug.irx one two"), "sdk", t.early);
		std::mt19937 random(seed);
		bool dropping = false;
		u64 until = 0;
		m.ee.lossy = [&] {
			if (m.ee.count >= until) { dropping = !dropping; until = m.ee.count + 200 + random() % (dropping ? 5800 : 29800); }
			return dropping;
		};
		try { m.run(); } catch (Error &e) { bad += std::format("\n     seed {}: {}", seed, e.what()); continue; }
		if (contains(m.log, "FAIL") || !contains(m.log, "late:")) bad += std::format("\n     seed {}", seed);
	}
	t.expect("survives dropped EE->IOP writes (module loading in PCSX2)", bad.empty(), bad);

	m = simulate(t.host("hostfs.irx\ntemplate.irx\nee_payload.irx\n", files));
	t.expect("hostfs + template + ee_payload on the same function", normal(m.calls) == N && contains(m.log, "[template] 4 argument bytes") && contains(m.log, g.name), m.log);
	m = t.machine(t.host("hostfs.irx\n", files), "basic", t.early);
	m.run(60'000'000, reboot_after(8));
	m.run();
	t.expect("IOP reboot: game carries on without mods", m.calls.back().args[0] == "end", text(m.calls));
}

bool run_tests(const Entry &e, const std::optional<fs::path> &reference, bool verbose)
{
	say("\n=== {}", e.game.name);
	Tests t(e, reference, verbose);
	general_tests(t);
	e.checks(t);
	if (t.failed) say("\n{}: {} FAILED", e.game.id, t.failed); else say("\n{}: all passed", e.game.id);
	return !t.failed;
}

// Descriptions that would build something broken must be refused.
bool test_descriptions()
{
	// The WAD packer: anything has to come back as it was
	bool packed = true;
	std::mt19937 random(1);
	for (int n : { 0, 1, 3, 4, 17, 18, 19, 273, 274, 8190, 20000, 70000 })
		for (int spread : { 1, 4, 256 }) {
			Bytes b(n);
			for (int i = 0; i < n; i++) b[i] = i % 700 > 350 && i > 900 ? b[i - 900] : static_cast<u8>(random() % spread);
			packed = packed && wad_unpack(wad_pack(b)) == b;
		}
	say("{} WAD packing and unpacking", packed ? "PASS" : "FAIL");
	if (!packed) return false;

	const irxme::Game good = all_games.front().game;
	bool ok = !irxme::problem(good);
	auto refuse = [&](std::string_view what, auto change) {
		irxme::Game g = good;
		change(g);
		const char *p = irxme::problem(g);
		say("{} refused: {}{}", p ? "PASS" : "FAIL", what, p ? std::string(" (") + p + ")" : "");
		ok &= p != nullptr;
	};
	refuse("jump in the entry code", [](auto &g) { g.entry_code[1] = 0x0C064E60; });
	refuse("odd address", [](auto &g) { g.entry += 2; });
	refuse("window too small", [](auto &g) { g.memory_end = g.memory_start + 0x1F000; });
	refuse("window outside RAM", [](auto &g) { g.memory_end = 0x02100000; });
	refuse("bad id", [](auto &g) { g.id = "P3 FES"; });
	refuse("code_start without an end", [](auto &g) { g.code_loader = 0x00200000; g.code_start = 0x00300000; g.code_end = 0; });
	refuse("missing load_module", [](auto &g) { g.load_module = 0; });
	refuse("trigger on the entry", [](auto &g) { g.trigger = g.entry + 4; });
	refuse("Neutrino hook that isn't a jal", [](auto &g) { g.neutrino.hook_code = 0x27BDFFF0; });

	const std::string head = "\t.ent\tf\nf:\n\t.frame\t$sp,24,$31\t\t# vars= 0, regs= 1/0, args= 0, gp= 0\n\taddiu\t$sp,$sp,-24\n", tail = "\taddiu\t$sp,$sp,24\n\t.end\tf\n";
	auto stops = [&](std::string_view what, const std::string &body) {
		bool stopped = false;
		try { align_stack(body, "test"); } catch (Error &) { stopped = true; }
		say("{} stack alignment stops at {}", stopped ? "PASS" : "FAIL", what);
		ok &= stopped;
	};
	stops("a variable-length array", "\t.ent\tf\nf:\n\t.frame\t$fp,24,$31\t\t# vars= 0, regs= 1/0, args= 0, gp= 0\n\t.end\tf\n");
	stops("inline assembly that uses $sp", head + "#APP\n\tsw\t$4,0($sp)\n#NO_APP\n" + tail);
	stops("an instruction it doesn't know", head + "\tmult\t$sp,$4\n" + tail);
	return ok;
}
