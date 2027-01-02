// "irxme disc build": a copy of your own disc image with the mods in it. The game's program loads them by itself, so it needs
// neither host: nor Neutrino. Meant for the PS2 emulator of a PS3.
#include "tool.hpp"
#include "../ps3/emulator/map.hpp"
#include <algorithm>
#include <fstream>
#include <functional>
#include <memory>
#include <regex>

constexpr u32 SECTOR = 2048, DVD5 = 2295104, DVD9 = 4173824, EDGE = 16;      // EDGE: what a layer starts on
static u32 sectors(u64 bytes) { return static_cast<u32>((bytes + SECTOR - 1) / SECTOR); }
static void put(Bytes &b, std::size_t i, u32 v) { for (int k = 0; k < 4; k++) b[i + k] = static_cast<u8>(v >> 8 * k); }
static void put_big(Bytes &b, std::size_t i, u32 v) { for (int k = 0; k < 4; k++) b[i + k] = static_cast<u8>(v >> (24 - 8 * k)); }
static void put_both(Bytes &b, std::size_t i, u32 v) { put(b, i, v); put_big(b, i + 4, v); }

// ---- the program ------------------------------------------------------------------
// Puts the words of a pnach into the game's program: those of the game in place, the others, which
// are the loader, into a part of their own. What the PS2 doesn't load is dropped to make room.
static Bytes patch_program(Bytes elf, const std::string &pnach)
{
	struct Part { std::size_t header; u32 offset, address, size; };
	std::vector<Part> parts;
	std::size_t end = 0, empty = 0;
	const u32 table = at<u32>(elf, 28), count = at<u16>(elf, 44);
	for (u32 i = 0; i < count; i++) {
		const std::size_t h = table + 32 * i;
		if (at<u32>(elf, h) != 1) continue;
		parts.push_back({ h, at<u32>(elf, h + 4), at<u32>(elf, h + 8), at<u32>(elf, h + 16) });
		end = std::max<std::size_t>(end, parts.back().offset + parts.back().size);
		if (!parts.back().size && !at<u32>(elf, h + 20)) empty = h;
	}
	std::map<u32, u32> own;
	const std::regex line(R"((?:^|\n)patch=\d,EE,([0-9A-Fa-f]{8}),word,([0-9A-Fa-f]{8}))");
	for (std::sregex_iterator i(pnach.begin(), pnach.end(), line), none; i != none; ++i) {
		const u32 a = static_cast<u32>(std::stoul((*i)[1], nullptr, 16)), v = static_cast<u32>(std::stoul((*i)[2], nullptr, 16));
		auto p = std::ranges::find_if(parts, [&](auto &x) { return a >= x.address && a + 4 <= x.address + x.size; });
		if (p == parts.end()) own[a] = v; else put(elf, p->offset + a - p->address, v);
	}
	if (own.empty()) fail("the patch has no loader in it");
	if (!empty) {                                            // room for one more entry?
		empty = table + 32 * count;
		if (std::ranges::any_of(parts, [&](auto &x) { return x.offset < empty + 32; })) fail("the program has no room for another part");
		elf[44]++;
	}
	const u32 first = own.begin()->first, size = own.rbegin()->first + 4 - first;
	if (size > irxme::Game::LOADER_SIZE) fail("the loader is not in one piece");
	elf.resize(end);
	while (elf.size() % 16) elf.push_back(0);
	const u32 offset = static_cast<u32>(elf.size());
	elf.resize(offset + size);
	for (auto [a, v] : own) put(elf, offset + a - first, v);
	const u32 entry[8] = { 1, offset, first, first, size, size, 7, 16 };
	for (int i = 0; i < 8; i++) put(elf, empty + 4 * i, entry[i]);
	put(elf, 32, 0);                                         // the section table is gone
	for (int i = 46; i < 52; i++) elf[i] = 0;
	return elf;
}

// ---- the disc ---------------------------------------------------------------------
struct Folder;
struct File { std::string name; fs::path path; u32 size, sector = 0; };
struct Folder {
	std::string name;
	Folder *above;
	bool added;
	u32 sector = 0, size = 0;
	u16 number = 1;
	std::vector<std::unique_ptr<Folder>> folders{};
	std::vector<File> files{};
};
static Bytes record(const std::string &name, u32 sector, u32 size, bool folder)
{
	Bytes r((33 + name.size() + 1) / 2 * 2 + 14);            // 14 bytes like on the discs themselves
	r[0] = static_cast<u8>(r.size());
	put_both(r, 2, sector); put_both(r, 10, size);
	for (u8 i = 0; u8 v : { 108, 1, 9, 9, 28, 9, 36 }) r[18 + i++] = v;     // a date, always the same
	r[25] = folder ? 2 : 0;
	r[28] = r[31] = 1;
	r[32] = static_cast<u8>(name.size());
	std::ranges::copy(name, r.begin() + 33);
	return r;
}
static Bytes listing(const Folder &f)
{
	std::vector<std::pair<std::string, Bytes>> all;
	for (auto &x : f.folders) all.emplace_back(x->name, record(x->name, x->sector, x->size, true));
	for (auto &x : f.files) all.emplace_back(x.name, record(x.name, x.sector, x.size, false));
	std::ranges::sort(all);
	all.insert(all.begin(), { { "", record(std::string(1, '\0'), f.sector, f.size, true) }, { "", record("\1", f.above->sector, f.above->size, true) } });
	Bytes out;
	for (auto &[name, r] : all) {
		if (out.size() % SECTOR + r.size() > SECTOR) out.resize(std::size_t{sectors(out.size())} * SECTOR);
		out.insert(out.end(), r.begin(), r.end());
	}
	out.resize(std::size_t{sectors(out.size())} * SECTOR);
	return out;
}
static void add(Folder &to, const fs::path &from)
{
	for (auto &x : fs::directory_iterator(from)) {
		const std::string name = x.path().filename().string();
		if (name.size() > 190) fail("{}: the name is too long", name);
		if (x.is_directory()) {
			to.folders.push_back(std::make_unique<Folder>(name, &to, true));
			add(*to.folders.back(), x.path());
			if (to.folders.back()->folders.empty() && to.folders.back()->files.empty()) to.folders.pop_back();
		} else {
			if (x.file_size() > 0xFFFFFFFF) fail("{} is larger than 4 GB", name);
			to.files.push_back({ name + (name.contains('.') ? ";1" : ".;1"), x.path(), static_cast<u32>(x.file_size()) });
		}
	}
	std::ranges::sort(to.files, {}, &File::name);
}

// Without a function of the game that loads modules, the loader would be larger than its place.
bool has_disc_loader(const irxme::Game &g) { return g.has_neutrino() && g.load_module; }

// A copy of the mods with the core for them in it.
fs::path with_core(const Entry &e, const fs::path &mods)
{
	const std::string id = e.game.id;
	const fs::path work = temporary_folder(), core = folders(e).dist / "next_to_game/irxme" / id / "irxme.irx";
	if (!fs::exists(core)) fail("run \"irxme build {}\" first", id);
	fs::copy(mods, work, fs::copy_options::recursive);
	fs::create_directories(work / "irxme" / id);
	fs::copy_file(core, work / "irxme" / id / "irxme.irx", fs::copy_options::overwrite_existing);
	return work;
}

// disc.map instead of a new image, see ps3/emulator/map.hpp. Files of the mods folder are only named in it, the rest is inside.
class Map {
	struct Piece { u32 sector, bytes; std::string path; Bytes data; };
	std::vector<Piece> pieces;
public:
	void add(u32 sector, Bytes b) { const u32 n = static_cast<u32>(b.size()); if (n) pieces.push_back({ sector, n, "", std::move(b) }); }
	void add(u32 sector, u32 size, std::string path) { if (size) pieces.push_back({ sector, size, std::move(path), {} }); }
	Bytes file(u32 total, u64 image, const Bytes &volume)
	{
		std::ranges::sort(pieces, {}, &Piece::sector);
		for (std::size_t i = 1; i < pieces.size(); i++) if (pieces[i - 1].sector + sectors(pieces[i - 1].bytes) > pieces[i].sector) fail("two files in one place on the disc");
		if (pieces.size() > discmap::MOST_PAGES * (discmap::PAGE / 16)) fail("too many files");
		const u32 ranges = discmap::PAGE, paths = ranges + static_cast<u32>((pieces.size() * 16 + discmap::PAGE - 1) / discmap::PAGE * discmap::PAGE);
		Bytes names(1), out(ranges);
		std::vector<u32> at;
		for (auto &p : pieces) {
			at.push_back(p.path.empty() ? 0 : static_cast<u32>(names.size()));
			if (!p.path.empty()) { names.insert(names.end(), p.path.begin(), p.path.end()); names.push_back(0); }
		}
		u32 next = sectors(paths + names.size());
		out.resize(std::size_t{next} * SECTOR);
		std::ranges::copy(names, out.begin() + paths);
		put_big(out, 0, static_cast<u32>(discmap::MAGIC >> 32)); put_big(out, 4, static_cast<u32>(discmap::MAGIC));
		put_big(out, 8, discmap::VERSION); put_big(out, 12, total);
		put_big(out, 16, static_cast<u32>(image >> 32)); put_big(out, 20, static_cast<u32>(image));
		put_big(out, 24, static_cast<u32>(pieces.size())); put_big(out, 28, ranges); put_big(out, 32, paths);
		std::ranges::copy(volume, out.begin() + SECTOR);
		for (std::size_t i = 0; i < pieces.size(); i++) {
			const Piece &p = pieces[i];
			put_big(out, ranges + i * 16, p.sector); put_big(out, ranges + i * 16 + 4, p.bytes); put_big(out, ranges + i * 16 + 8, at[i]);
			if (at[i]) continue;
			put_big(out, ranges + i * 16 + 12, next);
			out.insert(out.end(), p.data.begin(), p.data.end());
			next += sectors(p.bytes);
			out.resize(std::size_t{next} * SECTOR);
		}
		return out;
	}
};

// mods: what would be next to the game for PCSX2, with the folder irxme. only_map: write a disc.map, for mods in irxme/mods on the PS3.
void build_disc(const Entry &e, const fs::path &image, const fs::path &mods, const fs::path &out, bool only_map)
{
	const irxme::Game &g = e.game;
	const fs::path dist = folders(e).dist, ready = dist / "disc";
	if (!has_disc_loader(g)) fail("{} can't load mods from its disc yet", g.id);
	if (!fs::exists(ready / "hddfs.irx")) fail("run \"irxme build {}\" first", g.id);
	if (fs::exists(out) && fs::equivalent(image, out)) fail("the new image needs another name");
	std::ifstream in(image, std::ios::binary);
	if (!in) fail("can't open {}", image.string());
	auto read = [&](u32 sector, u32 count) {
		Bytes b(std::size_t{count} * SECTOR);
		in.clear();
		in.seekg(static_cast<std::streamoff>(u64{sector} * SECTOR));
		if (!in.read(reinterpret_cast<char *>(b.data()), static_cast<std::streamsize>(b.size()))) fail("unexpected end of the disc image");
		return b;
	};
	Bytes volume = read(16, 1);
	if (std::memcmp(&volume[1], "CD001", 5)) fail("{} is not an ISO image", image.string());

	// What is there
	Folder root{ "", nullptr, false, at<u32>(volume, 158), at<u32>(volume, 166) };
	root.above = &root;
	std::function<void(Folder &)> look = [&](Folder &f) {
		const Bytes d = read(f.sector, sectors(f.size));
		for (std::size_t i = 0; i < f.size; i += d[i]) {
			if (!d[i]) { i = (i / SECTOR + 1) * SECTOR; if (i >= f.size || !d[i]) break; }
			std::string name(d.begin() + i + 33, d.begin() + i + 33 + d[i + 32]);
			if (!(d[i + 25] & 2) || (name.size() == 1 && name[0] <= 1)) continue;
			f.folders.push_back(std::make_unique<Folder>(name, &f, false, at<u32>(d, i + 2), at<u32>(d, i + 10)));
			look(*f.folders.back());
		}
	};
	look(root);
	if (std::ranges::any_of(root.folders, [](auto &f) { return f->name == "mods"; })) fail("{} has mods in it already, take the original", image.string());

	// The mods and the core. The drivers go to the top, where the game's own one finds them by a short name.
	const fs::path work = with_core(e, mods);
	root.folders.push_back(std::make_unique<Folder>("mods", &root, true));
	Folder &all = *root.folders.back();
	all.folders.push_back(std::make_unique<Folder>(g.id, &all, true));
	add(*all.folders.back(), work);

	// Where everything goes
	std::vector<Folder *> list{ &root };                     // in the order of the path table
	for (std::size_t i = 0; i < list.size(); i++) {
		list[i]->number = static_cast<u16>(i + 1);
		std::ranges::sort(list[i]->folders, {}, [](auto &f) -> auto & { return f->name; });
		for (auto &f : list[i]->folders) list.push_back(f.get());
	}
	Bytes top = read(root.sector, sectors(root.size));
	std::size_t end = 0, program = 0;
	for (std::size_t i = 0; i < root.size && top[i]; i += top[i]) {
		const std::string name(top.begin() + i + 33, top.begin() + i + 33 + top[i + 32]);
		if (name == std::string(g.neutrino.elf) + ";1") program = i;
		end = i + top[i];
	}
	if (!program) fail("{} has no {}: it is another game or release", image.string(), g.neutrino.elf);
	const u32 old_sector = at<u32>(top, program + 2), old_size = at<u32>(top, program + 10);
	Bytes code = read(old_sector, sectors(old_size));
	code.resize(old_size);
	struct Driver { std::string name; Bytes data; u32 sector; };
	std::vector<Driver> drivers;
	for (auto [file, name] : { std::pair{ "dev9.irx", "DEV9.IRX;1" }, { "atad.irx", "ATAD.IRX;1" }, { "hddfs.irx", "HDDFS.IRX;1" }, { "discfs.irx", "DISCFS.IRX;1" } })
		drivers.push_back({ name, load(ready / file), 0 });
	code = patch_program(code, load_text(ready / std::format("{:08X}.IrxLoaderDisc.pnach", g.crc)));
	const bool fits = sectors(code.size()) <= sectors(old_size);

	const u32 original = sectors(fs::file_size(image));
	u32 code_sector = old_sector;
	auto arrange = [&](u32 next) {
		for (auto *f : list) if (f->added) { f->size = static_cast<u32>(listing(*f).size()); f->sector = next; next += sectors(f->size); }
		for (auto &x : drivers) { x.sector = next; next += sectors(x.data.size()); }
		if (!fits) { code_sector = next; next += sectors(code.size()); }
		for (auto *f : list) for (auto &x : f->files) { x.sector = next; next += sectors(x.size); }
		return (next + EDGE - 1) / EDGE * EDGE;
	};
	u32 total = arrange(original), layer = 0;
	if (total > DVD5) {                                      // the second layer begins with a header of its own
		layer = (original + EDGE - 1) / EDGE * EDGE;
		total = arrange(layer + 2 * EDGE);
		if (total - layer > layer) fail("the second layer would be larger than the first");
	}
	if (total > DVD9) fail("{} MB is too large for a DVD9", u64{total} * SECTOR >> 20);

	Bytes entry;
	auto enter = [&](const Bytes &r) { entry.insert(entry.end(), r.begin(), r.end()); };
	for (auto &x : drivers) enter(record(x.name, x.sector, static_cast<u32>(x.data.size()), false));
	enter(record("mods", all.sector, all.size, true));
	if (end % SECTOR == 0 || end % SECTOR + entry.size() > SECTOR) fail("there is no room for a folder on this disc");
	std::ranges::copy(entry, top.begin() + end);
	root.size = std::max(root.size, static_cast<u32>(end + entry.size()));
	put_both(top, 10, root.size); put_both(top, top[0] + 10, root.size);
	put_both(top, program + 2, code_sector); put_both(top, program + 10, static_cast<u32>(code.size()));

	auto path_table = [&](bool big, std::size_t most) {
		Bytes t;
		for (auto *f : list) {
			const std::string name = f == &root ? std::string(1, '\0') : f->name;
			Bytes b(8 + (name.size() + 1) / 2 * 2);
			if (t.size() + b.size() > most) break;
			b[0] = static_cast<u8>(name.size());
			if (big) put_big(b, 2, f->sector); else put(b, 2, f->sector);
			b[6] = static_cast<u8>(big ? f->above->number >> 8 : f->above->number);
			b[7] = static_cast<u8>(big ? f->above->number : f->above->number >> 8);
			std::ranges::copy(name, b.begin() + 8);
			t.insert(t.end(), b.begin(), b.end());
		}
		return t;
	};

	// Write it
	const fs::path unfinished = out.string() + ".part";
	const Bytes untouched = volume;
	std::ofstream o(unfinished, std::ios::binary);
	Map map;
	if (!only_map) {
		in.clear(); in.seekg(0);
		std::vector<char> piece(8 << 20);
		for (u64 left = u64{original} * SECTOR; left; ) {
			const std::size_t n = static_cast<std::size_t>(std::min<u64>(left, piece.size()));
			std::ranges::fill(piece, 0);
			in.read(piece.data(), static_cast<std::streamsize>(n));
			o.write(piece.data(), static_cast<std::streamsize>(n));
			left -= n;
		}
	}
	auto write = [&](u32 sector, Bytes b) {
		if (only_map) return map.add(sector, std::move(b));
		b.resize(std::size_t{sectors(b.size())} * SECTOR);
		o.seekp(static_cast<std::streamoff>(u64{sector} * SECTOR));
		o.write(reinterpret_cast<const char *>(b.data()), static_cast<std::streamsize>(b.size()));
	};
	write(root.sector, top);
	for (auto &f : root.folders) if (!f->added) {            // they know how large the folder above is
		Bytes d = read(f->sector, 1);
		put_both(d, d[0] + 10, root.size);
		write(f->sector, d);
	}
	for (auto *f : list) if (f->added) write(f->sector, listing(*f));
	for (auto [field, big] : { std::pair{ 140, false }, { 144, false }, { 148, true }, { 152, true } })
		if (const u32 s = big ? __builtin_bswap32(at<u32>(volume, field)) : at<u32>(volume, field)) write(s, path_table(big, SECTOR));
	put_both(volume, 132, static_cast<u32>(path_table(false, SECTOR).size()));     // the game's driver reads one sector of it
	put_both(volume, 80, total);
	put_both(volume, 166, root.size);
	write(16, volume);
	if (layer) {
		put_both(volume, 80, total - layer);
		write(layer + 16, volume);
		write(layer + 17, read(17, 1));
	}
	write(code_sector, code);
	for (auto &x : drivers) write(x.sector, x.data);
	for (auto *f : list) for (auto &x : f->files) {
		const fs::path inside = x.path.lexically_relative(work);
		if (only_map && fs::exists(mods / inside) && inside.filename() != "irxme.irx") map.add(x.sector, x.size, std::format("irxme/mods/{}/{}", g.id, inside.generic_string()));
		else write(x.sector, load(x.path));
	}
	if (only_map) {
		const Bytes b = map.file(total, fs::file_size(image), untouched);
		o.write(reinterpret_cast<const char *>(b.data()), static_cast<std::streamsize>(b.size()));
	} else write(total - 1, Bytes(SECTOR));
	o.close();
	fs::remove_all(work);
	if (!o) { fs::remove(unfinished); fail("can't write {}", out.string()); }
	fs::rename(unfinished, out);
	say("{}: {} MB, {}{}", out.string(), only_map ? fs::file_size(out) >> 20 : u64{total} * SECTOR >> 20, layer ? std::format("DVD9, second layer at {}", layer) : "DVD5", fits ? "" : ", program moved");
}
