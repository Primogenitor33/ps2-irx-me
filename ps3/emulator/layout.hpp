// Where everything goes on a disc with mods: the folders, the patched program, our drivers, the mods. The tool on the PC makes a disc image or
// a disc.map from it, the PS3 launcher a disc.map. Only uses the standard library, and never copies numbers as they lie in memory, because
// a PS3 has them the other way round.
#pragma once
#include "map.hpp"
#include "save.hpp"
#include <algorithm>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace disclayout {
using u8 = std::uint8_t; using u16 = std::uint16_t; using u32 = std::uint32_t; using u64 = std::uint64_t;
using Bytes = std::vector<u8>;
using std::string;
using Error = string;                                     // empty: nothing went wrong
constexpr u32 SECTOR = discmap::SECTOR, DVD5 = 2295104, DVD9 = 4173824, EDGE = 16;      // EDGE: what a layer starts on
constexpr u32 LOADER_SIZE = 0x300;

inline u32 sectors(u64 bytes) { return static_cast<u32>((bytes + SECTOR - 1) / SECTOR); }
inline u32 get(const Bytes &b, std::size_t i) { return b[i] | b[i + 1] << 8 | b[i + 2] << 16 | static_cast<u32>(b[i + 3]) << 24; }
inline u32 get_big(const Bytes &b, std::size_t i) { return static_cast<u32>(b[i]) << 24 | b[i + 1] << 16 | b[i + 2] << 8 | b[i + 3]; }
inline void put(Bytes &b, std::size_t i, u32 v) { for (int k = 0; k < 4; k++) b[i + k] = static_cast<u8>(v >> 8 * k); }
inline void put_big(Bytes &b, std::size_t i, u32 v) { for (int k = 0; k < 4; k++) b[i + k] = static_cast<u8>(v >> (24 - 8 * k)); }
inline void put_both(Bytes &b, std::size_t i, u32 v) { put(b, i, v); put_big(b, i + 4, v); }

// ---- what we add for a game -----------------------------------------------------------
struct Kit {
	struct Driver { string name; Bytes data; };
	string id, program;                                      // p3fes, SLUS_216.21
	std::vector<std::pair<u32, u32>> words;                  // address and value: the loader, and what it changes in the program
	std::vector<Driver> drivers;
	Bytes core;

	Bytes pack() const                                       // one file, for the launcher
	{
		Bytes b{ 'I', 'R', 'X', 'M', 'E', 'K', 'I', 'T' };
		auto number = [&](std::size_t v) { b.resize(b.size() + 4); disclayout::put(b, b.size() - 4, static_cast<u32>(v)); };
		auto piece = [&](const auto &p) { number(p.size()); b.insert(b.end(), p.begin(), p.end()); };
		piece(id); piece(program); number(words.size());
		for (auto [a, v] : words) { number(a); number(v); }
		number(drivers.size());
		for (auto &d : drivers) { piece(d.name); piece(d.data); }
		piece(core);
		return b;
	}
	bool unpack(const Bytes &b)
	{
		std::size_t i = 8;
		bool good = b.size() > 8 && !std::memcmp(b.data(), "IRXMEKIT", 8);
		auto number = [&]() -> u32 { if (!good || b.size() - i < 4) { good = false; return 0; } i += 4; return disclayout::get(b, i - 4); };
		auto piece = [&](auto &p) { const u32 n = number(); if (!good || b.size() - i < n) { good = false; return; } p.assign(b.begin() + static_cast<long>(i), b.begin() + static_cast<long>(i + n)); i += n; };
		piece(id); piece(program);
		for (u32 n = number(); good && n; n--) { const u32 a = number(), v = number(); words.emplace_back(a, v); }
		for (u32 n = number(); good && n; n--) { Driver d; piece(d.name); piece(d.data); drivers.push_back(std::move(d)); }
		piece(core);
		return good && i == b.size();
	}
};

// ---- the program ------------------------------------------------------------------
// Puts the words into the game's program: those of the game in place, the others, which are the loader, into a part
// of their own. What the PS2 doesn't load is dropped to make room.
inline Error patch_program(Bytes &elf, const std::vector<std::pair<u32, u32>> &words)
{
	struct Part { std::size_t header; u32 offset, address, size; };
	std::vector<Part> parts;
	std::size_t end = 0, empty = 0;
	if (elf.size() < 52 || std::memcmp(elf.data(), "\x7f""ELF", 4)) return "the game's program is damaged";
	const u32 table = get(elf, 28), count = elf[44] | elf[45] << 8;
	if (table > elf.size() || count > 64 || elf.size() - table < count * 32) return "the game's program is damaged";
	for (u32 i = 0; i < count; i++) {
		const std::size_t h = table + 32 * i;
		if (get(elf, h) != 1) continue;
		parts.push_back({ h, get(elf, h + 4), get(elf, h + 8), get(elf, h + 16) });
		if (parts.back().offset > elf.size() || parts.back().size > elf.size() - parts.back().offset) return "the game's program is damaged";
		end = std::max<std::size_t>(end, parts.back().offset + parts.back().size);
		if (!parts.back().size && !get(elf, h + 20)) empty = h;
	}
	std::map<u32, u32> own;
	for (auto [a, v] : words) {
		auto p = std::find_if(parts.begin(), parts.end(), [a = a](auto &x) { return a >= x.address && a + 4 <= x.address + x.size; });
		if (p == parts.end()) own[a] = v; else put(elf, p->offset + a - p->address, v);
	}
	if (own.empty()) return "the patch has no loader in it";
	if (!empty) {                                            // room for one more entry?
		empty = table + 32 * count;
		if (std::any_of(parts.begin(), parts.end(), [&](auto &x) { return x.offset < empty + 32; })) return "the program has no room for another part";
		elf[44]++;
	}
	const u32 first = own.begin()->first, size = own.rbegin()->first + 4 - first;
	if (size > LOADER_SIZE) return "the loader is not in one piece";
	elf.resize(end);
	while (elf.size() % 16) elf.push_back(0);
	const u32 offset = static_cast<u32>(elf.size());
	elf.resize(offset + size);
	for (auto [a, v] : own) put(elf, offset + a - first, v);
	const u32 entry[8] = { 1, offset, first, first, size, size, 7, 16 };
	for (int i = 0; i < 8; i++) put(elf, empty + 4 * i, entry[i]);
	put(elf, 32, 0);                                         // the section table is gone
	for (int i = 46; i < 52; i++) elf[i] = 0;
	return "";
}

// ---- the disc ---------------------------------------------------------------------
struct Mod { string path; u32 size; };                    // in the mods folder, with / between folders
struct Piece { u32 sector, bytes; string path; Bytes data; };      // path: a file of the mods folder, otherwise data
struct Layout {
	std::vector<Piece> pieces;                               // what differs from the original
	Bytes volume;                                            // sector 16 of the original
	u32 original = 0, total = 0, layer = 0, save = 0;        // layer: where the second one begins, save: see save.hpp. 0: none
	bool fits = true;                                        // the program stayed where it was
};
using ReadDisc = std::function<bool(u32 sector, u32 count, Bytes &)>;

struct Folder;
struct File { string name, path; u32 size, sector = 0; const Bytes *data = nullptr; };
struct Folder {
	string name;
	Folder *above;
	bool added;
	u32 sector = 0, size = 0;
	u16 number = 1;
	std::vector<std::unique_ptr<Folder>> folders{};
	std::vector<File> files{};
};
inline Bytes record(const string &name, u32 sector, u32 size, bool folder)
{
	Bytes r((33 + name.size() + 1) / 2 * 2 + 14);            // 14 bytes like on the discs themselves
	r[0] = static_cast<u8>(r.size());
	put_both(r, 2, sector); put_both(r, 10, size);
	std::size_t i = 18;
	for (u8 v : { 108, 1, 9, 9, 28, 9, 36 }) r[i++] = v;     // a date, always the same
	r[25] = folder ? 2 : 0;
	r[28] = r[31] = 1;
	r[32] = static_cast<u8>(name.size());
	std::copy(name.begin(), name.end(), r.begin() + 33);
	return r;
}
inline Bytes listing(const Folder &f)
{
	std::vector<std::pair<string, Bytes>> all;
	for (auto &x : f.folders) all.emplace_back(x->name, record(x->name, x->sector, x->size, true));
	for (auto &x : f.files) all.emplace_back(x.name, record(x.name, x.sector, x.size, false));
	std::sort(all.begin(), all.end());
	all.insert(all.begin(), { { "", record(string(1, '\0'), f.sector, f.size, true) }, { "", record("\1", f.above->sector, f.above->size, true) } });
	Bytes out;
	for (auto &[name, r] : all) {
		if (out.size() % SECTOR + r.size() > SECTOR) out.resize(std::size_t{sectors(out.size())} * SECTOR);
		out.insert(out.end(), r.begin(), r.end());
	}
	out.resize(std::size_t{sectors(out.size())} * SECTOR);
	return out;
}
inline Error add(Folder &to, const string &path, u32 size, const Bytes *data)
{
	Folder *f = &to;
	for (std::size_t at = 0;;) {
		const std::size_t slash = path.find('/', at);
		const string name = path.substr(at, slash == string::npos ? slash : slash - at);
		if (name.size() > 190) return name + ": the name is too long";
		if (slash == string::npos) {
			f->files.push_back({ name + (name.find('.') != string::npos ? ";1" : ".;1"), data ? "" : path, size, 0, data });
			return "";
		}
		auto next = std::find_if(f->folders.begin(), f->folders.end(), [&](auto &x) { return x->name == name; });
		if (next == f->folders.end()) { f->folders.push_back(std::make_unique<Folder>(name, f, true)); next = f->folders.end() - 1; }
		f = next->get();
		at = slash + 1;
	}
}

// saving: for a disc.map, with the sectors of save.hpp. A disc image only has what is written in it.
inline Error arrange(const Kit &kit, const ReadDisc &disc, u64 disc_size, const std::vector<Mod> &mods, bool saving, Layout &out)
{
	bool whole = true;
	auto read = [&](u32 sector, u32 count) { Bytes b; if (!disc(sector, count, b) || b.size() != std::size_t{count} * SECTOR) { whole = false; b.assign(std::size_t{count} * SECTOR, 0); } return b; };
	const Error cut = "unexpected end of the disc image";
	Bytes volume = read(16, 1);
	if (!whole || std::memcmp(&volume[1], "CD001", 5)) return "it is not an ISO image";
	out = {};
	out.volume = volume;

	// What is there
	Folder root{ "", nullptr, false, get(volume, 158), get(volume, 166) };
	root.above = &root;
	int folders = 0;
	std::function<void(Folder &, int)> look = [&](Folder &f, int depth) {
		if (f.size > 1 << 20 || depth > 16 || ++folders > 4096) { whole = false; return; }      // damaged
		const Bytes d = read(f.sector, sectors(f.size));
		for (std::size_t i = 0; whole && i < f.size; i += d[i]) {
			if (!d[i]) { i = (i / SECTOR + 1) * SECTOR; if (i >= f.size || !d[i]) break; }
			if (d[i] < 34 || i + d[i] > d.size() || d[i + 32] > d[i] - 33) { whole = false; return; }
			const string name(reinterpret_cast<const char *>(&d[i + 33]), d[i + 32]);
			if (!(d[i + 25] & 2) || (name.size() == 1 && name[0] <= 1)) continue;
			f.folders.push_back(std::make_unique<Folder>(name, &f, false, get(d, i + 2), get(d, i + 10)));
			look(*f.folders.back(), depth + 1);
		}
	};
	look(root, 0);
	if (!whole) return cut;
	if (std::any_of(root.folders.begin(), root.folders.end(), [](auto &f) { return f->name == "mods"; })) return "it has mods in it already, take the original";

	// The mods and the core. The drivers go to the top, where the game's own one finds them by a short name.
	root.folders.push_back(std::make_unique<Folder>("mods", &root, true));
	Folder &all = *root.folders.back();
	all.folders.push_back(std::make_unique<Folder>(kit.id, &all, true));
	Folder &ours = *all.folders.back();
	const string core = "irxme/" + kit.id + "/irxme.irx";
	for (auto &m : mods) {
		if (m.path == core || (saving && m.path == discsave::NAME)) continue;
		if (Error e = add(ours, m.path, m.size, nullptr); !e.empty()) return e;
	}
	if (Error e = add(ours, core, static_cast<u32>(kit.core.size()), &kit.core); !e.empty()) return e;
	if (saving) add(ours, discsave::NAME, discsave::MOST * discsave::SECTOR, nullptr);      // reached through the sectors of save.hpp
	const string save_name = string(discsave::NAME) + ";1";

	// Where everything goes
	std::vector<Folder *> list{ &root };                     // in the order of the path table
	for (std::size_t i = 0; i < list.size(); i++) {
		list[i]->number = static_cast<u16>(i + 1);
		std::sort(list[i]->folders.begin(), list[i]->folders.end(), [](auto &a, auto &b) { return a->name < b->name; });
		std::sort(list[i]->files.begin(), list[i]->files.end(), [](auto &a, auto &b) { return a.name < b.name; });
		for (auto &f : list[i]->folders) list.push_back(f.get());
	}
	File *saves = nullptr;
	if (saving) for (auto &x : ours.files) if (x.name == save_name) saves = &x;
	Bytes top = read(root.sector, sectors(root.size));
	std::size_t end = 0, program = 0;
	for (std::size_t i = 0; i < root.size && top[i]; i += top[i]) {
		const string name(reinterpret_cast<const char *>(&top[i + 33]), top[i + 32]);
		if (name == kit.program + ";1") program = i;
		end = i + top[i];
	}
	if (!program) return "it has no " + kit.program + ": it is another game or release";
	const u32 old_sector = get(top, program + 2), old_size = get(top, program + 10);
	if (old_size > 64 << 20) return cut;
	Bytes code = read(old_sector, sectors(old_size));
	if (!whole) return cut;
	code.resize(old_size);
	if (Error e = patch_program(code, kit.words); !e.empty()) return e;
	out.fits = sectors(code.size()) <= sectors(old_size);

	const u32 original = out.original = sectors(disc_size);
	u32 code_sector = old_sector;
	std::vector<u32> driver_at(kit.drivers.size());
	auto place = [&](u32 next) {
		for (auto *f : list) if (f->added) { f->size = static_cast<u32>(listing(*f).size()); f->sector = next; next += sectors(f->size); }
		for (std::size_t i = 0; i < kit.drivers.size(); i++) { driver_at[i] = next; next += sectors(kit.drivers[i].data.size()); }
		if (!out.fits) { code_sector = next; next += sectors(code.size()); }
		for (auto *f : list) for (auto &x : f->files) if (&x != saves) { x.sector = next; next += sectors(x.size); }
		return (next + EDGE - 1) / EDGE * EDGE;
	};
	u64 bytes = disc_size;
	for (auto &m : mods) bytes += m.size;
	if (bytes > u64{DVD9} * SECTOR) return "the mods are too large for a DVD";
	u32 total = place(original), layer = 0;
	if (total > DVD5) {                                      // the second layer begins with a header of its own
		layer = (original + EDGE - 1) / EDGE * EDGE;
		total = place(layer + 2 * EDGE);
		if (total - layer > layer) return "the second layer would be larger than the first";
	}
	if (total > DVD9) return "the mods are too large for a DVD";
	if (saving) {
		const u32 with = total + discsave::SECTORS;
		if (layer ? with <= DVD9 && with - layer <= layer : with <= DVD5) { saves->sector = out.save = total; total = with; }
		else { saves->sector = total - 1; saves->size = 0; }    // no room for it
	}
	out.total = total; out.layer = layer;

	Bytes entry;
	auto enter = [&](const Bytes &r) { entry.insert(entry.end(), r.begin(), r.end()); };
	for (std::size_t i = 0; i < kit.drivers.size(); i++) enter(record(kit.drivers[i].name, driver_at[i], static_cast<u32>(kit.drivers[i].data.size()), false));
	enter(record("mods", all.sector, all.size, true));
	if (end % SECTOR == 0 || end % SECTOR + entry.size() > SECTOR) return "there is no room for a folder on this disc";
	std::copy(entry.begin(), entry.end(), top.begin() + static_cast<long>(end));
	root.size = std::max(root.size, static_cast<u32>(end + entry.size()));
	put_both(top, 10, root.size); put_both(top, top[0] + 10, root.size);
	put_both(top, program + 2, code_sector); put_both(top, program + 10, static_cast<u32>(code.size()));

	auto path_table = [&](bool big, std::size_t most) {
		Bytes t;
		for (auto *f : list) {
			const string name = f == &root ? string(1, '\0') : f->name;
			Bytes b(8 + (name.size() + 1) / 2 * 2);
			if (t.size() + b.size() > most) break;
			b[0] = static_cast<u8>(name.size());
			if (big) put_big(b, 2, f->sector); else put(b, 2, f->sector);
			b[6] = static_cast<u8>(big ? f->above->number >> 8 : f->above->number);
			b[7] = static_cast<u8>(big ? f->above->number : f->above->number >> 8);
			std::copy(name.begin(), name.end(), b.begin() + 8);
			t.insert(t.end(), b.begin(), b.end());
		}
		return t;
	};

	auto write = [&](u32 sector, Bytes b) { const u32 n = static_cast<u32>(b.size()); if (n) out.pieces.push_back({ sector, n, "", std::move(b) }); };
	write(root.sector, top);
	for (auto &f : root.folders) if (!f->added) {            // they know how large the folder above is
		Bytes d = read(f->sector, 1);
		put_both(d, d[0] + 10, root.size);
		write(f->sector, d);
	}
	for (auto *f : list) if (f->added) write(f->sector, listing(*f));
	const std::pair<int, bool> tables[] = { { 140, false }, { 144, false }, { 148, true }, { 152, true } };
	for (auto [field, big] : tables) if (const u32 s = big ? get_big(volume, field) : get(volume, field)) write(s, path_table(big, SECTOR));
	put_both(volume, 132, static_cast<u32>(path_table(false, SECTOR).size()));     // the game's driver reads one sector of it
	put_both(volume, 80, total);
	put_both(volume, 166, root.size);
	write(16, volume);
	if (layer) {
		put_both(volume, 80, total - layer);
		write(layer + 16, volume);
		write(layer + 17, read(17, 1));
	}
	write(code_sector, std::move(code));
	for (std::size_t i = 0; i < kit.drivers.size(); i++) write(driver_at[i], kit.drivers[i].data);
	for (auto *f : list) for (auto &x : f->files) {
		if (&x == saves) continue;
		if (x.data) write(x.sector, *x.data);
		else if (x.size) out.pieces.push_back({ x.sector, x.size, x.path, {} });
	}
	return whole ? "" : cut;
}

// ---- disc.map --------------------------------------------------------------------------
constexpr u32 SIGN = 64, SIGN_SIZE = 64;                  // in its first sector: what it was made from, for the launcher. The patch doesn't look there

// Files of the mods folder are only named in it, the rest is inside. saves: the file for what mods save, if not the one in the mods folder.
// usb: where it is on a USB drive too, see usb.hpp.
inline Error make_map(Layout &l, u64 image, const string &id, const string &sign, Bytes &out, const string &saves = "", const string &usb = "")
{
	auto &pieces = l.pieces;
	std::stable_sort(pieces.begin(), pieces.end(), [](auto &a, auto &b) { return a.sector < b.sector; });
	for (std::size_t i = 1; i < pieces.size(); i++) if (pieces[i - 1].sector + sectors(pieces[i - 1].bytes) > pieces[i].sector) return "two files in one place on the disc";
	if (pieces.size() > discmap::MOST_PAGES * (discmap::PAGE / 16)) return "too many files";
	const string folder = "irxme/mods/" + id + "/", save_path = saves.empty() ? folder + discsave::NAME : saves;
	const u32 ranges = discmap::PAGE, paths = ranges + static_cast<u32>((pieces.size() * 16 + discmap::PAGE - 1) / discmap::PAGE * discmap::PAGE);
	Bytes names(1);
	std::vector<u32> at;
	auto name = [&](const string &s) { const u32 n = static_cast<u32>(names.size()); names.insert(names.end(), s.begin(), s.end()); names.push_back(0); return n; };
	std::size_t inside = 0;
	for (auto &p : pieces) {
		if (p.path.size() + folder.size() > 250) return p.path + ": the path is too long";      // State::name in disc.hpp
		at.push_back(p.path.empty() ? 0 : name(folder + p.path));
		if (p.path.empty()) inside += std::size_t{sectors(p.bytes)} * SECTOR;
	}
	const u32 save_name = name(save_path), usb_name = usb.empty() ? 0 : name(usb);
	u32 next = sectors(paths + names.size());
	out.assign(std::size_t{next} * SECTOR + inside, 0);
	std::copy(names.begin(), names.end(), out.begin() + paths);
	put_big(out, 0, static_cast<u32>(discmap::MAGIC >> 32)); put_big(out, 4, static_cast<u32>(discmap::MAGIC));
	put_big(out, 8, discmap::VERSION); put_big(out, 12, l.total);
	put_big(out, 16, static_cast<u32>(image >> 32)); put_big(out, 20, static_cast<u32>(image));
	put_big(out, 24, static_cast<u32>(pieces.size())); put_big(out, 28, ranges); put_big(out, 32, paths);
	put_big(out, 36, l.save); put_big(out, 40, save_name); put_big(out, 44, usb_name);
	std::copy_n(sign.begin(), std::min<std::size_t>(sign.size(), SIGN_SIZE), out.begin() + SIGN);
	std::copy(l.volume.begin(), l.volume.end(), out.begin() + SECTOR);
	for (std::size_t i = 0; i < pieces.size(); i++) {
		const Piece &p = pieces[i];
		put_big(out, ranges + i * 16, p.sector); put_big(out, ranges + i * 16 + 4, p.bytes); put_big(out, ranges + i * 16 + 8, at[i]);
		if (at[i]) continue;
		put_big(out, ranges + i * 16 + 12, next);
		std::copy(p.data.begin(), p.data.end(), out.begin() + static_cast<long>(next) * static_cast<long>(SECTOR));
		next += sectors(p.bytes);
	}
	return "";
}
}
