// Tests disc.hpp on a PC: a made-up disc with many files, and what happens when something is missing. With a real one:
//   test FOLDER game.iso with-mods.iso      FOLDER is the PS3's hard drive, with irxme/disc.map. Compares everything.
#include "disc.hpp"
#include <algorithm>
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

struct Memory {                                           // the hard drive, in memory
	std::map<std::string, Bytes> files;
	std::vector<const Bytes *> handles = std::vector<const Bytes *>(8);
	int most = 0;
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

struct Drive {
	std::string folder;
	std::FILE *files[8] = {};
	int open(const char *name)
	{
		for (int i = 0; i < 8; i++) if (!files[i]) return (files[i] = std::fopen(name[0] == '/' ? name : (folder + "/" + name).c_str(), "rb")) ? i : -6;
		return -1;
	}
	int open_map() { return open(MAP); }
	void close(int f) { std::fclose(files[f]); files[f] = nullptr; }
	int read(int f, u64 at, u8 *to, int size) { fseeko(files[f], static_cast<off_t>(at), SEEK_SET); return static_cast<int>(std::fread(to, 1, static_cast<std::size_t>(size), files[f])); }
	int image(int f, u64 at, u8 *to, int size) { return read(f, at, to, size); }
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
	check(state->on && total == size(want), "the real disc gets its new size");
	Bytes a(4 << 20), b(4 << 20);
	u64 at = 0;
	for (bool same = true; at < total && same; at += a.size()) {
		const int n = static_cast<int>(std::min<u64>(a.size(), total - at));
		same = d.read(iso, at, a.data(), n) == n && drive.read(want, at, b.data(), n) == n && !std::memcmp(a.data(), b.data(), static_cast<std::size_t>(n));
		if (!same) { std::printf("differs near sector %llu\n", static_cast<unsigned long long>(at / SECTOR)); return check(false, "the whole real disc is the same"); }
	}
	check(total > 0, "the whole real disc is the same");
}

int main(int argc, char **argv)
{
	made_up();
	if (argc > 3) real(argv[1], argv[2], argv[3]);
	std::puts(good ? "all good" : "something is wrong");
	return !good;
}
