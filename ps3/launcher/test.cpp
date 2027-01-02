// Tests what the PS3 launcher does with files, on a PC:
//   g++ -std=c++23 -O2 -Iinclude -o test ps3/launcher/test.cpp && ./test [IMAGE.iso [ps2_netemu.self]]
#include "core.hpp"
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

int main(int argc, char **argv)
{
	const string root = (fs::temp_directory_path() / "irxme-ps3-test").string();
	fs::remove_all(root); fs::create_directories(root);
	auto text = [](const string &path) { string s(fs::exists(path) ? fs::file_size(path) : 0, 0); File f(path, "rb"); if (f.f) f.read(s.data(), s.size()); return s; };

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
	fs::remove_all(root);
	std::cout << (failed ? "FAILED\n" : "all good\n");
	return failed != 0;
}
