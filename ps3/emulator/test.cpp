// Tests disc.hpp on a PC: a made-up disc with many files, and what happens when something is missing. With a real one:
//   test FOLDER game.iso with-mods.iso      FOLDER is the PS3's hard drive, with irxme/disc.map. Compares everything.
#include "disc.hpp"
#include "../../include/irxme/vfs.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace discmap;
using Bytes = std::vector<u8>;
static bool good = true;
static void check(bool ok, const char *what) { std::printf("%s %s\n", ok ? "PASS" : "FAIL", what); good &= ok; }

struct Image {                                            // a large one, copied often: keeps only the sectors that changed
	std::shared_ptr<const Bytes> base;
	std::map<u32, Bytes> changed;
	Image(Bytes b) : base(std::make_shared<const Bytes>(std::move(b))) {}
	std::size_t size() const { return base->size(); }
	const u8 *sector(u32 n) const { auto c = changed.find(n); return c == changed.end() ? &(*base)[n * std::size_t{512}] : c->second.data(); }
	u8 *change(u32 n) { const u8 *p = sector(n); return changed.try_emplace(n, p, p + 512).first->second.data(); }
	bool operator==(const Image &o) const
	{
		if (base != o.base) return false;
		for (auto *m : { &changed, &o.changed }) for (auto &[n, b] : *m) if (std::memcmp(sector(n), o.sector(n), 512)) return false;
		return true;
	}
};
struct Stick {                                            // a USB drive: what it answers, strictly, and what can go wrong
	Image b;
	int not_ready = 0, commands_left = -1;                   // no at first, and then pulled out
	u32 sector_size = 512, writes = 0;
	bool fails = false, wrong = false;                       // every write fails; broke the rules
	std::vector<u32> written;
	enum { COMMAND, DATA, STATUS } next = COMMAND;
	u32 tag = 0, at = 0, size = 0; u8 op = 0, status = 0;
	static u32 little(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<u32>(p[3]) << 24; }
	int bulk(bool in, u8 *p, u32 n)
	{
		if (!commands_left) return -1;
		if (next == COMMAND) {
			if (in || n != 31 || little(p) != 0x43425355) { wrong = true; return -1; }
			if (commands_left > 0) commands_left--;
			tag = little(p + 4); size = little(p + 8); op = p[15]; status = 0;
			at = static_cast<u32>(p[17]) << 24 | p[18] << 16 | p[19] << 8 | p[20];
			if (op == 0 && not_ready) { not_ready--; status = 1; }
			if (op == 0x2A && fails) status = 1;
			if ((op == 0x28 || op == 0x2A) && (size != 512 || p[23] != 1 || (at + 1) * std::size_t{512} > b.size())) { wrong = true; return -1; }
			next = size ? DATA : STATUS;
			return 31;
		}
		if (next == DATA) {
			if (n != size || in != (op != 0x2A)) { wrong = true; return -1; }
			if (op == 0x28) std::memcpy(p, b.sector(at), n);
			else if (op == 0x2A) { if (!status) { std::memcpy(b.change(at), p, n); writes++; written.push_back(at); } }
			else if (op == 0x25) { std::memset(p, 0, n); p[6] = static_cast<u8>(sector_size >> 8); p[7] = static_cast<u8>(sector_size); }
			else std::memset(p, 0, n);
			next = STATUS;
			return static_cast<int>(n);
		}
		if (!in || n != 13) { wrong = true; return -1; }
		std::memset(p, 0, 13);
		std::memcpy(p, "USBS", 4);
		for (int i = 0; i < 4; i++) p[4 + i] = static_cast<u8>(tag >> 8 * i);
		p[12] = status; next = COMMAND;
		return 13;
	}
};

struct Memory {                                           // the hard drive, in memory
	std::map<std::string, Bytes> files;
	std::vector<Bytes *> handles = std::vector<Bytes *>(8);
	int most = 0;
	int writes_left = -1;                                    // then the power fails
	std::vector<Stick *> sticks;
	Bytes game = Bytes(discsave::MEMORY);                    // the game's memory as the emulator sees it
	const volatile u8 *memory() { return game.data(); }
	bool usb_start() { return true; }
	u32 usb_drives() { u32 n = 0; for (u32 i = 0; i < sticks.size(); i++) n |= (sticks[i] != nullptr) << i; return n; }
	int usb_bulk(u32 d, bool in, u8 *p, u32 n) { return sticks[d]->bulk(in, p, n); }
	void pause() {}
	int open(const char *name)
	{
		auto f = files.find(name);
		auto h = std::ranges::find(handles, nullptr);
		if (f == files.end() || h == handles.end()) return -6;
		*h = &f->second;
		most = std::max<int>(most, static_cast<int>(8 - std::ranges::count(handles, nullptr)));
		return static_cast<int>(h - handles.begin());
	}
	int open_map() { return open(MAP); }
	void close(int f) { handles[f] = nullptr; }
	int read(int f, u64 at, u8 *to, int size)
	{
		const Bytes &b = *handles[f];
		if (at >= b.size()) return 0;
		const u64 n = std::min<u64>(static_cast<u64>(size), b.size() - at);
		std::memcpy(to, &b[at], n);
		return static_cast<int>(n);
	}
	int image(int f, u64 at, u8 *to, int size) { return read(f, at, to, size); }
	int write(int f, u64 at, const u8 *from, int size)        // can't make a file longer, like the emulator's
	{
		Bytes &b = *handles[f];
		if (!writes_left || at + static_cast<u64>(size) > b.size()) return -5;
		if (writes_left > 0) writes_left--;
		std::memcpy(&b[at], from, static_cast<std::size_t>(size));
		return size;
	}
};
static void put(Bytes &b, std::size_t at, u32 v) { for (int i = 0; i < 4; i++) b[at + i] = static_cast<u8>(v >> (24 - 8 * i)); }

static void made_up()
{
	std::mt19937 dice(7);
	auto random = [&](std::size_t n) { Bytes b(n); for (auto &x : b) x = static_cast<u8>(dice()); return b; };
	Memory m;
	constexpr u32 IMAGE = 1000, FILES = 1500;                // more than five pages of ranges
	Bytes iso = random(IMAGE * SECTOR), want = iso, names(1), map(PAGE + 6 * PAGE);
	struct R { u32 sector, bytes, path, from; };
	std::vector<R> ranges;
	u32 at = 20;
	for (u32 i = 0; i < FILES; i++) {
		const bool inside = i % 7 == 0;
		at += dice() % 3;
		const Bytes data = random(1 + dice() % 5000);
		const u32 n = (static_cast<u32>(data.size()) + SECTOR - 1) / SECTOR;
		if (want.size() < (at + n) * std::size_t{SECTOR}) want.resize((at + n) * std::size_t{SECTOR});
		std::fill_n(want.begin() + at * std::size_t{SECTOR}, n * std::size_t{SECTOR}, u8{0});
		std::ranges::copy(data, want.begin() + at * std::size_t{SECTOR});
		R r{ at, static_cast<u32>(data.size()), 0, 0 };
		if (inside) {
			while (map.size() % SECTOR) map.push_back(0);
			r.from = static_cast<u32>(map.size() / SECTOR);
			map.insert(map.end(), data.begin(), data.end());
		} else {
			const std::string name = "irxme/mods/game/" + std::to_string(i);
			r.path = static_cast<u32>(names.size());
			names.insert(names.end(), name.begin(), name.end()); names.push_back(0);
			m.files[name] = data;
		}
		ranges.push_back(r);
		at += n;
	}
	want.resize(want.size() + 5 * SECTOR);
	put(map, 0, static_cast<u32>(MAGIC >> 32)); put(map, 4, static_cast<u32>(MAGIC)); put(map, 8, VERSION); put(map, 12, static_cast<u32>(want.size() / SECTOR));
	put(map, 20, static_cast<u32>(iso.size())); put(map, 24, FILES); put(map, 28, PAGE); put(map, 32, static_cast<u32>(map.size()));
	std::copy_n(iso.begin() + 16 * SECTOR, SECTOR, map.begin() + SECTOR);
	for (std::size_t i = 0; i < ranges.size(); i++) { u32 v[] = { ranges[i].sector, ranges[i].bytes, ranges[i].path, ranges[i].from }; for (int k = 0; k < 4; k++) put(map, PAGE + i * 16 + k * 4, v[k]); }
	map.insert(map.end(), names.begin(), names.end());
	m.files[MAP] = map; m.files["iso"] = iso;

	auto fresh = [&] { std::ranges::fill(m.handles, nullptr); return m.open("iso"); };
	auto state = std::make_unique<State>();
	Disc<Memory> d{ *state, m };
	int iso_file = fresh();
	check(d.start(iso_file, iso.size()) == want.size(), "the disc gets its new size");
	bool same = true;
	for (int i = 0; i < 20000 && same; i++) {
		const u64 from = dice() % want.size(), n = std::min<u64>(1 + dice() % (i % 2 ? 3000 : 90000), want.size() - from);
		Bytes b(n + 1, 0xA5);
		same = d.read(iso_file, from, b.data(), static_cast<int>(n)) == static_cast<int>(n) && std::equal(b.begin(), b.end() - 1, want.begin() + static_cast<long>(from)) && b[n] == 0xA5;
	}
	check(same, "20000 reads from a disc with 1500 files");
	check(m.most <= 3, "never more than three files open");

	const R &r = *std::ranges::find_if(ranges, [](auto &x) { return x.path && x.bytes > 3000; });
	const std::string name = reinterpret_cast<const char *>(&names[r.path]);
	Bytes b(SECTOR * 3), kept = m.files[name];
	d.read(iso_file, want.size() - SECTOR, b.data(), 1);       // something else is open now
	state->have_name = 0; if (state->file_open) m.close(state->file); state->file_open = false;
	m.files.erase(name);
	check(d.read(iso_file, u64{r.sector} * SECTOR, b.data(), 100) < 0, "a deleted mod is an error, not a hang");
	m.files[name] = Bytes(kept.begin(), kept.begin() + 100);
	check(d.read(iso_file, u64{r.sector} * SECTOR, b.data(), 200) == 200 && std::equal(b.begin(), b.begin() + 100, kept.begin()) && !b[100] && !b[199], "a mod that became shorter ends with zeros");
	m.files[name] = kept;

	auto refused = [&](const char *what) {
		*state = {};
		iso_file = fresh();
		Bytes x(SECTOR);
		const Bytes &now = m.files["iso"];
		check(d.start(iso_file, now.size()) == now.size() && !state->on && d.read(iso_file, 30 * SECTOR, x.data(), SECTOR) == static_cast<int>(SECTOR)
			&& std::equal(x.begin(), x.end(), now.begin() + 30 * SECTOR) && std::ranges::count(m.handles, nullptr) == 7, what);
	};
	m.files["iso"].resize(iso.size() - SECTOR); refused("a game of another size runs without mods");
	m.files["iso"] = iso; m.files["iso"][16 * SECTOR + 40] ^= 1; refused("another game of the same size runs without mods");
	m.files["iso"] = iso; m.files[MAP][11] = 9; refused("a list of another version is ignored");
	m.files[MAP] = Bytes(map.begin(), map.begin() + 3000); refused("an unfinished list is ignored");
	m.files.erase(MAP); refused("without a list nothing changes");
}

/* discfs.irx's side of save.hpp, with a disc that fails now and then, or does something twice. */
struct Game {
	Disc<Memory> &d;
	int iso;
	u32 first;
	int trouble = 0;                                         // one in so many
	std::mt19937 dice{ 3 };
	u8 b[SECTOR];
	int late = 0;                                            // one in so many times the emulator doesn't see everything yet
	bool file(u32 sector, void *p, u32 n) { return d.read(iso, u64{first} * SECTOR + u64{sector} * 512, static_cast<u8 *>(p), static_cast<int>(n * 512)) == static_cast<int>(n * 512); }
	u32 settle(const void *p, u32 size)
	{
		constexpr u32 AT = 0x54300;
		if (late && dice() % static_cast<u32>(late) == 0) size = dice() % size;
		std::memcpy(&d.host.game[AT], p, size);
		return AT;
	}
	const u8 *ask(u32 n)
	{
		const bool odd = trouble && dice() % static_cast<u32>(trouble) == 0, twice = dice() % 2;
		if (odd && !twice) return nullptr;
		for (int i = 0; i <= odd; i++) d.read(iso, u64{first + n} * SECTOR, b, SECTOR);
		return b;
	}
};
struct Saves {
	discsave::Writer<Game> to;
	std::unique_ptr<discsave::Block> block = std::make_unique<discsave::Block>();
	discsave::Gather<Game> gather{ to.disc };
	Saves(Game &g) : to{ g } { gather.begin(block.get()); }
	bool read(u32 sector, void *p, u32 n) { return gather.read(sector, p, n); }
	bool write(u32 sector, const void *p, u32 n) { return gather.write(sector, p, n); }
	bool flush() { return gather.flush(); }
	bool now(u32 sector, const void *p, u32 n) { gather.failed = false; return write(sector, p, n) && flush(); }
	void way(bool block_too) { gather.slow = 0; gather.failed = false; gather.block = nullptr; if (block_too) gather.begin(block.get()); }
};
struct Plain {                                            // the file itself, to make it
	Bytes &b;
	bool read(u32 s, void *p, u32 n) { std::memcpy(p, &b[s * std::size_t{512}], n * std::size_t{512}); return true; }
	bool write(u32 s, const void *p, u32 n) { std::memcpy(&b[s * std::size_t{512}], p, n * std::size_t{512}); return true; }
	bool flush() { return true; }
};
static void saving()
{
	namespace vfs = irxme::vfs;
	std::mt19937 dice(11);
	constexpr u32 IMAGE = 100;
	Memory m;
	Bytes iso(IMAGE * SECTOR), map(3 * PAGE), file(1 << 20);
	for (auto &x : iso) x = static_cast<u8>(dice());
	const std::string path = "irxme/mods/game/overlay.vfs";
	put(map, 0, static_cast<u32>(MAGIC >> 32)); put(map, 4, static_cast<u32>(MAGIC)); put(map, 8, VERSION); put(map, 12, IMAGE + discsave::SECTORS);
	put(map, 20, static_cast<u32>(iso.size())); put(map, 24, 1); put(map, 28, PAGE); put(map, 32, 2 * PAGE); put(map, 36, IMAGE); put(map, 40, 1);
	std::copy_n(iso.begin() + 16 * SECTOR, SECTOR, map.begin() + SECTOR);
	put(map, PAGE, 50); put(map, PAGE + 4, SECTOR); put(map, PAGE + 12, 1);
	std::ranges::copy(path, map.begin() + 2 * PAGE + 1);
	auto table = std::make_unique<vfs::Table>();
	Plain plain{ file };
	vfs::Vfs<Plain> maker{ plain, *table };
	check(!maker.format(2048), "makes an overlay.vfs");
	m.files[MAP] = map; m.files["iso"] = iso; m.files[path] = file;

	const int f = m.open("iso");
	auto state = std::make_unique<State>();
	Disc<Memory> d{ *state, m };
	check(d.start(f, iso.size()) == (IMAGE + discsave::SECTORS) * u64{SECTOR} && state->save == IMAGE, "the disc gets sectors for saving");
	Game game{ d, f, IMAGE, 0, std::mt19937(3), {} };
	Saves saves{ game };
	check(saves.to.ready(), "the patch answers");

	Bytes sector(512);
	bool same = true;
	auto sectors = [&](int times, int trouble, const char *what) {
		for (int i = 0; i < times && same; i++) {
			const u32 kind = dice() % 4, at = dice() % 2048;
			for (auto &x : sector) x = static_cast<u8>(kind == 0 ? dice() : kind == 1 ? 32 + dice() % 90 : kind == 2 ? 0 : (dice() % 20 ? x : dice()));
			game.trouble = i % 3 == 2 ? trouble : 0;
			same = saves.now(at, sector.data(), 1) && std::equal(sector.begin(), sector.end(), m.files[path].begin() + at * 512);
		}
		game.trouble = 0;
		check(same, what);
	};
	saves.way(false); sectors(300, 2000, "300 sectors two bytes at a time, with lost and doubled reads");
	saves.way(true); sectors(300, 20, "300 sectors from the game's memory, with lost and doubled reads");
	check(!saves.gather.slow, "and never the slow way");
	game.late = 3; sectors(300, 2000, "300 sectors when the memory is often out of date");
	saves.way(true); game.late = 1; sectors(100, 2000, "100 sectors when it always is");
	check(saves.gather.slow, "that is noticed, and goes the slow way");
	game.late = 0; saves.way(true);
	{
		Bytes now = m.files[path], got(12 * 512);               // anything at all in any order, against a plain copy
		for (int i = 0; i < 3000 && same; i++) {
			const u32 n = 1 + dice() % 12, at = dice() % 40;
			if (dice() % 2) { for (u32 k = 0; k < n * 512; k++) now[at * 512 + k] = static_cast<u8>(dice()); same = saves.write(at, &now[at * 512], n); }
			else if (dice() % 9) same = saves.read(at, got.data(), n) && std::equal(got.begin(), got.begin() + n * 512, now.begin() + at * 512);
			else same = saves.flush() && m.files[path] == now;
		}
		check(same && saves.flush() && m.files[path] == now, "what still waits is read too, and nothing gets lost");
		for (u32 address : { discsave::MEMORY - 256u, 0u }) d.read(f, u64{IMAGE + discsave::BLOCK + address / 256} * SECTOR, got.data(), SECTOR);
		check(m.files[path] == now, "a command without a block writes nothing");
	}

	m.files[path] = file;
	const std::string text = "[settings]\nspeed = 2\nname = \"someone\"\nlist = [ 1, 2, 3 ]\n";
	auto save = [&](const std::string &name, const Bytes &what) {
		auto t = std::make_unique<vfs::Table>();
		vfs::Vfs<Saves> fs{ saves, *t };
		vfs::File *x = nullptr;
		if (fs.mount(2048) || fs.create(name.c_str(), x)) return false;
		return fs.write(*x, 0, what.data(), static_cast<u32>(what.size())) == static_cast<int>(what.size()) && !fs.finish(*x);
	};
	auto load = [&](const std::string &name) {
		auto t = std::make_unique<vfs::Table>();
		Plain direct{ m.files[path] };
		vfs::Vfs<Plain> fs{ direct, *t };
		Bytes b;
		if (fs.mount(2048)) return Bytes{ 'b', 'a', 'd' };
		if (vfs::File *x = fs.find(name.c_str())) { b.resize(x->size); fs.read(*x, 0, b.data(), x->size); }
		return b;
	};
	const Bytes small(text.begin(), text.end());
	saves.gather.asked = 0;
	check(save("settings.toml", small) && load("settings.toml") == small, "a settings file is saved and read again");
	std::printf("     %zu bytes took %u reads", small.size(), saves.gather.asked);
	Bytes changed = small; changed[19] = '3';
	saves.gather.asked = 0;
	check((std::puts(""), save("settings.toml", changed)) && load("settings.toml") == changed, "and changed");
	Bytes large(20000);
	for (auto &x : large) x = static_cast<u8>(dice());
	saves.gather.asked = 0;
	check(save("folder/large.bin", large) && load("folder/large.bin") == large && load("settings.toml") == changed, "a file with 20000 random bytes");
	std::printf("     took %u reads\n", saves.gather.asked);
	{
		auto t = std::make_unique<vfs::Table>();                // like a mod that writes single letters
		vfs::Vfs<Saves> fs{ saves, *t };
		vfs::File *x = nullptr;
		saves.gather.asked = 0;
		bool all = !fs.mount(2048) && !fs.create("letters.bin", x);
		for (u32 i = 0; i < 3000 && all; i++) all = fs.write(*x, i, &large[i], 1) == 1;
		check(all && !fs.finish(*x) && load("letters.bin") == Bytes(large.begin(), large.begin() + 3000), "3000 bytes, each one by itself");
		std::printf("     took %u reads\n", saves.gather.asked);
	}

	const Bytes before = m.files[path];
	bool whole = true;
	int old = 0, fresh = 0;
	for (int n = 0; n < 12 && whole; n++) {                  // the power fails after n sectors
		m.files[path] = before; m.writes_left = n; saves.way(n % 2); saves.gather.failed = false;
		save("settings.toml", small);
		m.writes_left = -1;
		const Bytes now = load("settings.toml");
		whole = (now == changed || now == small) && load("folder/large.bin") == large;
		(now == small ? fresh : old)++;
	}
	saves.way(true);
	check(whole && old && fresh, "a power failure at any point leaves the old file or the new one");

	m.files[path] = Bytes(before.begin(), before.begin() + 64 * 1024);
	check(!saves.now(200, sector.data(), 1) && !saves.flush() && m.files[path].size() == 64 * 1024, "a sector the file doesn't have is an error");
	state->have_name = 0; if (state->file_open) m.close(state->file); state->file_open = false;
	const Bytes untouched = m.files[path];
	Bytes many(4 * SECTOR, 1);
	d.read(f, u64{IMAGE + discsave::WRITE} * SECTOR, many.data(), static_cast<int>(many.size()));
	check(m.files[path] == untouched && std::ranges::all_of(many, [](u8 x) { return !x; }), "reading many sectors at once is no command");
	state->have_name = 0; if (state->file_open) m.close(state->file); state->file_open = false;
	m.files.erase(path);
	check(!saves.to.ready() && !saves.now(40, sector.data(), 1) && saves.read(0, many.data(), 4) && !many[0], "without the file nothing can be saved, and nothing breaks");
	check(d.read(f, 99 * SECTOR, many.data(), SECTOR) == static_cast<int>(SECTOR) && std::equal(many.begin(), many.begin() + SECTOR, iso.begin() + 99 * SECTOR), "the game's own sectors are as before");
}

/* A FAT drive with irxme/saves/game/overlay.vfs on it. */
struct Format { const char *what; bool wide; u32 partition, per_cluster, piece; bool long_names, full_folders; };      // piece: clusters in a row, 0: all
static Bytes format(const Format &f, const Bytes &file, std::vector<u32> &sectors)
{
	const u32 clusters = f.wide ? 66000 : 5000, width = f.wide ? 4 : 2, table = ((clusters + 2) * width + 511) / 512;
	const u32 reserved = f.wide ? 32 : 1, root = f.wide ? 0 : 32, before = reserved + 2 * table + root, all = before + clusters * f.per_cluster;
	Bytes b((f.partition + all) * std::size_t{512});
	auto le = [&](std::size_t at, u32 v, int n) { for (int i = 0; i < n; i++) b[at + i] = static_cast<u8>(v >> 8 * i); };
	if (f.partition) { b[446 + 4] = f.wide ? 0x0C : 0x06; le(446 + 8, f.partition, 4); le(446 + 12, all, 4); b[510] = 0x55; b[511] = 0xAA; }
	const std::size_t v = f.partition * std::size_t{512};
	b[v] = 0xEB; le(v + 11, 512, 2); b[v + 13] = static_cast<u8>(f.per_cluster); le(v + 14, reserved, 2); b[v + 16] = 2; b[v + 21] = 0xF8;
	le(v + 17, root * 16, 2); if (all < 65536) le(v + 19, all, 2); else le(v + 32, all, 4);
	if (f.wide) { le(v + 36, table, 4); le(v + 44, 2, 4); } else le(v + 22, table, 2);
	b[v + 510] = 0x55; b[v + 511] = 0xAA;
	auto link = [&](u32 c, u32 to) { for (u32 t = 0; t < 2; t++) le(v + (reserved + t * table) * std::size_t{512} + c * width, f.wide ? to | 0xA0000000 : to, static_cast<int>(width)); };      // the upper 4 bits mean nothing
	auto sector_of = [&](u32 c) { return f.partition + before + (c - 2) * f.per_cluster; };
	u32 fresh = 3;
	if (f.wide) link(2, 0x0FFFFFFF);
	u32 folder = f.wide ? 2 : 0, slot = 0, slots = (folder ? f.per_cluster : root) * 16;
	auto entry = [&] {
		if (slot == slots) { link(folder, fresh); folder = fresh++; link(folder, 0x0FFFFFFF); slot = 0; }
		return (folder ? sector_of(folder) : f.partition + reserved + 2 * table) * std::size_t{512} + 32 * slot++;
	};
	auto add = [&](const char *name, u8 kind, u32 first, u32 size) {
		const std::string n = name;
		std::size_t longer = 0;
		if (f.long_names) {
			const std::size_t e = longer = entry();
			b[e] = 0x41; b[e + 11] = 0x0F;
			for (u32 i = 0; i < 13; i++) le(e + (i < 5 ? 1 + 2 * i : i < 11 ? 14 + 2 * (i - 5) : 28 + 2 * (i - 11)), i < n.size() ? static_cast<u8>(n[i]) : i == n.size() ? 0 : 0xFFFF, 2);
		}
		const std::size_t e = entry();
		std::memset(&b[e], ' ', 11);
		const std::size_t dot = std::min(n.find('.'), n.size());
		for (std::size_t i = 0; i < dot; i++) b[e + i] = static_cast<u8>(std::toupper(n[i]));
		for (std::size_t i = dot + 1; i < n.size(); i++) b[e + 8 + i - dot - 1] = static_cast<u8>(std::toupper(n[i]));
		if (f.long_names) {                                     // then only the long name is right
			std::memcpy(&b[e], "QX~1", 4);
			b[e] = static_cast<u8>('A' + first % 26);
			u8 sum = 0;
			for (u32 i = 0; i < 11; i++) sum = static_cast<u8>((sum >> 1 | sum << 7) + b[e + i]);
			b[longer + 13] = sum;
		}
		b[e + 11] = kind; le(e + 26, first & 0xFFFF, 2); le(e + 20, first >> 16, 2); le(e + 28, size, 4);
	};
	auto fill = [&] { if (f.full_folders) for (int i = 0; i < 100; i++) { const std::size_t e = entry(); std::memcpy(&b[e], "OTHER   TXT", 11); b[e] = i % 3 ? 'O' : 0xE5; b[e + 11] = 0x20; } };
	for (const char *name : { "irxme", "saves", "game" }) {
		fill();
		const u32 c = fresh++, up = folder == 2 || name[0] == 'i' ? 0 : folder;
		add(name, 0x10, c, 0); link(c, 0x0FFFFFFF);
		folder = c; slot = 0; slots = f.per_cluster * 16;
		for (u32 i = 0; i < 2; i++) { const std::size_t e = entry(); std::memset(&b[e], ' ', 11); std::memset(&b[e], '.', i + 1); b[e + 11] = 0x10; le(e + 26, i ? up : c, 2); }
	}
	fill();
	const u32 n = static_cast<u32>((file.size() + f.per_cluster * 512 - 1) / (f.per_cluster * 512));
	u32 c = fresh + 200, last = 0;
	const u32 first = c;
	for (u32 i = 0; i < n; i++, c++) {
		if (f.piece && i && i % f.piece == 0) c += 3;
		if (last) link(last, c);
		for (u32 k = 0; k < f.per_cluster && sectors.size() < file.size() / 512; k++) {
			std::copy_n(&file[sectors.size() * 512], 512, &b[(sector_of(c) + k) * std::size_t{512}]);
			sectors.push_back(sector_of(c) + k);
		}
		last = c;
	}
	link(last, 0x0FFFFFFF);
	add("overlay.vfs", 0x20, first, static_cast<u32>(file.size()));
	return b;
}
static void usb_saving()
{
	namespace vfs = irxme::vfs;
	constexpr u32 IMAGE = 100;
	Bytes iso(IMAGE * SECTOR, 5), map(3 * PAGE), file(1 << 20);
	const std::string copy = "irxme/usb.vfs", there = "irxme/saves/game/overlay.vfs";
	put(map, 0, static_cast<u32>(MAGIC >> 32)); put(map, 4, static_cast<u32>(MAGIC)); put(map, 8, VERSION); put(map, 12, IMAGE + discsave::SECTORS);
	put(map, 20, static_cast<u32>(iso.size())); put(map, 24, 1); put(map, 28, PAGE); put(map, 32, 2 * PAGE); put(map, 36, IMAGE); put(map, 40, 1); put(map, 44, 100);
	std::copy_n(iso.begin() + 16 * SECTOR, SECTOR, map.begin() + SECTOR);
	put(map, PAGE, 50); put(map, PAGE + 4, SECTOR); put(map, PAGE + 12, 1);
	std::ranges::copy(copy, map.begin() + 2 * PAGE + 1);
	std::ranges::copy(there, map.begin() + 2 * PAGE + 100);
	auto table = std::make_unique<vfs::Table>();
	Plain plain{ file };
	vfs::Vfs<Plain> maker{ plain, *table };
	maker.format(2048);

	struct Run {
		Memory m; int f; std::unique_ptr<State> state = std::make_unique<State>(); Disc<Memory> d{ *state, m }; Game game; Saves saves;
		Run(const Bytes &map, const Bytes &iso, const std::string &copy, const Bytes &file, std::vector<Stick *> sticks) : game{ d, 0, IMAGE, 0, std::mt19937(3), {} }, saves{ game }
		{
			m.files[MAP] = map; m.files["iso"] = iso; m.files[copy] = file; m.sticks = sticks;
			f = m.open("iso"); d.start(f, iso.size()); game.iso = f;
		}
		bool save(const char *text)
		{
			auto t = std::make_unique<vfs::Table>();
			vfs::Vfs<Saves> fs{ saves, *t };
			vfs::File *x = nullptr;
			if (!saves.to.ready() || fs.mount(2048) || fs.create("settings.toml", x)) return false;
			return fs.write(*x, 0, text, static_cast<u32>(std::strlen(text))) == static_cast<int>(std::strlen(text)) && !fs.finish(*x);
		}
	};
	auto on_drive = [&](const Stick &s, const std::vector<u32> &sectors) { Bytes b; for (u32 x : sectors) b.insert(b.end(), s.b.sector(x), s.b.sector(x) + 512); return b; };

	const Format formats[] = {
		{ "FAT32 with a partition", true, 2048, 8, 0, false, false }, { "FAT32 without one, long names, file in pieces", true, 0, 1, 100, true, true },
		{ "FAT32, full folders", true, 63, 2, 0, false, true }, { "FAT16", false, 0, 4, 0, false, false }, { "FAT16 with a partition, long names, pieces", false, 128, 8, 10, true, true } };
	for (auto &f : formats) {
		std::vector<u32> sectors;
		Stick s{ format(f, file, sectors) }; s.not_ready = 3;
		const Image before = s.b;
		Run r(map, iso, copy, file, { nullptr, &s });
		bool ok = r.save("speed = 2\n") && r.save("speed = 3\n") && !s.wrong && s.writes;
		ok = ok && on_drive(s, sectors) == r.m.files[copy] && r.m.files[copy] != file;
		for (u32 x : s.written) ok = ok && std::ranges::find(sectors, x) != sectors.end();
		Image rest = s.b;                                       // nothing but the file has changed
		for (u32 x : sectors) std::copy_n(before.sector(x), 512, rest.change(x));
		check(ok && rest == before, f.what);
	}

	std::vector<u32> sectors;
	const Image image = format(formats[0], file, sectors);
	auto refused = [&](const char *what, Stick s, bool untouched = true) {
		Run r(map, iso, copy, file, { &s });
		const bool saved = r.save("speed = 2\n"), again = r.save("speed = 2\n");
		u8 b[SECTOR];
		check(!saved && !again && !r.saves.to.ready() && !s.wrong && (!untouched || (s.b == image && r.m.files[copy] == file)) && r.d.read(r.f, 99 * SECTOR, b, SECTOR) == static_cast<int>(SECTOR) && b[0] == 5, what);
	};
	{
		Run r(map, iso, copy, file, {});
		check(!r.save("speed = 2\n") && r.m.files[copy] == file, "no drive: an error, and nothing is saved on the PS3 instead");
	}
	Stick s{ image };
	s.fails = true; refused("a drive that can't be written", s); s.fails = false;
	s.sector_size = 4096; refused("a drive with large sectors is left alone", s); s.sector_size = 512;
	s.not_ready = 1000; refused("a drive that never gets ready", s); s.not_ready = 0;
	{
		Stick o{ image };
		o.b.change(sectors[0])[20] ^= 1;
		const Image was = o.b;
		Run r(map, iso, copy, file, { &o });
		check(!r.save("speed = 2\n") && o.b == was && r.m.files[copy] == file, "another drive, or other saves: left alone");
		Stick right{ image };
		Run two(map, iso, copy, file, { &o, &right });
		check(two.save("speed = 2\n") && o.b == was && on_drive(right, sectors) == two.m.files[copy], "of two drives, the right one");
	}
	{
		std::vector<u32> x;
		Stick many{ format({ "", true, 0, 1, 20, false, false }, file, x) };
		const Image was = many.b;
		Run r(map, iso, copy, file, { &many });
		check(!r.save("speed = 2\n") && many.b == was, "a file in too many pieces is left alone");
	}
	{
		std::mt19937 dice(5);
		bool ok = true;
		for (int i = 0; i < 300 && ok; i++) {                  // damaged tables and folders: never a hang, never a write outside the file
			Stick bad{ image };
			for (int k = 0; k < 40; k++) bad.b.change(2048 + dice() % (32 + 2 * 516 + 64))[dice() % 512] = static_cast<u8>(dice());
				Run r(map, iso, copy, file, { &bad });
			r.save("speed = 2\n");
			for (u32 x : bad.written) ok = ok && std::ranges::find(sectors, x) != sectors.end();
		}
		check(ok, "300 damaged drives: nothing is written outside of the file");
	}
	bool whole = true; int old = 0, fresh = 0;
	for (int n = 0; n < 400 && whole && fresh < 3; n++) {     // pulled out after n commands
		Stick p{ image }; p.commands_left = n;
		Run r(map, iso, copy, file, { &p });
		const bool saved = r.save("speed = 2\n");
		auto t = std::make_unique<vfs::Table>();
		Bytes d = on_drive(p, sectors);
		Plain direct{ d }; vfs::Vfs<Plain> look{ direct, *t };
		whole = !look.mount(2048);
		const bool has = whole && look.find("settings.toml");
		whole = whole && (!saved || has);
		(has ? fresh : old)++;
	}
	check(whole && old && fresh, "pulled out at any point: the drive has the old saves or the new ones");
}

struct Drive {
	std::string folder;
	std::FILE *files[8] = {};
	int open(const char *name)
	{
		for (int i = 0; i < 8; i++) if (!files[i]) return (files[i] = std::fopen(name[0] == '/' ? name : (folder + "/" + name).c_str(), "rb")) ? i : -6;
		return -1;
	}
	const volatile u8 *memory() { return nullptr; }
	int open_map() { return open(MAP); }
	void close(int f) { std::fclose(files[f]); files[f] = nullptr; }
	int read(int f, u64 at, u8 *to, int size) { fseeko(files[f], static_cast<off_t>(at), SEEK_SET); return static_cast<int>(std::fread(to, 1, static_cast<std::size_t>(size), files[f])); }
	int image(int f, u64 at, u8 *to, int size) { return read(f, at, to, size); }
	int write(int, u64, const u8 *, int) { return -5; }
	bool usb_start() { return false; }
	u32 usb_drives() { return 0; }
	int usb_bulk(u32, bool, u8 *, u32) { return -1; }
	void pause() {}
};
static void real(const char *folder, const char *game, const char *expected)
{
	Drive drive{ folder };
	auto state = std::make_unique<State>();
	Disc<Drive> d{ *state, drive };
	const int iso = drive.open(game), want = drive.open(expected);
	if (iso < 0 || want < 0) return check(false, "opens the images");
	auto size = [&](int f) { fseeko(drive.files[f], 0, SEEK_END); return static_cast<u64>(ftello(drive.files[f])); };
	const u64 total = d.start(iso, size(iso));
	check(state->on && (state->save ? u64{state->save} * SECTOR : total) == size(want), "the real disc gets its new size");
	Bytes a(4 << 20), b(4 << 20);
	u64 at = 0;
	for (bool same = true; at < size(want) && same; at += a.size()) {
		const int n = static_cast<int>(std::min<u64>(a.size(), size(want) - at));
		same = d.read(iso, at, a.data(), n) == n && drive.read(want, at, b.data(), n) == n && !std::memcmp(a.data(), b.data(), static_cast<std::size_t>(n));
		if (!same) { std::printf("differs near sector %llu\n", static_cast<unsigned long long>(at / SECTOR)); return check(false, "the whole real disc is the same"); }
	}
	check(total > 0, "the whole real disc is the same");
}

int main(int argc, char **argv)
{
	made_up();
	saving();
	usb_saving();
	if (argc > 3) real(argv[1], argv[2], argv[3]);
	std::puts(good ? "all good" : "something is wrong");
	return !good;
}
