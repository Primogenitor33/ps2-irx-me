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
		games += std::format("{}{{\"{}\",\"{}\",\"{}\",\"{}\"}}", games.empty() ? "" : ",", g.id, title(g), g.neutrino.elf, small_drives(g));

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
	      (root() / "console/start/start.cpp").string(), "--embed-dir=" + (sdk / "iop/irx").string(), "--embed-dir=" + (build / "start").string(), "-o", (app / "irxme.elf").string(), "-lpatches", "-ldebug", "-lpad", "-lfileXio" });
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

// "irxme compiler": this tool and the few parts of the PS2 compiler that plugins need, for programs that build plugins themselves.
// Unpacked anywhere, "irxme plugin" works at once: no installation, no settings. See use_own_compiler() in main.cpp.
// For Windows it is made on Linux too: `windows` is ps2dev's download for it, unpacked, and `dlls` a folder with bin/ and
// share/licenses/ from MSYS2's mingw32 packages, because the DLLs aren't in that download.
void make_compiler(const std::string &version, const std::optional<fs::path> &windows, const std::optional<fs::path> &dlls)
{
	if (windows.has_value() != dlls.has_value()) fail("--windows and --dlls belong together");
	const auto ps2dev = environment("PS2DEV"), ps2sdk = environment("PS2SDK");
	if (!ps2dev || !ps2sdk) fail("Set PS2DEV and PS2SDK first, see docs/TOOLCHAIN.md");
	const fs::path from = windows ? *windows : fs::path(*ps2dev), sdk = *ps2sdk;      // one SDK for all: ps2dev's downloads can differ in version
	const std::string exe = windows ? ".exe" : "";
	const std::string name = "ps2-irx-me-compiler";
	fs::path t = temporary_folder(), w = t / name, c = w / "compiler";
	auto take = [](const fs::path &a, const fs::path &b) {
		fs::create_directories(b.parent_path());
		if (fs::is_directory(a)) copy_all(a, b); else fs::copy_file(a, b, fs::copy_options::overwrite_existing);
	};
	auto only = [](const fs::path &folder) {                // the one folder in it, named after GCC's version
		for (auto &d : fs::directory_iterator(folder)) if (d.is_directory()) return d.path().filename();
		fail("{} is empty", folder.string());
	};
	std::string libraries;
	for (auto [side, target] : { std::pair{ "ee", "mips64r5900el-ps2-elf" }, std::pair{ "iop", "mipsel-none-elf" } }) {
		const fs::path a = from / side, b = c / side, gcc = fs::path("gcc") / target / only(a / "lib/gcc" / target);
		for (auto program : { "g++", "gcc", "ld", "strip" }) take(a / "bin" / (std::string(target) + "-" + program + exe), b / "bin" / (std::string(target) + "-" + program + exe));
		for (auto program : { "as", "ld" }) take(a / target / "bin" / (program + exe), b / target / "bin" / (program + exe));
		for (auto file : { "cc1plus" + exe, "collect2" + exe, std::string(windows ? "liblto_plugin.dll" : "liblto_plugin.so") }) take(a / "libexec" / gcc / file, b / "libexec" / gcc / file);
		take(a / "lib" / gcc / "include", b / "lib" / gcc / "include");
		if (fs::exists(a / target / "include")) take(a / target / "include", b / target / "include");
		if (!windows) libraries += run({ "ldd", (a / "libexec" / gcc / "cc1plus").string() });
	}
	for (auto part : { "iop/include", "iop/startup/linkfile", "common/include" }) take(sdk / part, c / "ps2sdk" / part);
	take(windows ? *windows / "ps2sdk/bin/srxfixup.exe" : sdk / "bin/iopfixup", c / "ps2sdk/bin" / ("iopfixup" + exe));      // the same program
	if (windows) {
		for (auto dll : { "libgcc_s_dw2-1", "libgmp-10", "libiconv-2", "libisl-23", "libmpc-3", "libmpfr-6", "libwinpthread-1", "libzstd" })
			take(*dlls / "bin" / (std::string(dll) + ".dll"), c / "lib" / (std::string(dll) + ".dll"));
		take(*dlls / "share/licenses", c / "licenses");
	}
	const std::regex library(R"((lib(?:gmp|mpfr|mpc)\.so\S*) => (\S+))");      // the compiler's own, not every system has them
	for (std::sregex_iterator i(libraries.begin(), libraries.end(), library), end; i != end; ++i) take((*i)[2].str(), c / "lib" / (*i)[1].str());

	std::vector<std::string> build{ windows ? "x86_64-w64-mingw32-g++-posix" : "g++", "-std=c++23", "-O2", "-static", "-s", "-I" + (root() / "include").string(), "-I" + (root() / "games").string(), "-o", (w / ("irxme" + exe)).string() };
	for (auto &f : fs::directory_iterator(root() / "tools")) if (f.path().extension() == ".cpp") build.push_back(f.path().string());
	build.push_back((root() / "games/games.cpp").string());
	if (windows) build.push_back("-lstdc++exp");
	run(build);
	for (auto d : { "include", "lib" }) take(root() / d, w / d);
	for (auto &e : all_games) if (e.real())
		for (auto &f : fs::directory_iterator(root() / "games" / e.game.id)) if (f.path().extension() == ".hpp") take(f.path(), w / "games" / e.game.id / f.path().filename());
	for (auto f : { "VERSION", "LICENSE" }) take(root() / f, w / f);
	std::string readme = std::format("Compiles plugins for PS2-IRX-ME. 64-bit {}, nothing to install.\n\n"
		"    {} plugin FOLDER --game p3fes --out OUT\n\n"
		"FOLDER has the plugin's source and its name. The last line printed is the finished .irx or .ram.\n"
		"If it fails, the exit code isn't 0 and the compiler's messages are printed.\n\n"
		"compiler/ is a part of https://github.com/ps2dev/ps2dev, unchanged: GCC and Binutils (GPL 3; what they compile isn't\n"
		"affected), PS2SDK (AFL 2.0), and the libraries GMP, MPFR and MPC (LGPL 3). Their source is linked there.\n"
		"{}PS2-IRX-ME: https://github.com/Primogenitor33/ps2-irx-me, licence in LICENSE.\n",
		windows ? "Windows" : "Linux", windows ? "irxme.exe" : "./irxme",
		windows ? "Folder names may only have letters that your Windows language knows, a limit of the compiler.\n"
		          "The DLLs in compiler/lib are from MSYS2, licences in compiler/licenses, source: https://packages.msys2.org\n" : "");
	if (windows) readme = std::regex_replace(readme, std::regex("\n"), "\r\n");
	save(w / "README.txt", readme);

	fs::create_directories(root() / "release");
	fs::path out = root() / "release" / std::format("ps2-irx-me-{}-compiler-{}", version, windows ? "windows.zip" : "linux.tar.xz");
	fs::remove(out);
	if (windows) {
		fs::current_path(t);
		run({ "zip", "-9qr", out.string(), name });
		fs::current_path(root());
	} else {
		set_environment("XZ_OPT", "-9 -T1");                     // both compilers are much alike, so they shrink best together
		run({ "tar", "-C", t.string(), "--sort=name", "--owner=0", "--group=0", "-cJf", out.string(), name });
	}
	fs::remove_all(t);
	say("{}", out.string());
}
