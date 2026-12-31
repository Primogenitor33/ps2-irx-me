// irxme - builds, tests and packages everything. Compile it once:
//     g++ -std=c++23 -O2 -Iinclude -Igames -o irxme tools/*.cpp games/games.cpp
// Afterwards it rebuilds itself when its own source changes.
#include "tool.hpp"
#include <algorithm>
#include <cstdlib>
#ifndef _WIN32
#include <unistd.h>
#endif

static fs::path executable;
fs::path root() { return executable.parent_path(); }

const Entry &find_game(std::string_view id)
{
	for (auto &e : all_games) if (id == e.game.id) return e;
	std::string known;
	for (auto &e : all_games) known += std::string(" ") + e.game.id;
	fail("there is no game \"{}\". Known:{}", id, known);
}
static std::vector<const Entry *> chosen(std::span<const std::string> a)
{
	std::vector<const Entry *> v;
	for (auto &x : a) if (!x.starts_with("-")) v.push_back(&find_game(x));
	if (v.empty()) for (auto &e : all_games) v.push_back(&e);
	return v;
}

static void rebuild_if_outdated([[maybe_unused]] char **argv)
{
#ifndef _WIN32                                             // there, only the package of "irxme compiler" is supported
	auto built = fs::last_write_time(executable);
	std::vector<std::string> sources;
	bool outdated = false;
	auto look = [&](const fs::path &folder, bool compile) {
		for (auto &f : fs::recursive_directory_iterator(folder)) {
			auto x = f.path().extension();
			if (!f.is_regular_file() || (x != ".cpp" && x != ".hpp")) continue;
			outdated |= f.last_write_time() > built;
			if (compile && x == ".cpp") sources.push_back(f.path().string());
		}
	};
	look(root() / "tools", true);
	look(root() / "include/irxme", false);
	for (auto &d : fs::directory_iterator(root() / "games")) if (d.is_directory()) {
		outdated |= fs::last_write_time(d.path() / "game.hpp") > built;
		look(d.path() / "test", false);
	}
	outdated |= fs::last_write_time(root() / "games/games.cpp") > built || fs::last_write_time(root() / "test/stand_ins.hpp") > built;
	if (!outdated || std::getenv("IRXME_REBUILT")) return;
	say("irxme: rebuilding myself...");
	const char *compiler = std::getenv("CXX");
	std::vector<std::string> c{ compiler ? compiler : "g++", "-std=c++23", "-O2", "-I" + (root() / "include").string(), "-I" + (root() / "games").string(), "-o", executable.string() + ".new" };
	c.insert(c.end(), sources.begin(), sources.end());
	c.push_back((root() / "games/games.cpp").string());
	run(c);
	fs::rename(executable.string() + ".new", executable);
	setenv("IRXME_REBUILT", "1", 1);
	execv(executable.c_str(), argv);
#endif
}

// The package of "irxme compiler" brings its own.
static void use_own_compiler()
{
	const fs::path c = root() / "compiler";
#ifdef _WIN32
	const char separator = ';';                             // Windows looks for DLLs in PATH, too
#else
	const char separator = ':';
	set_environment("LD_LIBRARY_PATH", (c / "lib").string());
#endif
	std::string path;
	for (auto d : { "ee/bin", "iop/bin", "ps2sdk/bin", "lib" }) path += (c / d).make_preferred().string() + separator;
	set_environment("PATH", path + environment("PATH").value_or("/usr/bin:/bin"));
	set_environment("PS2DEV", c.string());
	set_environment("PS2SDK", (c / "ps2sdk").string());
}

static std::string version_text()
{
	std::string version = load_text(root() / "VERSION");
	return version.erase(version.find_last_not_of(" \r\n") + 1);
}
// The download for PCSX2, with every game. The one for real consoles is made by make_console().
static void release()
{
	std::string version = version_text();
	fs::path out = root() / "release", w = temporary_folder();
	fs::remove_all(out);
	fs::create_directories(out);
	fs::create_directories(w / "games");
	for (auto &e : all_games) {
		if (!e.real()) continue;
		fs::path dist = folders(e).dist;
		std::string id = e.game.id;
		fs::copy(dist / "patches", w / "patches", fs::copy_options::recursive);
		fs::path h = w / "next_to_game/irxme" / id;
		fs::create_directories(h);
		fs::copy(dist / "next_to_game/irxme" / id / "irxme.irx", h);
		// The general hostfs replaces modules by name, which not every game has.
		bool files = e.game.load_module_hook || fs::exists(root() / "games" / id / "plugins/hostfs");
		if (files) fs::copy(dist / "next_to_game/irxme" / id / "hostfs.irx", h);
		save(h / "plugins.txt", std::string("# One plugin per line: file [args]\r\n") + (files ? "hostfs.irx\r\n" : ""));
		if (fs::path r = root() / "games" / id / "README.md"; fs::exists(r)) fs::copy(r, w / "games" / (id + ".md"));
	}
	for (auto f : { "docs/INSTALL.md", "CHANGELOG.md", "LICENSE" }) fs::copy(root() / f, w);
	fs::path zip = out / std::format("ps2-irx-me-{}-pcsx2.zip", version);
	fs::current_path(w);
	run({ "zip", "-qr", zip.string(), "." });
	fs::current_path(root());
	say("{}", zip.string());
}

static int command(const std::vector<std::string> &a)
{
	auto option = [&](std::string_view name) -> std::optional<std::string> {
		auto i = std::ranges::find(a, name);
		if (i == a.end()) return {};
		if (i + 1 == a.end()) fail("{} needs a value", name);
		return *(i + 1);
	};
	auto rest = std::span(a).subspan(a.empty() ? 0 : 1);
	const std::string what = a.empty() ? "" : a[0];
	if (what == "build") {
		for (auto *e : chosen(rest)) { build_game(*e); say("built dist/{}", e->game.id); }
	} else if (what == "test") {
		std::vector<std::string> names;
		for (std::size_t i = 1; i < a.size(); i++) { if (a[i] == "--reference") i++; else names.push_back(a[i]); }
		for (auto &e : all_games) build_game(e);          // some tests mix up two games on purpose
		bool ok = test_descriptions() & test_vfs();
		for (auto *e : chosen(names)) {
			build_tests(*e);
			std::optional<fs::path> reference;
			if (auto r = option("--reference")) reference = *r;
			ok &= run_tests(*e, reference, std::ranges::contains(a, "-v"));
		}
		return ok ? 0 : 1;
	} else if (what == "plugin" && a.size() >= 2) {
		const Entry &e = find_game(option("--game").value_or(all_games.front().game.id));
		fs::path source = a[1], out = option("--out").value_or((source / "build" / e.game.id).string());
		say("{}", build_plugin(e, source, out).string());
	} else if (what == "check" && a.size() == 3) return check_game(find_game(a[1]).game, a[2]) ? 0 : 1;
	else if (what == "disc") return disc_command(rest);
	else if (what == "vfs") return vfs_command(rest);
	else if (what == "stand-in" && a.size() == 2) build_stand_in(find_game(a[1]));
	else if (what == "release") { if (int r = command({ "test" })) return r; release(); }
	else if (what == "console") {
		auto neutrino = option("--neutrino");
		if (!neutrino) fail("irxme console --neutrino FOLDER [--mods FOLDER] [--test]");
		make_console(fs::absolute(*neutrino), option("--mods"), version_text(), std::ranges::contains(a, "--test"));
	}
	else if (what == "compiler") {
		std::optional<fs::path> windows, dlls;
		if (auto o = option("--windows")) windows = fs::absolute(*o);
		if (auto o = option("--dlls")) dlls = fs::absolute(*o);
		make_compiler(version_text(), windows, dlls);
	}
	else if (what == "clean") { for (auto d : { "build", "dist", "release" }) fs::remove_all(root() / d); }
	else {
		say("irxme build [GAME]                       everything for one game, or for all, into dist/\n"
		    "irxme test [GAME] [-v] [--reference PNACH]  build and run the tests\n"
		    "irxme plugin FOLDER [--game GAME] [--out FOLDER]  build one plugin\n"
		    "irxme check GAME ELF                     compare a game description with the executable\n"
		    "irxme disc ...                           files on your disc image and in PAK archives\n"
		    "irxme vfs ...                            the file a real console writes into\n"
		    "irxme stand-in GAME                      test programs for PCSX2\n"
		    "irxme console --neutrino FOLDER [--mods FOLDER] [--test]  the package for a real console\n"
		    "irxme compiler [--windows PS2DEV --dlls FOLDER]  a small package that only compiles plugins, for mod managers\n"
		    "irxme release                            test everything, then write the download for PCSX2 into release/\n"
		    "irxme clean");
		return what.empty() ? 0 : 2;
	}
	return 0;
}

int main(int argc, char **argv)
{
	try {
		executable = own_program(argv[0]);
		if (!fs::exists(root() / "include/irxme.hpp")) fail("keep the irxme program in the repository's main folder");
		const std::vector<std::string> a = arguments(argc, argv);
		if (!fs::exists(root() / "compiler")) { rebuild_if_outdated(argv); return command(a); }
		use_own_compiler();
		if (a.size() >= 2 && a[0] == "plugin") return command(a);
		say("irxme plugin FOLDER [--game GAME] [--out FOLDER]  build one plugin");
		return a.empty() ? 0 : 2;
	} catch (std::exception &e) {
		std::cerr << "irxme: " << e.what() << '\n';
		return 1;
	}
}
