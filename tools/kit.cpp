// "irxme kit": everything for a first test on a real console, ready to copy to a drive.
#include "tool.hpp"
#include <algorithm>
#include <regex>

static void copy_all(const fs::path &from, const fs::path &to)
{
	fs::create_directories(to);
	fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
}
static std::string replace(std::string s, std::string_view a, std::string_view b)
{
	std::size_t i = s.find(a);
	if (i == s.npos) fail("kit: \"{}\" not found in the Neutrino configuration", a);
	return s.replace(i, a.size(), b);
}
static std::string readme(const std::string &id)        // the text block of the document
{
	std::string s = load_text(root() / "hwtest" / ("INSTRUCTIONS-" + id + ".md"));
	s = s.substr(s.find("```text\n") + 8);
	return std::regex_replace(s.substr(0, s.rfind("```")), std::regex("\n"), "\r\n");
}
void make_kit(const Entry &e, const fs::path &neutrino, const std::optional<std::string> &mods, const std::string &version)
{
	const irxme::Game &g = e.game;
	auto [build, dist] = folders(e);
	fs::path source = root() / "hwtest/test", instructions = root() / "hwtest" / std::format("INSTRUCTIONS-{}.md", g.id), next = dist / "next_to_game/irxme" / g.id;
	if (!g.has_neutrino() || !fs::exists(instructions)) fail("{} has no Neutrino description or no {}", g.id, instructions.string());
	if (!fs::exists(neutrino / "neutrino.elf") || !fs::exists(neutrino / "config/system.toml")) fail("{} is not an unpacked Neutrino release", neutrino.string());
	const fs::path test = build_plugin(e, source, build / "hwtest");
	// Kits for several games can share a drive.
	const bool first = g.crc == 0x94A82AAA;
	const std::string folder = first ? "irxme-test" : std::string("irxme-") + g.id, iso = first ? "game" : g.id;
	fs::path w = temporary_folder(), app = w / "drive" / folder, n = app / "neutrino", data = w / "drive/mods/irxme-test", own = w / "drive/mods" / g.id;

	for (auto d : { "config", "modules" }) copy_all(neutrino / d, n / d);
	for (auto f : { "neutrino.elf", "version.txt", "README.md" }) if (fs::exists(neutrino / f)) fs::copy(neutrino / f, n);
	copy_all(dist / "neutrino", n);
	fs::copy(test, n / "modules/irxme-hwtest.irx");
	std::string config = load_text(dist / "neutrino/config" / std::format("irxme-{}.toml", g.id));
	config = replace(config, std::format("root=/mods/{}", g.id), "root=/mods/irxme-test");
	config = replace(config, "name = \"PS2-IRX-ME", "name = \"Hardware test of PS2-IRX-ME");
	save(n / "config/irxme-test.toml", config + "\n[[module]]\nfile = \"irxme-hwtest.irx\"\nload_order = 33  # after the core\nargs = [\"wait=20\"]   # seconds the result stays on screen\nenv = [\"EE\"]\n");
	save(n / "config/irxme-test-disc.toml", make_neutrino_disc("irxme-test"));
	std::string example;                                    // a replaced file for the log to look for
	if (mods) {
		std::vector<std::string> all;
		for (auto &f : fs::recursive_directory_iterator(*mods))
			if (std::string r = fs::relative(f, *mods).generic_string(); f.is_regular_file() && !r.starts_with("irxme/") && r.find(' ') == r.npos) all.push_back(r);
		auto rank = [](const std::string &f) { return std::make_pair(!f.ends_with("FIELD.BF"), f); };
		std::sort(all.begin(), all.end(), [&](auto &a, auto &b) { return rank(a) < rank(b); });
		if (!all.empty()) example = ", \"file=" + all[0] + "\"";
	}
	save(n / "config/irxme-log.toml", load_text(dist / "neutrino/config" / std::format("irxme-{}.toml", g.id)) + "\n[[module]]\nfile = \"irxme-hwtest.irx\"\nload_order = 33  # after the core\nargs = [\"wait=20\", \"log\"" + example + "]\nenv = [\"EE\"]\n");
	save(n / "config/irxme-log-disc.toml", make_neutrino_disc("irxme-log"));

	fs::create_directories(app);
	Bytes program = load(neutrino / "neutrino.elf");
	u32 sum = 0;
	for (auto b : program) sum = std::rotl(sum, 5) ^ static_cast<unsigned char>(b);
	run({ "mips64r5900el-ps2-elf-g++", "-std=c++23", "-O2", "-G0", "-D_EE", std::format("-DNEUTRINO_SIZE={}", program.size()), std::format("-DNEUTRINO_SUM={}u", sum), "-fno-exceptions", "-fno-rtti", "-I" + (fs::path(getenv("PS2SDK")) / "ee/include").string(),
	      "-I" + (fs::path(getenv("PS2SDK")) / "common/include").string(), "-T" + (fs::path(getenv("PS2SDK")) / "ee/startup/linkfile").string(),
	      "-L" + (fs::path(getenv("PS2SDK")) / "ee/lib").string(), "-Wl,-zmax-page-size=128", "-s", (root() / "hwtest/start/start.cpp").string(),
	      "-o", (build / "start.elf").string(), "-lpatches", "-ldebug" });
	std::string title = g.name;                             // without the region, and what a regex would replace
	title = title.substr(title.find(": ") == title.npos ? 0 : title.find(": ") + 2, title.rfind(" (") - (title.find(": ") == title.npos ? 0 : title.find(": ") + 2));
	title = std::regex_replace(title, std::regex("&"), "$&");
	struct Step { const char *name, *what, *options; };
	const Step steps[] = {
		{ "1-game-only", "The game from the ISO, without any mods.", "-bsd=usb\n-dvd=mass:GAME.iso\n" },
		{ "2-self-test", "The game from the ISO, with the self-test.", "-bsd=usb\n-dvd=mass:GAME.iso\n-cfg=irxme-test\n" },
		{ "3-mods", "The game from the ISO, with the mods in the folder mods/ID.", "-bsd=usb\n-dvd=mass:GAME.iso\n-cfg=irxme-ID\n" },
		{ "4-disc-self-test", "The game from its disc, with the self-test.", "-bsd=usb\n-cfg=irxme-test-disc\n" },
		{ "5-disc-mods", "The game from its disc, with the mods in the folder mods/ID.", "-bsd=usb\n-cfg=irxme-ID-disc\n" },
		{ "6-mods-log", "Like 3-mods, but first shows on the TV how loading the mods went.", "-bsd=usb\n-dvd=mass:GAME.iso\n-cfg=irxme-log\n" },
		{ "7-disc-mods-log", "The same with the game's disc.", "-bsd=usb\n-cfg=irxme-log-disc\n" },
		{ "8-hdd-mods-log", "Game and mods from the PS2's hard disk, with the log. The mods folder goes to any normal\n# partition of the disk, such as +OPL or __common. After hdl: comes the game's title exactly as\n# it was installed, or the name of its partition. Change it here if yours is different.",
		  "-bsd=ata\n-bsdfs=hdl\n-dvd=hdl:TITLE\n-cfg=irxme-log\n" },
		{ "9-hdd-mods", "The same without the log.", "-bsd=ata\n-bsdfs=hdl\n-dvd=hdl:TITLE\n-cfg=irxme-ID\n" },
		{ "10-disc-hdd-mods-log", "The game from its disc, the mods from the PS2's hard disk, with the log.", "-bsd=ata\n-cfg=irxme-log-disc\n" },
	};
	for (auto &s : steps) {
		auto fill = [&](std::string t) { return std::regex_replace(std::regex_replace(std::regex_replace(t, std::regex("ID"), g.id), std::regex("GAME"), iso), std::regex("TITLE"), title); };
		fs::copy(build / "start.elf", app / (std::string(s.name) + ".elf"));
		save(app / (std::string(s.name) + ".txt"), std::regex_replace(fill(std::string("# ") + s.what + "\n" + s.options), std::regex("\n"), "\r\n"));
	}

	const std::string_view small = "IRXME-KIT test file, please don't change it\r\n";
	save(data / "test/small.txt", small);
	save(data / "test/Folder one/Folder two/A long file name.txt", small);
	Bytes large(1024 * 1024);                               // the plugin knows this pattern too
	for (u32 i = 0; i < large.size() / 4; i++) { u32 v = i * 0x9E3779B1u ^ i >> 7; std::memcpy(&large[i * 4], &v, 4); }
	save(data / "test/large.bin", large);
	save(data / "irxme" / g.id / "plugins.txt", std::string_view("# The self-test is not loaded from here, but by Neutrino.\r\n"));

	fs::create_directories(own / "irxme" / g.id);
	save(own / "irxme" / g.id / "plugins.txt", std::string_view("# One plugin per line: file [args]\r\nhostfs.irx\r\n"));
	if (mods) copy_all(*mods, own);
	fs::copy(next / "hostfs.irx", own / "irxme" / g.id, fs::copy_options::overwrite_existing);
	fs::remove(own / "irxme" / g.id / "irxme.irx");          // Neutrino loads the core from its own folder

	fs::create_directories(w / "licences");
	fs::copy(root() / "LICENSE", w / "licences/PS2-IRX-ME.txt");
	if (!fs::exists(neutrino / "LICENSE")) fail("put Neutrino's LICENSE file into {}", neutrino.string());
	fs::copy(neutrino / "LICENSE", w / "licences/Neutrino.txt");
	save(w / "README.txt", readme(g.id));
	fs::create_directories(root() / "release");
	fs::path zip = root() / "release" / std::format("ps2-irx-me-{}-{}-hardware-test.zip", version, g.id);
	fs::remove(zip);
	fs::current_path(w);
	run({ "zip", "-qr", zip.string(), "." });
	fs::current_path(root());
	say("{}", zip.string());
}
