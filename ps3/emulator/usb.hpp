// Mod saves on a USB drive, while the game runs. The game reads them from a copy on the PS3's hard drive, which the launcher makes before the
// start. Every sector is written to the drive first, and to the copy only if that went well. If something is wrong with the drive, mods get
// an error for everything they save until the next start of the game.
//
// Nothing of the drive's file system is ever changed. The launcher has made the file with its full size, we look up where its sectors are, and
// write only those, and only if the file is in the same state as the copy. FAT32 and FAT16, as the PS3 itself knows them.
//
// Runs inside ps2_netemu, and in test.cpp on a PC. Host: usb_start, usb_drives, usb_bulk, pause.
#pragma once
#include <cstdint>

namespace usbdisk {
using u8 = std::uint8_t; using u32 = std::uint32_t; using u64 = std::uint64_t;
constexpr u32 SECTOR = 512, RUNS = 32, DRIVES = 2;        // RUNS: in how many pieces the file may be
constexpr u32 SECOND = 16;                                // the sector of overlay.vfs with the other header, see irxme/vfs.hpp

enum Mode : u8 { UNUSED, NEW, ON, OFF };                  // UNUSED: mods save on the PS3. OFF: something is wrong with the drive
struct State {                                            // zero at first
	u8 sector[SECTOR], fat[SECTOR], other[SECTOR];
	u8 cbw[32], csw[16], path[64];
	u32 first[RUNS], count[RUNS], runs;                      // where the file is
	u32 tag, have_fat;                                       // the sector in fat, + 1
	u32 base, tables, data, root, root_sectors, per_cluster, clusters;
	u8 drive, mode;
	bool wide, started;                                      // wide: FAT32
};

template <class Host> struct Mirror {
	State &s;
	Host &host;

	static u32 half(const u8 *p) { return p[0] | static_cast<u32>(p[1]) << 8; }
	static u32 word(const u8 *p) { return half(p) | half(p + 2) << 16; }
	static void put(u8 *p, u32 v) { for (u32 i = 0; i < 4; i++) { p[i] = static_cast<u8>(v >> 8 * i); asm volatile("" : : : "memory"); } }
	static void clear(u8 *p, u32 n) { for (; n; n--) { *p++ = 0; asm volatile("" : : : "memory"); } }

	/* ---- the drive: SCSI commands, each in three transfers ---- */
	bool send(u32 operation, u32 at, u8 *data, u32 size, bool in)
	{
		clear(s.cbw, 31);
		put(s.cbw, 0x43425355); put(s.cbw + 4, ++s.tag); put(s.cbw + 8, size);
		s.cbw[12] = in ? 0x80 : 0;
		s.cbw[14] = operation >= 0x20 ? 10 : 6;
		u8 *c = s.cbw + 15;
		c[0] = static_cast<u8>(operation);
		if (operation == 0x03) c[4] = static_cast<u8>(size);
		if (operation == 0x28 || operation == 0x2A) {
			c[2] = static_cast<u8>(at >> 24); c[3] = static_cast<u8>(at >> 16); c[4] = static_cast<u8>(at >> 8); c[5] = static_cast<u8>(at);
			c[8] = 1;
		}
		if (host.usb_bulk(s.drive, false, s.cbw, 31) != 31) return false;
		if (size && host.usb_bulk(s.drive, in, data, size) != static_cast<int>(size)) return false;
		if (host.usb_bulk(s.drive, true, s.csw, 13) != 13) return false;
		return word(s.csw) == 0x53425355 && word(s.csw + 4) == s.tag && !word(s.csw + 8) && !s.csw[12];
	}
	bool read(u32 at, u8 *to) { return send(0x28, at, to, SECTOR, true); }
	bool write(u32 at, u8 *from) { return send(0x2A, at, from, SECTOR, false); }
	bool wake()                                              // a drive says no at first, and why
	{
		for (u32 i = 0; i < 20; i++) {
			if (send(0x00, 0, nullptr, 0, false)) {
				if (!send(0x25, 0, s.sector, 8, true)) return false;      // its size, and that of its sectors: 512, in big-endian
				return !s.sector[4] && !s.sector[5] && s.sector[6] == SECTOR >> 8 && !s.sector[7];
			}
			if (word(s.csw) != 0x53425355 || word(s.csw + 4) != s.tag || s.csw[12] != 1) return false;      // no answer, not a "no"
			if (!send(0x03, 0, s.sector, 18, true)) return false;
			host.pause();
		}
		return false;
	}

	/* ---- FAT ---- */
	static bool is_volume(const u8 *b) { return b[510] == 0x55 && b[511] == 0xAA && (b[0] == 0xEB || b[0] == 0xE9) && half(b + 11) == SECTOR && b[13] && !(b[13] & (b[13] - 1)) && half(b + 14) && b[16]; }
	bool mount()
	{
		const u8 *b = s.sector;
		s.base = 0; s.have_fat = 0;
		if (!read(0, s.sector)) return false;
		if (!is_volume(b)) {
			if (b[510] != 0x55 || b[511] != 0xAA) return false;
			u32 at = 0;
			for (u32 i = 0; i < 4 && !at; i++) {
				const u8 *p = b + 446 + 16 * i;
				if (p[4] == 0x04 || p[4] == 0x06 || p[4] == 0x0B || p[4] == 0x0C || p[4] == 0x0E) at = word(p + 8);
			}
			if (!at || !read(at, s.sector) || !is_volume(b)) return false;
			s.base = at;
		}
		const u32 entries = half(b + 17), all = half(b + 19) ? half(b + 19) : word(b + 32), table = half(b + 22) ? half(b + 22) : word(b + 36);
		s.per_cluster = b[13];
		s.tables = s.base + half(b + 14);
		s.root_sectors = (entries * 32 + SECTOR - 1) / SECTOR;
		const u32 before = half(b + 14) + b[16] * table + s.root_sectors;
		if (!table || all <= before) return false;
		s.clusters = (all - before) / s.per_cluster;
		s.data = s.base + before;
		s.wide = s.clusters >= 65525;
		if (s.clusters < 4085 || s.wide != !entries) return false;      // FAT12, or damaged
		if ((static_cast<u64>(s.clusters) + 2) * (s.wide ? 4 : 2) > static_cast<u64>(table) * SECTOR) return false;
		s.root = s.wide ? word(b + 44) : s.data - s.root_sectors;
		return true;
	}
	bool good(u32 cluster) const { return cluster >= 2 && cluster - 2 < s.clusters; }
	u32 sector_of(u32 cluster) const { return s.data + (cluster - 2) * s.per_cluster; }
	u32 next(u32 cluster)                                    // 0: an error. The last one has a number that isn't good()
	{
		const u32 at = s.tables + cluster / (s.wide ? 128 : 256), i = cluster % (s.wide ? 128 : 256);
		if (s.have_fat != at + 1) {
			s.have_fat = 0;
			if (!read(at, s.fat)) return 0;
			s.have_fat = at + 1;
		}
		return s.wide ? word(s.fat + i * 4) & 0x0FFFFFFF : half(s.fat + i * 2);
	}
	static u8 upper(u8 c) { return c >= 'a' && c <= 'z' ? static_cast<u8>(c - 32) : c; }
	/* Our names are short, so they are either in the entry itself, or in the one before it, which has up to 13 letters of a longer name. */
	static bool same(const u8 *entry, const u8 *longer, const u8 *name, u32 length)
	{
		if (longer) {
			for (u32 i = 0; i < 13; i++) {
				const u8 *c = longer + (i < 5 ? 1 + 2 * i : i < 11 ? 14 + 2 * (i - 5) : 28 + 2 * (i - 11));
				if (c[1] || (i < length ? upper(c[0]) != upper(name[i]) : c[0] != 0)) return false;
				if (i == length) return true;
			}
			return length == 13;
		}
		u32 i = 0;
		for (u32 k = 0; k < 11; k++) {
			if (k == 8 && i < length && name[i] == '.') i++;
			const u8 c = i < length && name[i] != '.' ? upper(name[i++]) : static_cast<u8>(' ');
			if (entry[k] != c) return false;
		}
		return i == length;
	}
	/* Looks in a folder. Its first cluster, 0: the main folder of a FAT16. Returns 0 or the first cluster of what has the name. */
	u32 look(u32 folder, const u8 *name, u32 length, bool want_folder, u32 &size)
	{
		u32 cluster = folder, sectors = folder ? s.per_cluster : s.root_sectors;
		for (u32 n = 0; n < 1024; n++) {                        // never in circles
			bool has_longer = false;
			for (u32 k = 0; k < sectors; k++) {
				if (!read((folder ? sector_of(cluster) : s.root) + k, s.sector)) return 0;
				for (u32 i = 0; i < SECTOR; i += 32) {
					const u8 *e = s.sector + i;
					if (!e[0]) return 0;
					if (e[11] == 0x0F) {
						has_longer = e[0] == 0x41;
						if (has_longer) for (u32 x = 0; x < 32; x++) { s.other[x] = e[x]; asm volatile("" : : : "memory"); }
						continue;
					}
					if (e[0] != 0xE5 && !(e[11] & 0x08) && !(e[11] & 0x10) == !want_folder && (same(e, nullptr, name, length) || (has_longer && same(e, s.other, name, length)))) {
						size = word(e + 28);
						const u32 found = half(e + 26) | (s.wide ? half(e + 20) << 16 : 0);
						return good(found) ? found : 0;
					}
					has_longer = false;
				}
			}
			if (!folder || !good(cluster = next(cluster))) return 0;
		}
		return 0;
	}
	bool find(u32 wanted)                                    // the file at path. wanted: its size in sectors
	{
		u32 at = s.wide ? s.root : 0, size = 0;
		for (const u8 *p = s.path; ; ) {
			u32 n = 0;
			while (p[n] && p[n] != '/') n++;
			at = look(at, p, n, p[n] != 0, size);
			if (!at) return false;
			if (!p[n]) break;
			p += n + 1;
		}
		if (size != wanted * SECTOR) return false;
		s.runs = 0;
		for (u32 got = 0; got < wanted; at = next(at)) {
			if (!good(at)) return false;
			const u32 sector = sector_of(at), n = wanted - got < s.per_cluster ? wanted - got : s.per_cluster;
			if (s.runs && s.first[s.runs - 1] + s.count[s.runs - 1] == sector) s.count[s.runs - 1] += n;
			else {
				if (s.runs == RUNS) return false;
				s.first[s.runs] = sector; s.count[s.runs++] = n;
			}
			got += n;
		}
		return true;
	}
	u32 place(u32 sector) const                              // of the file, on the drive. 0: not in it
	{
		for (u32 i = 0; i < s.runs; i++) {
			if (sector < s.count[i]) return s.first[i] + sector;
			sector -= s.count[i];
		}
		return 0;
	}

	/* ---- the two calls for disc.hpp ---- */
	/* Before a write: is the right drive there? copy(sector, to) reads the copy on the PS3. */
	template <class Copy> bool prepare(u32 sectors, Copy copy)
	{
		if (s.mode != NEW) return s.mode == ON;
		s.mode = OFF;
		const u32 drives = host.usb_drives();
		for (u32 d = 0; d < DRIVES; d++) {
			if (!(drives >> d & 1)) continue;
			s.drive = static_cast<u8>(d);
			if (!wake() || !mount() || !find(sectors)) continue;
			bool equal = true;
			for (u32 h = 0; h <= SECOND && equal; h += SECOND) {      // both headers, which have a sum of all the rest
				equal = read(place(h), s.sector) && copy(h, s.other);
				for (u32 i = 0; i < SECTOR && equal; i++) equal = s.sector[i] == s.other[i];
			}
			if (equal) { s.mode = ON; return true; }
		}
		return false;
	}
	bool save(u32 sector, const u8 *bytes)
	{
		for (u32 i = 0; i < SECTOR; i++) { s.sector[i] = bytes[i]; asm volatile("" : : : "memory"); }
		const u32 at = place(sector);
		if (at && write(at, s.sector)) return true;
		s.mode = OFF;
		return false;
	}
};
}
