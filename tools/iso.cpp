// "irxme disc build": a copy of your own disc image with the mods in it. The game's program loads them by itself, so it needs
// neither host: nor Neutrino. Meant for the PS2 emulator of a PS3. Where everything goes is decided in ps3/emulator/layout.hpp, which the
// PS3 launcher uses too.
#include "tool.hpp"
#include "../ps3/emulator/layout.hpp"
#include <algorithm>
#include <fstream>
#include <regex>

using disclayout::SECTOR;
static_assert(disclayout::LOADER_SIZE == irxme::Game::LOADER_SIZE);

// Without a function of the game that loads modules, the loader would be larger than its place.
bool has_disc_loader(const irxme::Game &g) { return g.has_neutrino() && g.load_module; }

static fs::path core_of(const Entry &e)
{
	const fs::path core = folders(e).dist / "next_to_game/irxme" / e.game.id / "irxme.irx";
	if (!fs::exists(core)) fail("run \"irxme build {}\" first", e.game.id);
	return core;
}
// A copy of the mods with the core for them in it.
fs::path with_core(const Entry &e, const fs::path &mods)
{
	const std::string id = e.game.id;
	const fs::path core = core_of(e), work = temporary_folder();
	fs::copy(mods, work, fs::copy_options::recursive);
	fs::create_directories(work / "irxme" / id);
	fs::copy_file(core, work / "irxme" / id / "irxme.irx", fs::copy_options::overwrite_existing);
	return work;
}

// What we add to this game, as built.
static disclayout::Kit kit_of(const Entry &e)
{
	const irxme::Game &g = e.game;
	const fs::path ready = folders(e).dist / "disc";
	if (!has_disc_loader(g)) fail("{} can't load mods from its disc yet", g.id);
	if (!fs::exists(ready / "hddfs.irx")) fail("run \"irxme build {}\" first", g.id);
	disclayout::Kit kit{ g.id, g.neutrino.elf, {}, {}, load(core_of(e)) };
	const std::string pnach = load_text(ready / std::format("{:08X}.IrxLoaderDisc.pnach", g.crc));
	const std::regex line(R"((?:^|\n)patch=\d,EE,([0-9A-Fa-f]{8}),word,([0-9A-Fa-f]{8}))");
	for (std::sregex_iterator i(pnach.begin(), pnach.end(), line), none; i != none; ++i)
		kit.words.emplace_back(static_cast<u32>(std::stoul((*i)[1], nullptr, 16)), static_cast<u32>(std::stoul((*i)[2], nullptr, 16)));
	for (auto [file, name] : { std::pair{ "dev9.irx", "DEV9.IRX;1" }, { "atad.irx", "ATAD.IRX;1" }, { "hddfs.irx", "HDDFS.IRX;1" }, { "discfs.irx", "DISCFS.IRX;1" } })
		kit.drivers.push_back({ name, load(ready / file) });
	return kit;
}
void build_kit(const Entry &e, const fs::path &out) { save(out, kit_of(e).pack()); }

// mods: what would be next to the game for PCSX2, with the folder irxme. only_map: write a disc.map, for mods in irxme/mods on the PS3.
// The PS3 launcher makes its own, this one is for tests.
void build_disc(const Entry &e, const fs::path &image, const fs::path &mods, const fs::path &out, bool only_map)
{
	const disclayout::Kit kit = kit_of(e);
	if (fs::exists(out) && fs::equivalent(image, out)) fail("the new image needs another name");
	std::ifstream in(image, std::ios::binary);
	if (!in) fail("can't open {}", image.string());
	auto read = [&](u32 sector, u32 count, Bytes &b) {
		b.resize(std::size_t{count} * SECTOR);
		in.clear();
		in.seekg(static_cast<std::streamoff>(u64{sector} * SECTOR));
		return static_cast<bool>(in.read(reinterpret_cast<char *>(b.data()), static_cast<std::streamsize>(b.size())));
	};
	std::vector<disclayout::Mod> files;
	for (auto &x : fs::recursive_directory_iterator(mods)) {
		if (x.is_directory()) continue;
		if (x.file_size() > 0xFFFFFFFF) fail("{} is larger than 4 GB", x.path().string());
		files.push_back({ x.path().lexically_relative(mods).generic_string(), static_cast<u32>(x.file_size()) });
	}
	disclayout::Layout l;
	const u64 size = fs::file_size(image);
	if (auto wrong = disclayout::arrange(kit, read, size, files, only_map, l); !wrong.empty()) fail("{}: {}", image.string(), wrong);

	const fs::path unfinished = out.string() + ".part";
	std::ofstream o(unfinished, std::ios::binary);
	auto write = [&](const Bytes &b) { o.write(reinterpret_cast<const char *>(b.data()), static_cast<std::streamsize>(b.size())); };
	if (only_map) {
		Bytes map;
		if (auto wrong = disclayout::make_map(l, size, kit.id, "", map); !wrong.empty()) { o.close(); fs::remove(unfinished); fail("{}", wrong); }
		write(map);
	} else {
		in.clear(); in.seekg(0);
		Bytes piece(8 << 20);
		for (u64 left = u64{l.original} * SECTOR; left; ) {
			const std::size_t n = static_cast<std::size_t>(std::min<u64>(left, piece.size()));
			std::ranges::fill(piece, 0);
			in.read(reinterpret_cast<char *>(piece.data()), static_cast<std::streamsize>(n));
			o.write(reinterpret_cast<const char *>(piece.data()), static_cast<std::streamsize>(n));
			left -= n;
		}
		for (auto &p : l.pieces) {
			Bytes b = p.path.empty() ? std::move(p.data) : load(mods / p.path);
			b.resize(std::size_t{disclayout::sectors(b.size())} * SECTOR);
			o.seekp(static_cast<std::streamoff>(u64{p.sector} * SECTOR));
			write(b);
		}
		o.seekp(static_cast<std::streamoff>(u64{l.total - 1} * SECTOR));
		if (l.total > l.original) write(Bytes(SECTOR));
	}
	o.close();
	if (!o) { fs::remove(unfinished); fail("can't write {}", out.string()); }
	fs::rename(unfinished, out);
	say("{}: {} MB, {}{}", out.string(), only_map ? fs::file_size(out) >> 20 : u64{l.total} * SECTOR >> 20, l.layer ? std::format("DVD9, second layer at {}", l.layer) : "DVD5", l.fits ? "" : ", program moved");
	if (only_map && !l.save) say("mods can't save anything: there is no room left on this disc for that");
}
