// "irxme vfs": makes and opens overlay.vfs, the file a real console writes into, and the
// tests of its format (include/irxme/vfs.hpp).
#include "tool.hpp"
#include <irxme/vfs.hpp>
#include <algorithm>
#include <array>
#include <fstream>
#include <map>
#include <memory>
#include <random>

using namespace irxme;
using vfs::File;

namespace {
struct Image {                                       // the container on the PC
	std::fstream f;
	bool read(u32 s, void *p, u32 n) { f.clear(); f.seekg(std::streamoff(s) * 512); return !!f.read(static_cast<char *>(p), n * 512); }
	bool write(u32 s, const void *p, u32 n) { f.clear(); f.seekp(std::streamoff(s) * 512); return !!f.write(static_cast<const char *>(p), n * 512); }
	bool flush() { return !!f.flush(); }
};
struct Box {
	Image image;
	std::unique_ptr<vfs::Table> table = std::make_unique<vfs::Table>();
	vfs::Vfs<Image> fs{ image, *table };
	explicit Box(const fs::path &p, bool mount = true)
	{
		image.f.open(p, std::ios::in | std::ios::out | std::ios::binary);
		if (!image.f) fail("cannot open {}", p.string());
		if (mount && fs.mount(fs::file_size(p) / 512)) fail("{} is no overlay.vfs, or it is damaged", p.string());
	}
};
void check(int r)
{
	if (r >= 0) return;
	fail("{}", r == vfs::FULL ? "there is no room left in it" : r == vfs::NAME_TOO_LONG ? std::format("the path is longer than {} letters", vfs::NAME - 1)
		: r == vfs::NOT_FOUND ? "there is no such file in it" : std::format("error {}", r));
}
template <class V> std::string contents(V &v, const File &f)
{
	std::string s(f.size, 0);
	if (v.read(f, 0, s.data(), f.size) != static_cast<int>(f.size)) fail("{} can't be read", f.name);
	return s;
}
}

void make_overlay(const fs::path &p, u32 kilobytes)
{
	if (kilobytes < vfs::SMALLEST / 1024 || kilobytes > vfs::LARGEST / 1024) fail("the size has to be from {} to {} KB", vfs::SMALLEST / 1024, vfs::LARGEST / 1024);
	if (fs::exists(p)) fail("{} is there already", p.string());
	save(p, std::string(kilobytes * 1024, 0));       // all of it, or exFAT would note that the rest was never written
	Box b(p, false);
	check(b.fs.format(kilobytes * 2));
}

int vfs_command(std::span<const std::string> a)
{
	const std::string what = a.empty() ? "" : a[0];
	if (what == "create" && (a.size() == 2 || a.size() == 3)) {
		make_overlay(a[1], a.size() == 3 ? std::stoul(a[2]) : 1024);
		return 0;
	}
	if (what == "list" && a.size() == 2) {
		Box b(a[1]);
		for (auto &f : b.table->files) if (f.flags) say("{:>9}  {}", f.flags & vfs::HIDDEN ? "deleted" : std::to_string(f.size), f.name);
		say("{} KB free", b.fs.room() / 1024);
		return 0;
	}
	if (what == "get" && (a.size() == 3 || a.size() == 4)) {
		Box b(a[1]);
		File *f = b.fs.find(a[2].c_str());
		if (!f || f->flags & vfs::HIDDEN) check(vfs::NOT_FOUND);
		save(a.size() == 4 ? fs::path(a[3]) : fs::path(f->name).filename(), contents(b.fs, *f));
		return 0;
	}
	if (what == "put" && a.size() == 4) {
		Box b(a[1]);
		Bytes data = load(a[3]);
		File *f;
		check(b.fs.create(a[2].c_str(), f));
		int n = b.fs.write(*f, 0, data.data(), data.size());
		check(n);
		if (n != static_cast<int>(data.size())) check(vfs::FULL);
		check(b.fs.finish(*f));
		return 0;
	}
	if (what == "remove" && a.size() == 3) {          // also makes a deleted file of the mods folder visible again
		Box b(a[1]);
		File *f = b.fs.find(a[2].c_str());
		if (!f) check(vfs::NOT_FOUND);
		b.fs.drop(*f);
		check(b.fs.commit());
		return 0;
	}
	say("irxme vfs create FILE [KB]            an empty overlay.vfs, 1024 KB without a size\n"
	    "irxme vfs list FILE                   what a console has written into it\n"
	    "irxme vfs get FILE PATH [OUT]         copy a file out of it\n"
	    "irxme vfs put FILE PATH IN            and into it\n"
	    "irxme vfs remove FILE PATH            undo a change: the mods folder's own file counts again");
	return what.empty() ? 0 : 2;
}

// ---- tests -----------------------------------------------------------------------------
namespace {
// A drive that may lose power: whatever was written since the last flush arrives in part.
struct Weak {
	std::vector<std::array<char, 512>> sectors;
	std::vector<std::pair<u32, std::array<char, 512>>> waiting;
	std::mt19937 &random;
	long until = -1;                                 // sectors to write until it happens, -1 never
	bool dead = false, broken = false;               // broken: only writing fails
	bool read(u32 s, void *p, u32 n)
	{
		if (dead || s + n > sectors.size()) return false;
		for (u32 i = 0; i < n; i++) std::memcpy(static_cast<char *>(p) + i * 512, sectors[s + i].data(), 512);
		return true;
	}
	bool write(u32 s, const void *p, u32 n)
	{
		if (s + n > sectors.size()) throw std::runtime_error("written outside of the container");
		for (u32 i = 0; i < n; i++) {
			if (dead || broken) return false;
			waiting.emplace_back(s + i, sectors[s + i]);
			std::memcpy(sectors[s + i].data(), static_cast<const char *>(p) + i * 512, 512);
			if (until > 0 && !--until) cut();
		}
		return true;
	}
	bool flush() { if (dead || broken) return false; waiting.clear(); return true; }
	void cut()
	{
		dead = true;
		for (std::size_t i = waiting.size(); i--;) if (random() % 2) {      // this one never arrived, or only half of it
			auto &now = sectors[waiting[i].first];
			std::memcpy(now.data(), waiting[i].second.data(), random() % 4 ? 512 : 256);
		}
		waiting.clear();
	}
	void power_on() { dead = false; until = -1; }
};
using Files = std::map<std::string, std::string>;
}

bool test_vfs()
{
	bool all = true;
	auto expect = [&](std::string_view name, bool ok, const std::string &info = "") { say("{} vfs: {}", ok ? "PASS" : "FAIL", name); if (!ok) { all = false; if (!info.empty()) say("     {}", info); } };
	expect("paths", vfs::same_path("/A//B.BIN", "./a/b.bin") && vfs::same_path("A\\B.BIN", "a/B.bin") && !vfs::same_path("ab.bin", "a/b.bin") && !vfs::same_path("a/b", "a/b.") && vfs::same_path("a/.b", "A/.B"));

	std::string problem;
	int cuts = 0, full = 0, renewed = 0;
	for (unsigned seed = 1; seed <= 400 && problem.empty(); seed++) try {
		std::mt19937 random(seed);
		const u32 size = seed % 3 ? 128 + random() % 400 : 4096 + random() % 9000;
		Weak drive{ std::vector<std::array<char, 512>>(size), {}, random };
		auto table = std::make_unique<vfs::Table>();
		vfs::Vfs<Weak> v{ drive, *table };
		if (v.format(size)) { problem = "format"; break; }
		Files saved, next;                               // what has to be there after a power cut: one of these
		auto now = [&] { Files f; for (auto &x : table->files) if (x.flags) f[(x.flags & vfs::HIDDEN ? "-" : "+") + std::string(x.name)] = contents(v, x); return f; };
		for (int step = 0; step < 120 && problem.empty(); step++) {
			if (random() % 4 == 0) drive.until = 1 + random() % 60;
			next = saved;
			const std::string name = "Folder/file" + std::to_string(random() % 7) + ".bin";
			int r = 0;
			switch (random() % 5) {
			case 0: {                                    // delete, half of them exist below as well
				bool below = random() % 2;
				r = v.remove(name.c_str(), below);
				next.erase("+" + name);
				if (below) next["-" + name] = "";
				break;
			}
			case 1: case 2: {                            // change in place, or append
				File *f = v.find(name.c_str());
				if (!f || f->flags & vfs::HIDDEN) continue;
				std::string &t = next["+" + name];
				for (int k = 1 + random() % 3; k-- && r >= 0; ) {
					u32 at = random() % 2 ? t.size() : random() % (t.size() + 1), n = random() % (random() % 2 ? 40 : 9000);
					std::string d(n + 4, 0);
					for (auto &c : d) c = random();
					r = v.write(*f, at, d.data() + random() % 4 / 3, 0);
					const char *from = d.data() + random() % 4;
					r = v.write(*f, at, from, n);
					if (r > 0) { if (t.size() < at + r) t.resize(at + r); t.replace(at, r, from, r); }
				}
				if (r == vfs::FULL) { r = 0; full++; }
				if (r >= 0) r = v.finish(*f);
				break;
			}
			default: {                                   // a new one, or instead of an old one
				File *f;
				r = v.create(name.c_str(), f);
				if (r) break;
				std::string t;
				for (int k = random() % 4; k-- && r >= 0; ) {
					std::string d(random() % 20000, 0);
					for (auto &c : d) c = random();
					r = v.write(*f, t.size(), d.data(), d.size());
					if (r > 0) t.append(d, 0, r);
				}
				if (r == vfs::FULL) { full++; r = 0; }
				if (random() % 8 == 0 && r >= 0) { v.drop(*f); next = saved; break; }          // never closed
				next.erase("-" + name); next["+" + name] = t;
				if (r >= 0) { r = v.finish(*f); renewed++; }
			}
			}
			if (drive.dead) {
				cuts++;
				drive.power_on();
				if (int m = v.mount(size)) { problem = std::format("seed {} step {}: not readable after a power cut ({})", seed, step, m); break; }
				Files f = now();
				if (f != saved && f != next) problem = std::format("seed {} step {}: lost something in a power cut", seed, step);
				saved = f;
			} else {
				drive.until = -1;
				if (r == vfs::NOT_FOUND) next = saved;
				else if (r < 0) { problem = std::format("seed {} step {}: error {}", seed, step, r); break; }
				Files f = now();
				if (f != next) problem = std::format("seed {} step {}: wrong contents", seed, step);
				saved = f;
				if (random() % 10 == 0 && (v.mount(size) || now() != saved)) problem = std::format("seed {} step {}: different after starting again", seed, step);
			}
			u32 used = 0;
			for (auto &x : table->files) if (x.flags) used += (x.size + v.block_sectors * 512 - 1) / (v.block_sectors * 512);
			u32 taken = 0;
			for (u32 b = 1; b < v.blocks; b++) taken += table->next[b] != 0;
			if (used != taken) problem = std::format("seed {} step {}: {} blocks in use, {} expected", seed, step, taken, used);
		}
	} catch (std::exception &e) { problem = std::format("seed {}: {}", seed, e.what()); }
	expect(std::format("{} power cuts, {} files replaced, {} times full: always the old or the new state", cuts, renewed, full), problem.empty() && cuts > 1000 && full > 100, problem);

	{
		std::mt19937 random(1);
		Weak drive{ std::vector<std::array<char, 512>>(2048), {}, random };
		auto table = std::make_unique<vfs::Table>();
		vfs::Vfs<Weak> v{ drive, *table };
		File *f;
		v.format(2048);
		bool ok = !v.create("a.txt", f) && v.write(*f, 0, "first", 5) == 5 && !v.finish(*f);
		ok = ok && !v.create("a.txt", f) && v.write(*f, 0, "second", 6) == 6;      // open for writing, others still see the old one
		ok = ok && contents(v, *v.find("A.TXT")) == "first" && !v.finish(*f) && contents(v, *v.find("a.txt")) == "second";
		drive.broken = true;
		ok = ok && !v.create("b.txt", f) && v.write(*f, 0, "x", 1) == vfs::IO_ERROR && !f->size && v.finish(*f) == vfs::IO_ERROR && v.create("c.txt", f) == vfs::READ_ONLY;
		drive.broken = false;
		ok = ok && !v.mount(2048) && contents(v, *v.find("a.txt")) == "second" && !v.find("b.txt");
		expect("new version appears when it is closed; a drive that refuses to write loses nothing", ok);
		for (auto &s : drive.sectors) for (auto &c : s) c = random();
		expect("garbage is refused", v.mount(2048) == vfs::INVALID);
	}
	return all;
}
