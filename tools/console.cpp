// "irxme console": everything to play with mods on a real console, for all games, ready to copy to a drive.
#include "tool.hpp"
#include <regex>

static void copy_all(const fs::path &from, const fs::path &to)
{
	fs::create_directories(to);
	fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
}
static std::string windows(const std::string &s) { return std::regex_replace(s, std::regex("\n"), "\r\n"); }
static std::string title(const irxme::Game &g)          // as people install it: without the region
{
	std::string t = g.name;
	std::size_t from = t.find(": ");
	from = from == t.npos ? 0 : from + 2;
	return t.substr(from, t.rfind(" (") - from);
}

static bool has_mod_manager(const irxme::Game &g) { return std::string_view(g.id) == "p3fes"; }      // Aemulus

void make_console(const fs::path &neutrino, const std::optional<std::string> &mods, const std::string &version, bool with_test)
{
	if (!fs::exists(neutrino / "neutrino.elf") || !fs::exists(neutrino / "config/system.toml")) fail("{} is not an unpacked Neutrino release", neutrino.string());
	if (!fs::exists(neutrino / "LICENSE")) fail("put Neutrino's LICENSE file into {}", neutrino.string());
	fs::path w = temporary_folder(), app = w, n = app / "neutrino", build;
	for (auto d : { "config", "modules" }) copy_all(neutrino / d, n / d);
	for (auto f : { "neutrino.elf", "version.txt", "README.md" }) if (fs::exists(neutrino / f)) fs::copy(neutrino / f, n);

	make_small_drivers(n);

	std::string games;
	const Entry *any = nullptr;
	for (auto &e : all_games) {
		const irxme::Game &g = e.game;
		if (!e.real() || !g.has_neutrino()) continue;
		any = any ? any : &e;
		build_game(e);
		auto f = folders(e);
		build = f.build;
		copy_all(f.dist / "neutrino", n);
		fs::copy(build_plugin(e, root() / "console/screen", f.build / "console"), n / "modules" / std::format("irxme-screen-{}.irx", g.id));
		games += std::format("{}{{\"{}\",\"{}\",\"{}\",\"{}\",{}}}", games.empty() ? "" : ",", g.id, title(g), g.neutrino.elf, small_drives(g), g.neutrino.accent);

		// Without --mods, only what a mod manager doesn't write, so that nothing of it gets replaced.
		fs::path own = w / "mods" / g.id, plugins = own / "irxme" / g.id;
		if (mods && fs::exists(fs::path(*mods) / g.id)) {
			copy_all(fs::path(*mods) / g.id, own);
			fs::create_directories(plugins);
			fs::copy(f.dist / "next_to_game/irxme" / g.id / "hostfs.irx", plugins, fs::copy_options::overwrite_existing);
			fs::remove(plugins / "irxme.irx");              // Neutrino loads the core from its own folder
		}
		if (!fs::exists(plugins / "plugins.txt") && !has_mod_manager(g)) {      // then nobody else brings these
			fs::create_directories(plugins);
			fs::copy(f.dist / "next_to_game/irxme" / g.id / "hostfs.irx", plugins, fs::copy_options::overwrite_existing);
			save(plugins / "plugins.txt", std::string_view("# The mods of this game, one per line, loaded in this order.\r\nhostfs.irx\r\n"));
		}
	}

	Bytes program = load(neutrino / "neutrino.elf");
	u32 sum = 0;
	for (auto b : program) sum = std::rotl(sum, 5) ^ static_cast<unsigned char>(b);
	build_plugin(*any, root() / "console/start/files", build / "start");
	const fs::path sdk = getenv("PS2SDK");
	run({ "mips64r5900el-ps2-elf-g++", "-std=c++23", "-O2", "-G0", "-D_EE", std::format("-DNEUTRINO_SIZE={}", program.size()), std::format("-DNEUTRINO_SUM={}u", sum), "-DGAMES=" + games, "-fno-exceptions", "-fno-rtti",
	      "-I" + (root() / "include").string(), "-I" + (sdk / "ee/include").string(), "-I" + (sdk / "common/include").string(), "-T" + (sdk / "ee/startup/linkfile").string(), "-L" + (sdk / "ee/lib").string(), "-Wl,-zmax-page-size=128", "-s",
	      (root() / "console/start/start.cpp").string(), "--embed-dir=" + (sdk / "iop/irx").string(), "--embed-dir=" + (build / "start").string(), "-o", (app / "irxme.elf").string(), "-lpatches", "-lpad", "-lfileXio" });
	save(w / "README.txt", windows(load_text(root() / "console/README.txt")));

	if (with_test) {                                        // for "screen = test"
		fs::path data = w / "mods/irxme-test";
		const std::string_view small = "IRXME-KIT test file, please don't change it\r\n";
		for (auto f : { "test/small.txt", "test/Folder one/Folder two/A long file name.txt", "test/change.txt" }) save(data / f, small);
		Bytes large(1024 * 1024);                           // the module knows this pattern too
		for (u32 i = 0; i < large.size() / 4; i++) { u32 v = i * 0x9E3779B1u ^ i >> 7; std::memcpy(&large[i * 4], &v, 4); }
		save(data / "test/large.bin", large);
		make_overlay(data / "overlay.vfs", 1024);
	}

	fs::create_directories(n / "licences");
	fs::copy(root() / "LICENSE", n / "licences/PS2-IRX-ME.txt");
	fs::copy(neutrino / "LICENSE", n / "licences/Neutrino.txt");
	fs::copy(root() / "console/start/look/UBUNTU-FONT-LICENCE.txt", n / "licences/Ubuntu font.txt");
	save(n / "licences/Changes to Neutrino.txt", std::string_view("Neutrino: https://github.com/rickgaiser/neutrino\r\n\r\nIts own files are unchanged. PS2-IRX-ME adds:\r\n"
		"- config/bsd-usb-small.toml and modules/usbd_small.irx: copies that use less memory (tools/savings.cpp)\r\n"
		"- config/irxme-*.toml, modules/irxme*.irx: PS2-IRX-ME itself, https://github.com/Primogenitor33/ps2-irx-me\r\n"));
	fs::create_directories(root() / "release");
	fs::path zip = root() / "release" / std::format("ps2-irx-me-{}-console.zip", version);
	fs::remove(zip);
	fs::current_path(w);
	run({ "zip", "-qr", zip.string(), "." });
	fs::current_path(root());
	say("{}", zip.string());
}
