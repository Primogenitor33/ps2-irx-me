// A small file system inside one file of fixed size, "overlay.vfs". A real console writes
// into it, so that the drive's own file system is never changed: nothing but the contents of
// that one file. The driver (hw/irxmefs), the tool on the PC (irxme vfs) and the tests share
// this code.
//
//   sector 0    table A    a header, the list of files, which block follows which
//   sector 16   table B    the same, one step older or newer
//   sector 32   blocks 1, 2, ...
//
// A block that the last saved table uses is never written to. Changes go to free blocks,
// commit() then writes the older of the two tables, its header last. If the power fails at any
// point, the other table is still there with everything it refers to.
#pragma once

namespace irxme::vfs {
using byte = unsigned char;
using half = unsigned short;
using word = unsigned int;
static_assert(sizeof(half) == 2 && sizeof(word) == 4);

constexpr int FILES = 64, BLOCKS = 1024, NAME = 52;          // block 0 stands for "none"
constexpr word TABLE = 16, DATA = 2 * TABLE;                 // sectors
constexpr half END = 0xFFFF;
constexpr word SMALLEST = 64 * 1024, LARGEST = 64 * 1024 * 1024;
enum : half { USED = 1, HIDDEN = 2, UNFINISHED = 4 };        // HIDDEN: the file of this name below was deleted
enum : int { NOT_FOUND = -2, IO_ERROR = -5, NO_MEMORY = -12, BUSY = -16, INVALID = -22, FULL = -28, READ_ONLY = -30, NAME_TOO_LONG = -36 };

struct Header { char magic[8]; word version, turn, blocks, block_sectors, sum, header_sum; };
struct File { char name[NAME]; half first, flags; word size, spare; };
struct Table { File files[FILES]; half next[BLOCKS]; };      // next: 0 free, END the last of a file
static_assert(sizeof(File) == 64 && sizeof(Header) == 32 && sizeof(Table) == 12 * 512);

constexpr byte lower(byte c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
// "/A//B.BIN", "./a/b.bin" and "A\B.BIN" are the same file. The next letter of a path, 0 at the end.
struct Path {
	const char *p;
	bool fresh = true, first = true, slash = false;
	byte next()
	{
		for (;;) {
			if (slash) { slash = false; return '/'; }
			if (*p == '/' || *p == '\\') { fresh = true; p++; continue; }
			if (fresh && *p == '.' && (!p[1] || p[1] == '/' || p[1] == '\\')) { p++; continue; }
			if (!*p) return 0;
			if (fresh) { slash = !first; fresh = first = false; if (slash) continue; }
			return *p++;
		}
	}
};
inline bool same_path(const char *a, const char *b)
{
	Path x{ a }, y{ b };
	for (;;) { byte c = lower(x.next()); if (c != lower(y.next())) return false; if (!c) return true; }
}

// Device: bool read(word sector, void *, word count), bool write(word sector, const void *, word count),
// bool flush(). Sectors have 512 bytes, addresses are multiples of 4.
template <class Device> struct Vfs {
	Device &device;
	Table &t;                                            // the caller provides the memory
	word turn = 0, blocks = 0, block_sectors = 0;
	word fresh[BLOCKS / 32], held[BLOCKS / 32];          // new since the last commit; free only after the next
	alignas(16) byte sector[512];
	bool usable = false;

	static bool bit(const word *m, word i) { return m[i >> 5] >> (i & 31) & 1; }
	static void set(word *m, word i) { m[i >> 5] |= 1u << (i & 31); }
	static void copy(void *to, const void *from, word n) { for (word i = 0; i < n; i++) static_cast<byte *>(to)[i] = static_cast<const byte *>(from)[i]; }
	static void clear(void *to, word n) { for (word i = 0; i < n; i++) static_cast<volatile byte *>(to)[i] = 0; }
	static word sum_of(const void *p, word words)
	{
		word s = 0x811C9DC5;
		for (word i = 0; i < words; i++) s = (s ^ static_cast<const word *>(p)[i]) * 0x01000193u + (s >> 17);
		return s;
	}
	void forget() { clear(fresh, sizeof(fresh)); clear(held, sizeof(held)); }

	// ---- the two tables
	static bool is(const Header &h) { const char m[] = "IRXMEVFS"; for (int i = 0; i < 8; i++) if (h.magic[i] != m[i]) return false; return true; }
	int header(int slot, Header &h, word sectors)        // 1 good, 0 damaged, or an error
	{
		if (!device.read(slot * TABLE, sector, 1)) return IO_ERROR;
		copy(&h, sector, sizeof(h));
		return is(h) && h.version == 1 && h.header_sum == sum_of(&h, 7) && h.block_sectors && h.block_sectors <= 128
			&& h.blocks > 1 && h.blocks <= BLOCKS && DATA + (h.blocks - 1) * h.block_sectors <= sectors;
	}
	bool sound() const                                    // the table makes sense: no block in use twice
	{
		word seen[BLOCKS / 32];
		clear(seen, sizeof(seen));
		for (auto &f : t.files) {
			if (!f.flags) continue;
			word n = 0;
			bool ended = false;
			for (int i = 0; i < NAME; i++) ended = ended || !f.name[i];
			if (!ended) return false;
			for (word b = f.first; b && b != END; b = t.next[b], n++) {
				if (b >= blocks || bit(seen, b) || !t.next[b]) return false;
				set(seen, b);
			}
			if (f.size > n * block_sectors * 512 || (n && f.size <= (n - 1) * block_sectors * 512)) return false;
		}
		return true;
	}
	int mount(word sectors)
	{
		Header h[2];
		int good[2] = { header(0, h[0], sectors), header(1, h[1], sectors) };
		usable = false;
		if (good[0] < 0 && good[1] < 0) return IO_ERROR;
		for (int tries = 0; tries < 2; tries++) {
			int s = good[0] > 0 && (good[1] <= 0 || static_cast<int>(h[0].turn - h[1].turn) > 0) ? 0 : 1;
			if (good[s] <= 0) break;
			good[s] = 0;
			if (!device.read(s * TABLE + 1, &t, sizeof(Table) / 512) || sum_of(&t, sizeof(Table) / 4) != h[s].sum) continue;
			blocks = h[s].blocks; block_sectors = h[s].block_sectors; turn = h[s].turn;
			if (!sound()) continue;
			forget();
			for (auto &f : t.files) if (f.flags & UNFINISHED) drop(f);   // the power failed while it was written
			forget();
			usable = true;
			// What was dropped just now is still in the saved table, but nobody will miss it.
			return 0;
		}
		return INVALID;
	}
	int commit()
	{
		if (!usable) return READ_ONLY;
		Header h{};
		const char m[] = "IRXMEVFS";
		copy(h.magic, m, 8);
		h.version = 1; h.turn = turn + 1; h.blocks = blocks; h.block_sectors = block_sectors;
		h.sum = sum_of(&t, sizeof(Table) / 4);
		h.header_sum = sum_of(&h, 7);
		word at = (h.turn & 1) * TABLE;
		clear(sector, 512);
		copy(sector, &h, sizeof(h));
		// The data has to be on the drive before the table, and the table before its header.
		if (!device.flush() || !device.write(at + 1, &t, sizeof(Table) / 512) || !device.flush() || !device.write(at, sector, 1) || !device.flush()) {
			usable = false;                              // what the drive holds now is unknown: change nothing more
			return IO_ERROR;
		}
		turn = h.turn;
		forget();
		return 0;
	}
	int format(word sectors)
	{
		if (sectors < SMALLEST / 512 || sectors > LARGEST / 512) return INVALID;
		for (block_sectors = 2; (sectors - DATA) / block_sectors > BLOCKS - 1; block_sectors *= 2) ;
		blocks = (sectors - DATA) / block_sectors + 1;
		clear(&t, sizeof(t));
		forget();
		turn = 0;
		usable = true;
		int r = commit();
		return r ? r : commit();                         // both tables
	}

	// ---- files
	File *find(const char *path)
	{
		for (auto &f : t.files) if (f.flags && !(f.flags & UNFINISHED) && same_path(f.name, path)) return &f;
		return nullptr;
	}
	// A new file. It takes the place of the one with the same name in finish().
	int create(const char *path, File *&out)
	{
		if (!usable) return READ_ONLY;
		for (auto &f : t.files) {
			if (f.flags) continue;
			Path p{ path };
			int n = 0;
			clear(&f, sizeof(f));
			for (byte c; (c = p.next()); f.name[n++] = c) if (n == NAME - 1) { clear(&f, sizeof(f)); return NAME_TOO_LONG; }
			if (!n) return INVALID;
			f.flags = USED | UNFINISHED;
			out = &f;
			return 0;
		}
		return FULL;
	}
	int finish(File &f)
	{
		if (f.flags & UNFINISHED) {
			if (File *old = find(f.name)) drop(*old);
			f.flags &= ~UNFINISHED;
		}
		return commit();
	}
	void release(word b)
	{
		t.next[b] = 0;
		if (!bit(fresh, b)) set(held, b);
		fresh[b >> 5] &= ~(1u << (b & 31));
	}
	void drop(File &f)
	{
		for (word b = f.first, n; b && b != END; b = n) { n = t.next[b]; release(b); }
		clear(&f, sizeof(f));
	}
	word last_taken = 0;
	word take()
	{
		for (word i = 1; i < blocks; i++) {
			word b = (last_taken + i - 1) % (blocks - 1) + 1;    // goes round, so that not always the same ones wear out
			if (t.next[b] || bit(held, b)) continue;
			set(fresh, b);
			t.next[b] = END;
			return last_taken = b;
		}
		return 0;
	}
	word room() const { word n = 0; for (word b = 1; b < blocks; b++) n += !t.next[b] && !bit(held, b); return n * block_sectors * 512; }
	word place(word b) const { return DATA + (b - 1) * block_sectors; }

	int read(const File &f, word position, void *to, word length)
	{
		if (position >= f.size) return 0;
		if (length > f.size - position) length = f.size - position;
		const word bytes = block_sectors * 512;
		word b = f.first, done = 0;
		for (word i = position / bytes; i && b != END; i--) b = t.next[b];
		while (done < length && b && b != END) {
			word in = (position + done) % bytes, off = in & 511, n;
			byte *at = static_cast<byte *>(to) + done;
			if (!off && length - done >= 512 && !(reinterpret_cast<__UINTPTR_TYPE__>(at) & 3)) {
				n = (bytes - in) / 512;
				if (n > (length - done) / 512) n = (length - done) / 512;
				if (!device.read(place(b) + in / 512, at, n)) return done ? static_cast<int>(done) : IO_ERROR;
				n *= 512;
			} else {
				n = 512 - off;
				if (n > length - done) n = length - done;
				if (!device.read(place(b) + in / 512, sector, 1)) return done ? static_cast<int>(done) : IO_ERROR;
				copy(at, sector + off, n);
			}
			done += n;
			if (in + n == bytes) b = t.next[b];
		}
		return done;
	}
	// position is at most the size. Returns less than length when there is no more room.
	int write(File &f, word position, const void *from, word length)
	{
		if (!usable) return READ_ONLY;
		if (position > f.size || length > LARGEST) return INVALID;
		const word bytes = block_sectors * 512;
		word before = 0, b = f.first, done = 0;
		for (word i = position / bytes; i; i--) { before = b; b = t.next[b]; }
		while (done < length) {
			word at = position + done, in = at % bytes, n = bytes - in, start = at - in;
			if (n > length - done) n = length - done;
			if (!b || b == END) {
				word add = take();
				if (!add) break;
				(before ? t.next[before] : f.first) = add;
				b = add;
			} else if (!bit(fresh, b)) {                     // the saved table needs the old contents: work on a copy
				word add = take();
				if (!add) break;
				word used = f.size - start;
				if (used > bytes) used = bytes;
				bool ok = true;
				for (word s = 0; ok && s * 512 < used; s++) {
					if (s * 512 >= in && s * 512 + 512 <= in + n) continue;    // replaced as a whole anyway
					ok = device.read(place(b) + s, sector, 1) && device.write(place(add) + s, sector, 1);
				}
				if (!ok) { release(add); return done ? static_cast<int>(done) : IO_ERROR; }
				word after = t.next[b];
				release(b);
				t.next[add] = after;
				(before ? t.next[before] : f.first) = add;
				b = add;
			}
			for (word put = 0; put < n; ) {
				word s = place(b) + (in + put) / 512, off = (in + put) & 511, k;
				const byte *p = static_cast<const byte *>(from) + done + put;
				bool ok;
				if (!off && n - put >= 512 && !(reinterpret_cast<__UINTPTR_TYPE__>(p) & 3)) {
					k = (n - put) / 512;
					ok = device.write(s, p, k);
					k *= 512;
				} else {
					k = 512 - off;
					if (k > n - put) k = n - put;
					if (start + (in + put - off) < f.size) ok = device.read(s, sector, 1); else { clear(sector, 512); ok = true; }
					copy(sector + off, p, k);
					ok = ok && device.write(s, sector, 1);
				}
				if (!ok) return trouble(f);
				put += k;
				if (at + put > f.size) f.size = at + put;
			}
			done += n;
			before = b;
			b = t.next[b];
		}
		if (done < length && !done) return FULL;
		return done;
	}
	int trouble(File &f)                                     // a block may hang on the end without contents: let it go
	{
		const word bytes = block_sectors * 512, want = (f.size + bytes - 1) / bytes;
		word before = 0, b = f.first;
		for (word i = 0; i < want && b && b != END; i++) { before = b; b = t.next[b]; }
		(before ? t.next[before] : f.first) = before ? END : 0;
		for (word n; b && b != END; b = n) { n = t.next[b]; release(b); }
		return IO_ERROR;
	}
	int remove(const char *path, bool below)                 // below: there is a file of this name underneath
	{
		File *f = find(path), *hide = nullptr;
		if (f && f->flags & HIDDEN) return NOT_FOUND;
		if (!f && !below) return NOT_FOUND;
		if (below) { if (int r = create(path, hide)) return r; hide->flags |= HIDDEN; return finish(*hide); }
		drop(*f);
		return commit();
	}
};
}
