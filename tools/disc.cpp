// Gets files out of your own disc image (.iso), and puts replacements into PAK
// archives (.BIN/.PAK). Convert a .chd with: chdman extractdvd -i game.chd -o game.iso
#include "tool.hpp"
#include <algorithm>
#include <fstream>
#include <ranges>

static std::string upper(std::string s) { std::ranges::transform(s, s.begin(), [](unsigned char c) { return std::toupper(c); }); return s; }
static std::string lower(std::string s) { std::ranges::transform(s, s.begin(), [](unsigned char c) { return std::tolower(c); }); return s; }

struct Item { u32 sector, size; bool folder; };
class Image {                                      // ISO 9660: the disc, or a CVM container in it
	std::ifstream *f;
	u64 base;
public:
	Item top;
	Image(std::ifstream &file, u64 start = 0) : f(&file), base(start)
	{
		Bytes v = read(16, 2048);
		if (std::memcmp(&v[1], "CD001", 5)) fail("not an ISO image (convert a .chd first)");
		top = { at<u32>(v, 158), at<u32>(v, 166), true };
	}
	Bytes read(u32 sector, u32 size)
	{
		Bytes b(size);
		f->clear();
		f->seekg(static_cast<std::streamoff>(base + u64{sector} * 2048));
		f->read(reinterpret_cast<char *>(b.data()), size);
		if (static_cast<u32>(f->gcount()) != size) fail("unexpected end of the disc image");
		return b;
	}
	std::map<std::string, Item> list(const Item &folder)
	{
		std::map<std::string, Item> out;
		Bytes d = read(folder.sector, folder.size);
		for (std::size_t i = 0; i < d.size(); ) {
			if (!d[i]) { i = (i / 2048 + 1) * 2048; continue; }
			std::string name(d.begin() + i + 33, d.begin() + i + 33 + d[i + 32]);
			if (name != std::string(1, '\0') && name != "\1")
				out[upper(name.substr(0, name.find(';')))] = { at<u32>(d, i + 2), at<u32>(d, i + 10), (d[i + 25] & 2) != 0 };
			i += d[i];
		}
		return out;
	}
	Image inside(const Item &cvm) const { return Image(*f, base + u64{cvm.sector} * 2048 + 0x1800); }
};
static std::pair<Image, Item> find(Image image, const std::string &path)
{
	Item e = image.top;
	for (auto part : fs::path(upper(path))) {
		if (part.empty() || part == "/") continue;
		if (!e.folder) { image = image.inside(e); e = image.top; }
		auto d = image.list(e);
		if (!d.contains(part.string())) fail("{} not found in {}", part.string(), path);
		e = d.at(part.string());
	}
	return { image, e };
}

struct Pak { Bytes header, body, padding; std::string name() const { return reinterpret_cast<const char *>(header.data()); } };
static std::vector<Pak> unpack(const Bytes &d, Bytes &tail)
{
	std::vector<Pak> out;
	std::size_t i = 0;
	while (i + 256 <= d.size() && d[i]) {
		u32 n = at<u32>(d, i + 252);
		std::size_t end = std::min(d.size(), i + 256 + ((std::size_t{n} + 63) & ~std::size_t{63}));
		if (i + 256 + n > d.size()) fail("the PAK archive is damaged");
		Bytes h(d.begin() + i, d.begin() + i + 252);
		h.push_back(0);
		out.push_back({ h, { d.begin() + i + 256, d.begin() + i + 256 + n }, { d.begin() + i + 256 + n, d.begin() + end } });
		i = end;
	}
	if (out.empty()) fail("not a PAK archive");
	tail.assign(d.begin() + i, d.end());
	return out;
}

// Ratchet & Clank has a table of contents in place of file names: {sector, size},
// in some parts size counts bytes. The parts are the same as in its hostfs plugin.
struct Entry1 { u32 sector, bytes; const char *part; };
static std::vector<Entry1> entries(Image &image)
{
	const Bytes t = image.read(1500, 6 * 2048);
	std::vector<Entry1> out;
	auto pairs = [&](const Bytes &from, u32 begin, u32 end, u32 unit, const char *part) {
		for (u32 i = begin; i < end; i += 8)
			if (u32 s = at<u32>(from, i), n = at<u32>(from, i + 4); s && n) out.push_back({ s, n * unit, part });
	};
	if (at<u32>(t, 0) != 1 || at<u32>(t, 4) != 0x2960) fail("this disc has no table of contents like Ratchet & Clank's");
	pairs(t, 0x0008, 0x0F00, 2048, "misc");
	pairs(t, 0x12C0, 0x17F8, 2048, "misc");
	pairs(t, 0x17F8, 0x1AB8, 1, "movie");
	for (u32 i = 0x28C8; i < 0x2960; i += 8) {
		out.push_back({ at<u32>(t, i), at<u32>(t, i + 4) * 2048, "level" });
		pairs(image.read(at<u32>(t, i), 2048), 0x0008, 0x0058, 2048, "level part");
	}
	return out;
}

int disc_command(std::span<const std::string> a)
{
	auto open = [](const std::string &p) { std::ifstream f(p, std::ios::binary); if (!f) fail("can't open {}", p); return f; };
	Bytes tail;
	if ((a.size() == 2 || a.size() == 3) && a[0] == "ls") {
		auto f = open(a[1]);
		auto [image, e] = find(Image(f), a.size() > 2 ? a[2] : "");
		auto files = e.folder ? image.list(e) : [&] { Image in = image.inside(e); return in.list(in.top); }();
		for (auto &[name, i] : files) say("{:>12}  {}", i.folder ? "<dir>" : std::to_string(i.size), name);
	} else if (a.size() == 4 && a[0] == "get") {
		auto f = open(a[1]);
		auto [image, e] = find(Image(f), a[2]);
		if (e.folder) fail("that is a folder");
		save(a[3], image.read(e.sector, e.size));
	} else if (a.size() == 5 && a[0] == "build") {
		build_disc(find_game(a[1]), a[2], a[3], a[4]);
	} else if (a.size() == 5 && a[0] == "map") {
		build_disc(find_game(a[1]), a[2], a[3], a[4], true);
	} else if (a.size() == 3 && a[0] == "kit") {
		build_kit(find_game(a[1]), a[2]);
	} else if ((a.size() == 4 || a.size() == 5) && a[0] == "hdd") {
		build_disk(find_game(a[1]), a[2], a[3], a.size() == 5 ? static_cast<u32>(std::stoul(a[4])) : 0);
	} else if (a.size() == 2 && a[0] == "entries") {
		auto f = open(a[1]);
		Image image(f);
		for (auto &e : entries(image)) {
			const Bytes h = image.read(e.sector, 4);
			const bool printable = std::ranges::all_of(h | std::views::take(3), [](u8 c) { return c > 32 && c < 127; });
			say("{:>8x}.bin {:>12}  {:10}  {}", e.sector, e.bytes, e.part, printable ? std::string(h.begin(), h.begin() + (h[3] > 32 && h[3] < 127 ? 4 : 3)) : "");
		}
	} else if (a.size() == 4 && a[0] == "entry") {
		auto f = open(a[1]);
		Image image(f);
		const u32 sector = static_cast<u32>(std::stoul(a[2], nullptr, 16));
		auto all = entries(image);
		auto e = std::ranges::find(all, sector, &Entry1::sector);
		if (e == all.end()) fail("{} is not in the table of contents", a[2]);
		save(a[3], image.read(e->sector, e->bytes));
	} else if (a.size() == 3 && a[0] == "unwad") save(a[2], wad_unpack(load(a[1])));
	else if (a.size() == 3 && a[0] == "wad") save(a[2], wad_pack(load(a[1])));
	else if (a.size() == 2 && a[0] == "pak-ls") {
		for (auto &p : unpack(load(a[1]), tail)) say("{:>12}  {}", p.body.size(), p.name());
	} else if (a.size() >= 6 && a[0] == "pak-set" && a[a.size() - 2] == "-o" && a.size() % 2 == 0) {
		auto files = unpack(load(a[1]), tail);
		for (std::size_t i = 2; i + 2 < a.size(); i += 2) {
			std::vector<Pak *> hits;
			for (auto &p : files) {
				std::string n = lower(p.name());
				if (lower(a[i]) == n || lower(a[i]) == n.substr(n.rfind('/') + 1)) hits.push_back(&p);
			}
			if (hits.size() != 1) fail("{}: {} matches in {}", a[i], hits.size(), a[1]);
			hits[0]->body = load(a[i + 1]);
			hits[0]->padding.assign((64 - hits[0]->body.size() % 64) % 64, 0);
		}
		Bytes out;
		for (auto &p : files) {
			u32 n = static_cast<u32>(p.body.size());
			out.insert(out.end(), p.header.begin(), p.header.begin() + 252);
			for (int i = 0; i < 4; i++) out.push_back(static_cast<u8>(n >> 8 * i));
			out.insert(out.end(), p.body.begin(), p.body.end());
			out.insert(out.end(), p.padding.begin(), p.padding.end());
		}
		out.insert(out.end(), tail.begin(), tail.end());
		save(a.back(), out);
	} else {
		say("irxme disc ls game.iso [FOLDER]                    e.g. DATA.CVM/FIELD/SCRIPT\n"
		    "irxme disc get game.iso PATH OUT\n"
		    "irxme disc build GAME game.iso MODS OUT             a disc image with the mods in it, for a PS3\n"
		    "irxme disc kit GAME OUT                             what the PS3 launcher adds to this game, to build it\n"
		    "irxme disc map GAME game.iso MODS disc.map          the list the PS3 launcher makes by itself, for tests\n"
		    "irxme disc hdd GAME MODS IMAGE.DAT [GB]             a PS2 hard disk with the mods on it, for the same\n"
		    "irxme disc entries game.iso                          Ratchet & Clank: what is where\n"
		    "irxme disc entry game.iso POSITION OUT               Ratchet & Clank: get one, e.g. 38f6\n"
		    "irxme disc unwad FILE OUT, irxme disc wad FILE OUT   Ratchet & Clank: unpack, pack\n"
		    "irxme disc pak-ls ARCHIVE\n"
		    "irxme disc pak-set ARCHIVE NAME FILE [NAME FILE...] -o OUT");
		return 2;
	}
	return 0;
}
