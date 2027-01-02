// Puts the sectors named in disc.map into what the emulator reads from the disc. Runs inside ps2_netemu, and in test.cpp on a PC.
//
// Called by the thread that reads the disc and also handles the memory card files, so only one call runs at a time, and files may be opened.
// Everything that belongs to the emulator comes in through Host: open, open_map, close, read, write, what usb.hpp needs, image, the
// original way to read the disc, and memory, where the game's memory for drivers is (2 MB).
#pragma once
#include "map.hpp"
#include "save.hpp"
#include "usb.hpp"

namespace discmap {
inline u32 big(const u8 *p) { return static_cast<u32>(p[0]) << 24 | static_cast<u32>(p[1]) << 16 | static_cast<u32>(p[2]) << 8 | p[3]; }
inline u64 big64(const u8 *p) { return static_cast<u64>(big(p)) << 32 | big(p + 4); }
inline void zero(u8 *p, u64 n) { for (; n; n--) { *p++ = 0; asm volatile("" : : : "memory"); } }      // not replaced by a call of memset

struct State {                                            // zero at first
	u8 page[PAGE], index[MOST_PAGES * 4];                    // one page of the ranges, and the first sector of each page
	u8 name[256], one[SECTOR], two[SECTOR];
	u8 bytes[discsave::SECTOR];                               // see save.hpp
	u64 image, size;                                         // bytes of the disc image, and of the disc with the mods
	u32 ranges, ranges_at, paths_at;
	u32 have_page, have_name;                                // which page and path are loaded, + 1
	u32 save, save_path, cursor;
	int map, file;                                           // open files
	bool on, file_open, loaded;                              // loaded: bytes has something to write
	usbdisk::State usb;
};

template <class Host> struct Disc {
	State &s;
	Host &host;

	/* The size the disc has with the mods, or what it was. fd is the disc image. */
	u64 start(int fd, u64 image)
	{
		if (s.on) return image == s.image ? s.size : image;
		s.map = host.open_map();
		if (s.map < 0) return image;
		if (good(fd, image)) { s.on = true; return s.size; }
		host.close(s.map);
		return image;
	}
	bool good(int fd, u64 image)
	{
		const u8 *h = s.one;
		if (host.read(s.map, 0, s.one, SECTOR) != static_cast<int>(SECTOR)) return false;
		s.size = static_cast<u64>(big(h + 12)) * SECTOR; s.image = big64(h + 16);
		s.ranges = big(h + 24); s.ranges_at = big(h + 28); s.paths_at = big(h + 32);
		s.save = big(h + 36); s.save_path = big(h + 40);
		const u32 pages = (s.ranges + PAGE / 16 - 1) / (PAGE / 16), usb = big(h + 44);
		if (big64(h) != MAGIC || big(h + 8) != VERSION || s.image != image || !s.ranges || pages > MOST_PAGES) return false;
		if (host.read(s.map, SECTOR, s.one, SECTOR) != static_cast<int>(SECTOR) || host.read(fd, 16 * SECTOR, s.two, SECTOR) != static_cast<int>(SECTOR)) return false;
		for (u32 i = 0; i < SECTOR; i++) if (s.one[i] != s.two[i]) return false;      // another game of the same size
		s.have_page = s.have_name = 0;
		s.usb.mode = usbdisk::UNUSED;
		if (usb) s.usb.mode = host.read(s.map, static_cast<u64>(s.paths_at) + usb, s.usb.path, sizeof(s.usb.path)) > 0 && !s.usb.path[sizeof(s.usb.path) - 1] ? usbdisk::NEW : usbdisk::OFF;
		for (u32 i = 0; i < pages; i++) if (host.read(s.map, s.ranges_at + static_cast<u64>(i) * PAGE, s.index + i * 4, 4) != 4) return false;
		return true;
	}
	/* The last range that begins at or before the sector, or -1. Negative below that: an error */
	int find(u32 sector)
	{
		u32 low = 0, high = (s.ranges + PAGE / 16 - 1) / (PAGE / 16);      // the page
		while (low < high) { const u32 m = (low + high) / 2; if (big(s.index + m * 4) <= sector) low = m + 1; else high = m; }
		if (!low) return -1;
		const u32 page = low - 1;
		if (!load(page)) return -2;
		low = 0; high = PAGE / 16;
		if (s.ranges - page * (PAGE / 16) < high) high = s.ranges - page * (PAGE / 16);
		while (low < high) { const u32 m = (low + high) / 2; if (big(s.page + m * 16) <= sector) low = m + 1; else high = m; }
		return static_cast<int>(page * (PAGE / 16) + low - 1);
	}
	bool load(u32 page)
	{
		if (s.have_page == page + 1) return true;
		s.have_page = 0;
		if (host.read(s.map, s.ranges_at + static_cast<u64>(page) * PAGE, s.page, PAGE) != static_cast<int>(PAGE)) return false;
		s.have_page = page + 1;
		return true;
	}
	/* The file of a range, opened. The one before it is closed, because the emulator can have only eight open. */
	int open(u32 path)
	{
		if (!path) return s.map;
		if (s.have_name == path + 1) return s.file;
		if (s.file_open) host.close(s.file);
		s.file_open = false; s.have_name = 0;
		if (host.read(s.map, static_cast<u64>(s.paths_at) + path, s.name, sizeof(s.name)) <= 0) return -1;
		s.name[sizeof(s.name) - 1] = 0;
		s.file = host.open(reinterpret_cast<const char *>(s.name));
		if (s.file < 0) return s.file;
		s.file_open = true; s.have_name = path + 1;
		return s.file;
	}
	/* A sector of save.hpp. Never an error: whoever asks sees in the answer what is wrong. */
	[[gnu::optimize("Os")]] int save(u64 inside, u8 *to, int size)      // for size: there isn't much room for our code
	{
		using namespace discsave;
		const int f = open(s.save_path);
		if (s.usb.mode == usbdisk::NEW && !s.usb.started) s.usb.started = host.usb_start();      // long before the first write, drives take a while
		const u32 n = static_cast<u32>(inside / discmap::SECTOR);
		int got = 0;
		if (n < SEEK) {
			const u64 most = static_cast<u64>(SEEK) * discmap::SECTOR - inside, want = static_cast<u64>(size) < most ? static_cast<u64>(size) : most;
			if (f >= 0) got = host.read(f, inside, to, static_cast<int>(want));
			if (got < 0) got = 0;
			zero(to + got, static_cast<u64>(size - got));
			return size;
		}
		zero(to, static_cast<u64>(size));
		if (inside % discmap::SECTOR || size != static_cast<int>(discmap::SECTOR)) return size;      // not one sector by itself: no command
		u32 number = 0;
		if (n >= BLOCK && n < SECTORS) got = block(f, (n - BLOCK) * 256, number);
		else if (n < BYTE) {                                    // LOAD and WRITE
			const bool write = n >= WRITE;
			const u64 at = static_cast<u64>(n < LOAD ? 0 : n - (write ? WRITE : LOAD)) * discsave::SECTOR;
			if (n < LOAD) s.cursor = n - SEEK;
			else {
				s.cursor = 0;
				if (f < 0) got = f;
				else if (!write) { got = host.read(f, at, s.bytes, discsave::SECTOR); s.loaded = got == static_cast<int>(discsave::SECTOR); }
				else if (!s.loaded) got = -1;
				else if (!to_usb(f, static_cast<u32>(at / discsave::SECTOR), s.bytes)) got = -1;
				else if ((got = host.write(f, at, s.bytes, discsave::SECTOR)) < 0) lost();
			}
		} else if (n < CLEAR) add(n - BYTE);
		else if (n == CLEAR) { zero(s.bytes, discsave::SECTOR); s.cursor = 0; s.loaded = true; }
		else if (n >= PAIR) { add((n - PAIR) % 128); add((n - PAIR) / 128); }
		for (u32 i = 0; i < 8; i++) to[i] = static_cast<u8>(0x4952584D45534156 >> (56 - 8 * i));      // discsave::MAGIC
		little(to + AT_COMMAND, n); little(to + AT_CURSOR, s.cursor); little(to + AT_RESULT, static_cast<u32>(got)); little(to + AT_FOUND, f >= 0 && s.usb.mode != usbdisk::OFF); little(to + AT_NUMBER, number);
		for (u32 i = 0; i < discsave::SECTOR; i++) { to[BYTES + i] = s.bytes[i]; asm volatile("" : : : "memory"); }
		return size;
	}
	void lost() { if (s.usb.mode != usbdisk::UNUSED) s.usb.mode = usbdisk::OFF; }      // the drive has something that the copy doesn't
	bool to_usb(int f, u32 sector, const u8 *bytes)          // true if there is nothing to do
	{
		if (s.usb.mode == usbdisk::UNUSED) return true;
		usbdisk::Mirror<Host> usb{ s.usb, host };
		return usb.prepare(discsave::MOST, [&](u32 at, u8 *b) { return host.read(f, static_cast<u64>(at) * discsave::SECTOR, b, discsave::SECTOR) == static_cast<int>(discsave::SECTOR); }) && usb.save(sector, bytes);
	}
	static bool same(const u8 *a, const u8 *b, u32 n) { for (u32 i = 0; i < n; i++) if (a[i] != b[i]) return false; return true; }
	/* A discsave::Block. s.one gets its bytes, and s.two what the file has there now, because most of a table stays as it was. */
	[[gnu::optimize("Os")]] int block(int f, u32 address, u32 &number)
	{
		using namespace discsave;
		if (address + sizeof(Block) > MEMORY) return NOT_SEEN;
		const volatile u8 *from = host.memory() + address;
		auto word = [](const volatile u8 *p) { return p[0] | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16 | static_cast<u32>(p[3]) << 24; };
		number = word(from + 4);
		const u32 magic = word(from), sector = word(from + 8), which = word(from + 12), wanted = word(from + 16);
		u32 sum = add_up(add_up(add_up(0x811C9DC5, number), sector), which);
		for (u32 i = 0; i < BLOCK_BYTES; i++) s.one[i] = from[32 + i];
		for (u32 i = 0; i < BLOCK_BYTES; i += 4) sum = add_up(sum, word(s.one + i));
		if (magic != BLOCK_MAGIC || sum != wanted) return NOT_SEEN;
		if (f < 0) return f;
		const u64 at = static_cast<u64>(sector) * discsave::SECTOR;
		if (sector % TOGETHER || sector >= MOST || s.usb.mode == usbdisk::OFF || host.read(f, at, s.two, BLOCK_BYTES) != static_cast<int>(BLOCK_BYTES)) return -1;
		u32 first = BLOCK_BYTES, end = 0;
		for (u32 i = 0; i < TOGETHER; i++) {
			const u32 k = i * discsave::SECTOR;
			if (!(which >> i & 1) || same(s.one + k, s.two + k, discsave::SECTOR)) continue;
			if (!to_usb(f, sector + i, s.one + k)) { lost(); return -1; }
			for (u32 x = k; x < k + discsave::SECTOR; x++) { s.two[x] = s.one[x]; asm volatile("" : : : "memory"); }
			if (!end) first = k;
			end = k + discsave::SECTOR;
		}
		if (!end) return BLOCK_BYTES;
		const int size = static_cast<int>(end - first);         // and is it really there?
		if (host.write(f, at + first, s.two + first, size) >= 0 && host.read(f, at + first, s.one + first, size) == size && same(s.one + first, s.two + first, end - first)) return BLOCK_BYTES;
		lost();
		return -1;
	}
	void add(u32 b) { s.bytes[s.cursor] = static_cast<u8>(b); s.cursor = (s.cursor + 1) % discsave::SECTOR; }
	static void little(u8 *p, u32 v) { for (int i = 0; i < 4; i++) p[i] = static_cast<u8>(v >> 8 * i); }
	/* Like the emulator's own reading: returns the number of bytes, or an error below 0. */
	int read(int fd, u64 at, u8 *to, int size)
	{
		if (!s.on || size <= 0) return host.image(fd, at, to, size);
		if (s.save && at >= static_cast<u64>(s.save) * SECTOR && at < static_cast<u64>(s.save + discsave::SECTORS) * SECTOR) return save(at - static_cast<u64>(s.save) * SECTOR, to, size);
		for (u64 left = static_cast<u64>(size); left; ) {
			const u32 sector = static_cast<u32>(at / SECTOR);
			const int i = find(sector);
			if (i < -1) return i;
			u64 n = left;                                         // how much comes from the same place
			if (i >= 0) {
				const u8 *r = s.page + static_cast<u32>(i) % (PAGE / 16) * 16;
				const u64 inside = at - static_cast<u64>(big(r)) * SECTOR, bytes = big(r + 4), all = (bytes + SECTOR - 1) / SECTOR * SECTOR;
				if (inside < all) {
					if (n > all - inside) n = all - inside;
					u64 real = inside < bytes ? bytes - inside : 0;
					if (real > n) real = n;
					if (real) {
						const int f = open(big(r + 8));
						if (f < 0) return f;
						const int got = host.read(f, static_cast<u64>(big(r + 12)) * SECTOR + inside, to, static_cast<int>(real));
						if (got < 0) return got;
						if (got < static_cast<int>(real)) real = static_cast<u64>(got);      // the file became shorter
					}
					zero(to + real, n - real);
					at += n; to += n; left -= n;
					continue;
				}
			}
			const u32 next = static_cast<u32>(i + 1);              // where the next range begins
			if (next < s.ranges) {
				u32 begin;
				if (next % (PAGE / 16)) begin = i < 0 ? big(s.index) : big(s.page + next % (PAGE / 16) * 16);
				else begin = big(s.index + next / (PAGE / 16) * 4);
				const u64 gap = static_cast<u64>(begin) * SECTOR - at;
				if (n > gap) n = gap;
			}
			if (at >= s.image) zero(to, n);
			else {
				if (n > s.image - at) n = s.image - at;
				const int got = host.image(fd, at, to, static_cast<int>(n));
				if (got != static_cast<int>(n)) return got < 0 ? got : -1;
			}
			at += n; to += n; left -= n;
		}
		return size;
	}
};
}
