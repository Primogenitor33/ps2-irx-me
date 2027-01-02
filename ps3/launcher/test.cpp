// Tests what the PS3 launcher does with files, on a PC:
//   g++ -std=c++23 -O2 -Iinclude -o test ps3/launcher/test.cpp && ./test [IMAGE.iso [ps2_netemu.self [p3fes.kit MODS disc.map]]]
// The last three: does the launcher make the same disc.map as "irxme disc map"?
#include "prepare.hpp"
#include "saves.hpp"
#include <irxme/vfs.hpp>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
using namespace launcher;
namespace fs = std::filesystem;

static int failed;
static void expect(const string &what, bool good) { std::cout << (good ? "PASS " : "FAIL ") << what << '\n'; failed += !good; }
static void put(const string &path, const string &text) { fs::create_directories(fs::path(path).parent_path()); File f(path, "wb"); f.write(text.data(), text.size()); }

static int writes_left;
static bool cut() { return writes_left != 0 && (writes_left < 0 || writes_left--); }

static string emulator(char filling, bool ours = false)                      // only the sizes are right
{
	string s(300000, filling);
	auto number = [&](int i, u64 v) { for (int k = 7; k >= 0; k--, v >>= 8) s[i + k] = static_cast<char>(v); };
	std::memcpy(s.data(), "SCE\0", 4); std::memcpy(s.data() + 0x90, "\x7f""ELF", 4);
	number(0x38, 0xD0);
	const u64 sizes[] = { 0x28F940, 0x28F940, 0x44E930, 0x44E930, 0x2FFA00, ours ? 0x2958480u : 0x2954478u };
	for (int i = 0; i < 6; i++) number(0xD0 + i / 2 * 56 + 32 + i % 2 * 8, sizes[i]);
	return s;
}
struct Memory {
	string bytes;
	bool read(u32 at, void *p, u32 n) { std::memcpy(p, bytes.data() + at * 512, n * 512); return true; }
	bool write(u32 at, const void *p, u32 n) { std::memcpy(bytes.data() + at * 512, p, n * 512); return true; }
	bool flush() { return true; }
};

static string text(const string &path) { string s(fs::exists(path) ? fs::file_size(path) : 0, 0); File f(path, "rb"); if (f.f) f.read(s.data(), s.size()); return s; }

/* A small disc with one program, and a kit for it. */
static void test_map(const string &root)
{
	using disclayout::Bytes;
	disclayout::Kit kit{ "p3fes", "SLUS_216.21", { { 0x100000, 0x11111111 }, { 0x200000, 0x22222222 } }, { { "DEV9.IRX;1", Bytes(3000, 1) } }, Bytes(5000, 2) };
	Bytes elf(4096, 0);
	std::memcpy(elf.data(), "\x7f""ELF", 4);
	disclayout::put(elf, 28, 52); elf[44] = 1;
	const u32 part[8] = { 1, 1024, 0x100000, 0x100000, 3072, 3072, 7, 16 };
	for (int i = 0; i < 8; i++) disclayout::put(elf, 52 + 4 * i, part[i]);
	Bytes iso(64 * 2048, 0);
	auto at = [&](u32 sector, const Bytes &b) { std::copy(b.begin(), b.end(), iso.begin() + sector * 2048); };
	disclayout::Folder top{ "", nullptr, false, 20, 2048 };
	top.above = &top;
	top.files.push_back({ "SLUS_216.21;1", "", 4096, 30 });
	Bytes volume(2048, 0);
	volume[0] = 1; std::memcpy(&volume[1], "CD001", 5);
	disclayout::put_both(volume, 158, 20); disclayout::put_both(volume, 166, 2048); disclayout::put(volume, 140, 18); disclayout::put_big(volume, 148, 19);
	at(16, volume); at(20, disclayout::listing(top)); at(30, elf);
	auto save = [&](const string &to) { put(to, string(iso.begin(), iso.end())); };
	const string image = root + "/game.iso", map = root + "/disc.map";
	save(image);
	put(root + "/mods/p3fes/irxme/p3fes/plugins.txt", "a.irx\n"); put(root + "/mods/p3fes/a.bin", "12345");
	const Mods mods = mods_of(games[0], root);
	prepare_overlay(mods.folder);
	Bytes packed = kit.pack();
	string version = "1";
	auto make = [&] { return prepare_map(packed, version, image, mods, root); };
	auto made = [&] { const Prepared p = make(); return p.error.empty() && p.made && p.saves; };
	auto stays = [&] { const Prepared p = make(); return p.error.empty() && !p.made && p.saves; };

	expect("makes disc.map", made());
	const string first = text(map);
	expect("  names the mod's file", first.find("irxme/mods/p3fes/a.bin") != string::npos && first.find("irxme/mods/p3fes/overlay.vfs") != string::npos);
	expect("  nothing changed: stays", stays() && text(map) == first);
	put(mods.folder + "/a.bin", "54321");
	expect("  a file as large as before: stays", stays());
	put(mods.folder + "/overlay.vfs", "x");
	expect("  mods saved something: stays", stays());
	put(mods.folder + "/a.bin", "123456");
	expect("  a larger file: made again", made() && text(map) != first);
	put(mods.folder + "/new/b.bin", "1");
	expect("  a new file: made again", made() && stays());
	fs::remove_all(mods.folder + "/new");
	expect("  a file less: made again", made());
	const auto usb = [&] { const Prepared p = prepare_map(packed, version, image, mods, root, true); return p.error.empty() && p.saves ? 1 + p.made : 0; };
	expect("  mods save on USB: made again, with both files", usb() == 2 && usb() == 1 && text(map).find(string("irxme/usb.vfs\0irxme/saves/p3fes/overlay.vfs\0", 43)) != string::npos);
	expect("  and back", made() && text(map).find("usb.vfs") == string::npos);
	version = "2";
	expect("  a new launcher: made again", made() && stays());
	kit.core[7]++; packed = kit.pack();
	expect("  a new core: made again", made() && stays());
	iso[16 * 2048 + 900] = 'y'; save(image);
	expect("  another ISO: made again", made() && stays());
	put(map, text(map).substr(0, 1000));
	expect("  half of one: made again", made() && stays());

	iso[16 * 2048 + 1] = 'x'; save(image);
	const string before = text(map);
	expect("  not an ISO: says so", !make().error.empty());
	iso[16 * 2048 + 1] = 'C'; iso[20 * 2048] = 0; save(image); version = "3";
	expect("  another game: says so, the old one stays", !make().error.empty() && text(map) == before);
	at(20, disclayout::listing(top)); disclayout::put(iso, 30 * 2048 + 52 + 4, 0xFFFFFF00); save(image);
	expect("  a damaged program: says so", !make().error.empty());
	at(30, elf); save(image); version = "4";
	const Bytes half(packed.begin(), packed.begin() + 4000);
	expect("  a damaged kit: says so", !prepare_map(half, version, image, mods, root).error.empty());
	expect("  start without mods", forget_map(root) && !exists(map) && forget_map(root));

	string problem;
	int cuts = 0;
	for (int n = 0; problem.empty(); n++) {                   // the power fails after every write: never a wrong one that looks right
		put(map, before);
		may_write = cut; writes_left = n;
		const Prepared p = make();
		const bool finished = writes_left != 0;
		may_write = nullptr;
		if (finished) { if (!p.error.empty()) problem = p.error; break; }
		cuts++;
		if (exists(map) && text(map) != before) { const string now = text(map); if (!stays() || text(map) != now) problem = "a wrong one"; }
		if (!make().error.empty() || !stays()) problem = "not after a power cut";
	}
	expect("  " + std::to_string(cuts) + " power cuts", problem.empty() && cuts > 3);
}

/* Saves on two PS3s and two USB drives. */
static void test_saves(const string &root)
{
	const Game &g = games[0];
	const string mods = root + "/mods", data = root + "/data", a = root + "/usb a", b = root + "/usb b", here = mods + "/overlay.vfs", there = a + "/" + usb_saves(g), copy = usb_copy(data);
	fs::create_directories(root + "/blank");
	prepare_overlay(root + "/blank");
	const string blank = text(root + "/blank/overlay.vfs");
	auto saved = [&](char c) { string s = blank; s[20000] = c; return s; };      // what a game leaves
	auto reset = [&] { for (auto &n : { mods, data, a, b }) { fs::remove_all(n); fs::create_directories(n); } };
	auto go = [&](const string &drive) { return prepare_usb(g, drive, mods, data); };

	reset();
	expect("saves: internal at first", !saves_on_usb(data) && set_saves_on_usb(data, true) && saves_on_usb(data) && set_saves_on_usb(data, false) && !saves_on_usb(data));
	expect("  no USB drive: an error", usb_drive(g, {}).empty() && go("") && !exists(copy));
	expect("  a new drive gets an empty file in full size", !go(a) && text(there) == blank && text(copy) == blank && !exists(here));
	reset(); put(here, saved('1'));
	expect("  or begins with what is on the PS3", !go(a) && text(there) == saved('1') && text(copy) == saved('1'));
	put(there, saved('2'));                                 // the game writes there
	expect("  then each has its own", !go(a) && text(there) == saved('2') && text(copy) == saved('2') && text(here) == saved('1'));
	expect("  of two drives, the one with saves", usb_drive(g, { b, a }) == a && usb_drive(g, { b }) == b);
	put(there, saved('3').substr(0, 500000));
	expect("  a damaged file stays as it is", go(a) && text(there) == saved('3').substr(0, 500000) && text(copy) == saved('2'));

	string problem;
	int cuts = 0;
	for (int k = 0; k < 3; k++) for (int n = 0; problem.empty(); n++) {      // the power fails after every write
		reset();
		if (k) put(here, saved('1'));
		if (k == 2) { go(a); put(there, saved('2')); }
		const string wanted = k == 0 ? blank : saved(k == 1 ? '1' : '2');
		may_write = cut; writes_left = n;
		go(a);
		const bool finished = writes_left != 0;
		may_write = nullptr;
		if (!finished) cuts++;
		if (k == 2 && text(there) != wanted) problem = "the drive's saves changed";
		if (k && text(here) != saved('1')) problem = "the PS3's saves changed";
		if (go(a) || text(there) != wanted || text(copy) != wanted) problem = "can't go on";
		for (auto &f : { here, there, copy }) if (exists(f + ".new") || exists(f + ".before")) problem = "leftovers";
		if (!problem.empty()) problem += ", case " + std::to_string(k) + ", cut after " + std::to_string(n);
		if (finished) break;
	}
	expect("  " + std::to_string(cuts) + " power cuts: nothing lost", problem.empty() && cuts > 20);
	if (!problem.empty()) std::cout << "     " << problem << '\n';
}

int main(int argc, char **argv)
{
	const string root = (fs::temp_directory_path() / "irxme-ps3-test").string();
	fs::remove_all(root); fs::create_directories(root);

	put(root + "/abc", "abc"); put(root + "/long", string(1000000, 'a'));
	expect("SHA-256", hash(root + "/abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
		&& hash(root + "/long") == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

	// ---- mods and overlay.vfs
	expect("no mods folder", mods_of(games[0], root).error);
	put(root + "/mods/p3fes/irxme/p3fes/plugins.txt", "# a remark\r\nhostfs.irx\r\n\r\n  quicktravel.irx\n");
	const Mods m = mods_of(games[0], root);
	expect("two plugins", !m.error && m.plugins == 2);
	expect("overlay.vfs", !prepare_overlay(m.folder));
	static irxme::vfs::Table table;
	Memory empty{ string(OVERLAY_SIZE, 0) };
	static irxme::vfs::Vfs<Memory> made{ .device = empty, .t = table };
	made.format(OVERLAY_SIZE / 512);
	const bool same = text(m.folder + "/overlay.vfs") == empty.bytes;
	expect("  is the same as from irxme/vfs.hpp", same);
	if (!same) for (u32 i = 0; i < 2; i++) { for (int k = 0; k < 32; k++) std::printf("%s0x%02X", k ? ", " : "\t{ ", static_cast<u8>(empty.bytes[i * SECOND_HEADER + k])); std::puts(" },"); }
	put(m.folder + "/overlay.vfs", "the player's");
	expect("  one that is there stays", !prepare_overlay(m.folder) && text(m.folder + "/overlay.vfs") == "the player's");

	test_map(root + "/map");
	test_saves(root + "/saves");

	// ---- replacing the emulator, with a power cut after every single write
	const string original = emulator('o'), cobra = emulator('c'), first = emulator('1', true), second = emulator('2', true);
	const Emulator e{ root + "/flash/ps2_netemu.self", root + "/data" };
	put(root + "/first", first); put(root + "/second", second);
	auto fresh = [&] { fs::remove_all(root + "/flash"); fs::remove_all(root + "/data"); fs::create_directories(e.data); put(e.path, original); };
	struct Case { const char *name; string wanted; std::vector<string> allowed; };
	int cuts = 0;
	string problem;
	auto with_cuts = [&](const char *name, auto before, auto action, const string &old, const string &wanted) {
		for (int n = 0; problem.empty(); n++) {
			fresh(); before();
			may_write = cut; writes_left = n;
			const Error r = action();
			const bool finished = writes_left != 0;
			may_write = nullptr;
			auto bad = [&](const char *what) { problem = string(name) + ", cut after " + std::to_string(n) + ": " + what; };
			if (finished) { if (r || text(e.path) != wanted) bad(r ? r : "wrong result"); return; }
			cuts++;
			if (recover(e)) { bad("can't recover"); return; }
			const string now = text(e.path);
			if (now != old && now != wanted) { bad("no whole emulator"); return; }
			if (now != original && state(e) != State::OURS) { bad("ours isn't known as ours"); return; }
			if (now != original && text(e.backup()) != original) { bad("the backup isn't the original"); return; }
			if (const Error again = action()) { bad(again); return; }
			if (text(e.path) != wanted) { bad("wrong after trying again"); return; }
			if (wanted != original && restore(e)) { bad("can't restore"); return; }
			if (text(e.path) != original) { bad("restored something else"); return; }
			if (fs::exists(e.before()) || fs::exists(e.fresh())) { bad("leftovers"); return; }
		}
	};
	with_cuts("install", [] {}, [&] { return install(e, root + "/first"); }, original, first);
	with_cuts("update", [&] { install(e, root + "/first"); }, [&] { return install(e, root + "/second"); }, first, second);
	with_cuts("restore", [&] { install(e, root + "/first"); }, [&] { return restore(e); }, first, original);
	expect(std::to_string(cuts) + " power cuts: always a whole emulator, and always the way back", problem.empty() && cuts > 30);
	if (!problem.empty()) std::cout << "     " << problem << '\n';

	fresh(); install(e, root + "/first"); put(e.path, cobra);      // a firmware update, or Cobra brought its own again
	expect("another original becomes the new backup", state(e) == State::KNOWN && !install(e, root + "/second") && text(e.backup()) == cobra && !restore(e) && text(e.path) == cobra);
	fresh(); put(e.path, "something else");
	expect("an unknown version stays as it is", state(e) == State::UNKNOWN && install(e, root + "/first") && text(e.path) == "something else" && !fs::exists(e.backup()));
	fresh(); put(root + "/broken", first.substr(0, 200));
	expect("a damaged new one isn't installed", install(e, root + "/broken") && text(e.path) == original);
	fresh(); install(e, root + "/first"); put(e.backup(), "x");
	expect("a damaged backup isn't restored", restore(e) && text(e.path) == first);

	fresh(); install(e, root + "/first"); fs::remove(e.notes());
	expect("ours without its notes is never taken for an original", state(e) == State::OURS && install(e, root + "/second") && text(e.backup()) == original);
	fresh(); put(root + "/cobra", cobra);
	expect("an original can't be installed as ours", install(e, root + "/cobra") && text(e.path) == original);

	// ---- several disc images
	auto image = [&](const char *name, const char *program) {
		string s(20 * 2048, 0);
		std::memcpy(s.data() + 16 * 2048 + 1, "CD001", 5); s[16 * 2048 + 158] = 18; s[16 * 2048 + 167] = 8;
		std::memcpy(s.data() + 18 * 2048 + 100, program, std::strlen(program));
		put(root + "/isos/" + name, s);
	};
	fs::create_directories(root + "/isos"); fs::create_directories(root + "/mine");
	image("b game.iso", "SLUS_216.21;1"); image("A game.ISO", "SLUS_216.21;1"); image("another.iso", "SLUS_111.11;1"); image("b game.iso.CONFIG", "SLUS_216.21;1"); put(root + "/isos/empty.iso", "");
	const auto isos = images_of(games[0], root + "/isos");
	expect("finds both images of the game, in order", isos.size() == 2 && file_name(isos[0]) == "A game.ISO" && file_name(isos[1]) == "b game.iso");
	expect("  starts with the first one", chosen(isos, root + "/mine") == 0);
	expect("  remembers the other one", choose(isos[1], root + "/mine") && chosen(isos, root + "/mine") == 1);
	expect("  forgets one that is gone", chosen({ isos[0] }, root + "/mine") == 0);
	expect("asks webMAN to mount while we run", mount_request("/dev_hdd0/PS2ISO/P3 (US)&+%.iso") == "GET /mount_ps3/dev_hdd0/PS2ISO/P3%20%28US%29%26%2B%25.iso HTTP/1.0\r\n\r\n");
	Mounted m2;
	const bool none = m2.is("/dev_hdd0/PS2ISO/a.iso");
	m2.kind = 2; std::strcpy(m2.path, "/dev_hdd0/PS2ISO/a.iso");
	const bool right = m2.is("/dev_hdd0/PS2ISO/a.iso"), other = m2.is("/dev_hdd0/PS2ISO/b.iso");
	m2.kind = 1;
	expect("only the right ISO counts as mounted", !none && right && !other && !m2.is("/dev_hdd0/PS2ISO/a.iso"));

	// ---- with the real files
	if (argc > 1) {
		expect("finds the game", !images_of(games[0], fs::path(argv[1]).parent_path().string()).empty() && has_program(argv[1], "SLUS_216.21") && !has_program(argv[1], "SLUS_999.99"));
	}
	if (argc > 2) expect("knows the real emulator", right_version(argv[2]) && state({ argv[2], root + "/data2" }) == State::KNOWN);
	if (argc > 5) {
		const string kit = text(argv[3]), wanted = text(argv[5]);
		Mods real{ argv[4] };
		const Prepared p = prepare_map(disclayout::Bytes(kit.begin(), kit.end()), "1", argv[1], real, root);
		string got = text(root + "/disc.map");
		if (got.size() > 128) got.replace(disclayout::SIGN, disclayout::SIGN_SIZE, disclayout::SIGN_SIZE, 0);
		expect("the same disc.map as the tool's" + (p.error.empty() ? "" : ": " + p.error), p.saves && got == wanted);
	}
	fs::remove_all(root);
	std::cout << (failed ? "FAILED\n" : "all good\n");
	return failed != 0;
}
