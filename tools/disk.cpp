// "irxme disc hdd": the image of a PS2 hard disk with the mods on it, in a partition called mods. For the PS2 emulator of a
// PS3, which calls it IMAGE.DAT, and for PCSX2. The format is the one of Sony's drivers: APA partitions with PFS in them.
#include "tool.hpp"
#include <algorithm>
#include <fstream>
#include <functional>
#include <memory>

constexpr u32 SECTOR = 512, ZONE = 8192, PER_ZONE = ZONE / SECTOR, MB = 2048;          // MB: in sectors
constexpr u32 MOST_FILES = 1024;                                                        // what irxmefs can take
constexpr u8 TIME[8] = { 0, 36, 28, 9, 9, 1, 2008 & 255, 2008 >> 8 };                   // a date, always the same
static void put(Bytes &b, std::size_t i, u32 v) { for (int k = 0; k < 4; k++) b[i + k] = static_cast<u8>(v >> 8 * k); }
static void put16(Bytes &b, std::size_t i, u32 v) { b[i] = static_cast<u8>(v); b[i + 1] = static_cast<u8>(v >> 8); }
static void put_time(Bytes &b, std::size_t i) { std::ranges::copy(TIME, b.begin() + static_cast<std::ptrdiff_t>(i)); }
static void put_text(Bytes &b, std::size_t i, std::string_view s) { std::ranges::copy(s, b.begin() + static_cast<std::ptrdiff_t>(i)); }
static void put_sum(Bytes &b) { u32 s = 0; for (int i = 4; i < 1024; i += 4) s += at<u32>(b, i); put(b, 0, s); }
static u32 zones(u64 bytes) { return static_cast<u32>((bytes + ZONE - 1) / ZONE); }

struct Node {
	std::string name;
	fs::path path;
	bool folder;
	u64 size = 0;
	u32 zone = 0;                                                                       // of its inode, the contents follow
	std::vector<std::unique_ptr<Node>> inside{};
};
static std::size_t entry_size(const std::string &name) { return (8 + name.size() + 3) / 4 * 4; }
// Entries don't cross a sector, the last one in it gets the rest of its room.
static Bytes listing(const Node &n, const Node &above)
{
	Bytes b(SECTOR);
	std::size_t start = 0, last = 0, next = 0;
	auto enter = [&](const std::string &name, const Node &x) {
		const std::size_t size = entry_size(name);
		if (next + size > start + SECTOR) { start += SECTOR; next = start; b.resize(start + SECTOR); }
		else if (next > start) put16(b, last + 6, static_cast<u32>(next - last) | (at<u16>(b, last + 6) & 0xF000));
		put(b, next, x.zone);
		b[next + 5] = static_cast<u8>(name.size());
		put16(b, next + 6, static_cast<u32>(start + SECTOR - next) | (x.folder ? 0x1000 : 0x2000));
		put_text(b, next + 8, name);
		last = next; next += size;
	};
	enter(".", n); enter("..", above);
	for (auto &x : n.inside) enter(x->name, *x);
	return b;
}
static Bytes inode(const Node &n)
{
	Bytes b(1024);
	const u32 count = zones(n.size);
	u32 entries = 1;
	put(b, 4, 0x53454744);
	for (int i : { 8, 24, 40 }) { put(b, i, n.zone); put(b, i + 4, 0x10000); }
	for (u32 done = 0, piece; done < count; done += piece, entries++) {
		piece = std::min<u32>(count - done, 0xFFFF);
		put(b, 40 + 8 * entries, n.zone + 1 + done);
		put(b, 44 + 8 * entries, piece << 16);
	}
	put16(b, 952, n.folder ? 0x11FF : 0x21B6);
	put16(b, 954, n.folder ? 0xA0 : 0x80);
	for (int i : { 960, 968, 976 }) put_time(b, i);
	put(b, 984, static_cast<u32>(n.size));
	put(b, 992, count + 1);
	put(b, 996, entries);
	put(b, 1000, 1);
	put_sum(b);
	return b;
}
static Bytes partition(u32 start, u32 size, u32 next, u32 before, std::string_view name, u32 type)
{
	Bytes b(1024);
	put_text(b, 4, "APA");
	put(b, 8, next); put(b, 12, before);
	put_text(b, 16, name);
	put(b, 64, start); put(b, 68, size);
	put16(b, 72, type);
	put_time(b, 80);
	if (type == 1) {
		put_text(b, 256, "Sony Computer Entertainment Inc.");
		put(b, 288, 2);
		put_time(b, 296);
	} else put(b, 96, 0x205);
	put_sum(b);
	return b;
}

// gigabytes: 0 for as small as possible
void build_disk(const Entry &e, const fs::path &mods, const fs::path &out, u32 gigabytes)
{
	const fs::path work = with_core(e, mods);
	bool has_overlay = false;
	for (auto &x : fs::directory_iterator(work)) has_overlay |= x.path().filename() == "overlay.vfs";
	if (!has_overlay) make_overlay(work / "overlay.vfs", 1024);

	Node root{ "", "", true };
	root.inside.push_back(std::make_unique<Node>(e.game.id, work, true));
	u32 files = 0;
	std::function<void(Node &)> look = [&](Node &n) {
		for (auto &x : fs::directory_iterator(n.path)) {
			const std::string name = x.path().filename().string();
			if (name.size() > 255) fail("{}: the name is too long", name);
			n.inside.push_back(std::make_unique<Node>(name, x.path(), x.is_directory()));
			Node &c = *n.inside.back();
			if (c.folder) { look(c); continue; }
			c.size = x.file_size();
			if (c.size > 0xFFFFFFFF) fail("{} is larger than 4 GB", name);
			files++;
		}
		std::ranges::sort(n.inside, {}, [](auto &c) -> auto & { return c->name; });
	};
	look(*root.inside[0]);
	if (files > MOST_FILES) fail("{} files, only {} can be used", files, MOST_FILES);

	// Half of the disk is the partition. Its superblock lies at 4 MB, then come a map of what is in use, a log and the folders.
	u32 disk = (gigabytes ? gigabytes : 1) * 1024, map = 0, log = 0, end = 0;
	if (disk > 128 * 1024 || (disk & (disk - 1))) fail("the size has to be 1, 2, 4, 8, 16, 32, 64 or 128 GB");
	std::function<void(Node &)> arrange = [&](Node &n) {
		if (n.folder) n.size = listing(n, n).size();
		n.zone = end;
		end += 1 + zones(n.size);
		for (auto &c : n.inside) arrange(*c);
	};
	for (;; disk *= 2) {
		const u32 all = disk / 2 * MB / PER_ZONE;
		map = (all + ZONE * 8 - 1) / (ZONE * 8);
		log = 8192 / PER_ZONE + 1 + map;
		end = log + 16;
		arrange(root);
		if (end + 256 <= all) break;
		if (gigabytes || disk >= 128 * 1024) fail("the mods need {} MB, that is too much for this size", end / 128);
	}

	const fs::path unfinished = out.string() + ".part";
	std::ofstream o(unfinished, std::ios::binary);
	if (!o) fail("can't write {}", out.string());
	o.close();
	fs::resize_file(unfinished, u64{disk} << 20);
	std::fstream f(unfinished, std::ios::in | std::ios::out | std::ios::binary);
	auto write = [&](u32 sector, const Bytes &b) {
		f.seekp(static_cast<std::streamoff>(u64{sector} * SECTOR));
		f.write(reinterpret_cast<const char *>(b.data()), static_cast<std::streamsize>(b.size()));
	};
	const u32 start = disk / 2 * MB, first = 128 * MB;
	write(0, partition(0, first, first, start, "__mbr", 1));
	for (u32 s = first, before = 0; s < start; before = s, s *= 2) write(s, partition(s, s, s * 2, before, "__empty", 0));
	write(start, partition(start, start, 0, start / 2, "mods", 0x100));

	auto zone = [&](u32 n) { return start + n * PER_ZONE; };
	Bytes super(SECTOR);
	put(super, 0, 0x50465300); put(super, 4, 3); put(super, 8, 0x202); put(super, 16, ZONE);
	put(super, 24, log); put(super, 28, 16 << 16);
	put(super, 32, root.zone); put(super, 36, 1 << 16);
	write(start + 8192, super); write(start + 8193, super);
	Bytes used(std::size_t{map} * ZONE), empty_log(SECTOR);
	for (u32 i = 0; i < end; i++) used[i / 8] |= static_cast<u8>(1 << i % 8);
	write(zone(8192 / PER_ZONE + 1), used);
	put(empty_log, 0, 0x5046534C);
	write(zone(log), empty_log);
	std::vector<char> piece(8 << 20);
	std::function<void(const Node &, const Node &)> store = [&](const Node &n, const Node &above) {
		write(zone(n.zone), inode(n));
		if (n.folder) {
			write(zone(n.zone + 1), listing(n, above));
			for (auto &c : n.inside) store(*c, n);
			return;
		}
		std::ifstream in(n.path, std::ios::binary);
		f.seekp(static_cast<std::streamoff>(u64{zone(n.zone + 1)} * SECTOR));
		for (u64 left = n.size; left; ) {
			const auto k = static_cast<std::streamsize>(std::min<u64>(left, piece.size()));
			if (!in.read(piece.data(), k)) fail("can't read {}", n.path.string());
			f.write(piece.data(), k);
			left -= static_cast<u64>(k);
		}
	};
	store(root, root);
	f.close();
	fs::remove_all(work);
	if (!f) { fs::remove(unfinished); fail("can't write {}", out.string()); }
	fs::rename(unfinished, out);
	say("{}: {} GB, {} files, {} MB of {} used", out.string(), disk / 1024, files, end / 128, disk / 2);
}
