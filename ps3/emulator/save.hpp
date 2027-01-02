// How mods save something on a PS3. The game can only read its disc, so there are sectors behind the real ones where reading is a command: the
// emulator's patch (disc.hpp) puts together 512 bytes that way and writes them into overlay.vfs, discfs.irx gives the commands. disc.map says
// where these sectors begin. Nobody else reads there.
//
// A command is one sector read by itself. Its answer shows the 512 bytes as they are now, so nothing is written before all of them are
// right, and a command that got lost or came twice is noticed.
//
// That takes a read for every two bytes. So there is a faster way for up to four sectors: they wait in the game's memory, one command says
// where, and the patch gets them from there (Block). The emulator keeps changes to that memory to itself for a while, so there is a sum. If the
// patch doesn't see the right bytes, the slow way is used.
#pragma once

namespace discsave {
using u8 = unsigned char; using u32 = unsigned int;
constexpr u32 SECTOR = 512, MOST = 2048;                  // of overlay.vfs: 1 MB, as the launcher makes it
constexpr char NAME[] = "overlay.vfs";

enum : u32 {
	FILE = 0,                                                // 512 sectors of the disc with what is in overlay.vfs now. No commands
	SEEK = 512,                                              // + 0..511: where the next byte goes
	LOAD = 1024,                                             // + sector of overlay.vfs: take what is there now
	WRITE = LOAD + MOST,                                     // + sector of overlay.vfs: write the 512 bytes there
	BYTE = WRITE + MOST,                                     // + 0..255: the next byte
	CLEAR = BYTE + 256,                                      // all zeros
	STATUS,                                                  // only the answer
	PAIR = 8192,                                             // + first + second * 128: the next two bytes, both below 128. Most is text and zeros
	BLOCK = PAIR + 128 * 128,                                // + address / 256 of a Block in the game's memory: write what is in it
	SECTORS = BLOCK + 8192,
};
/* The answer, numbers little-endian: magic, command, where the next byte goes, result (an error below 0, 512 after LOAD),
   1 if there is an overlay.vfs. At BYTES the 512 bytes. */
constexpr u32 AT_COMMAND = 8, AT_CURSOR = 12, AT_RESULT = 16, AT_FOUND = 20, AT_NUMBER = 24, BYTES = 512;
constexpr u8 MAGIC[8] = { 'I', 'R', 'X', 'M', 'E', 'S', 'A', 'V' };

/* Numbers little-endian. After BLOCK the answer has its number, and as the result BLOCK_BYTES, NOT_SEEN or an error below 0. */
constexpr u32 TOGETHER = 4, BLOCK_BYTES = TOGETHER * SECTOR, MEMORY = 2 * 1024 * 1024, NOT_SEEN = 1;
struct Block {
	u32 magic, number, sector, which, sum, spare[3];         // number: another one each time. which: a bit for each sector that is to be written
	u8 bytes[BLOCK_BYTES];
};
constexpr u32 BLOCK_MAGIC = 0x4B4C4249;                   // "IBLK"
static_assert(sizeof(Block) == 32 + BLOCK_BYTES);
constexpr u32 add_up(u32 sum, u32 v) { return (sum ^ v) * 0x01000193u + (sum >> 17); }

/* The game's side. Disc: const u8 *ask(u32 sector) reads one of these sectors, really from the disc each time. Null if that failed. */
template <class Disc> struct Writer {
	Disc &disc;
	u32 asked = 0;                                           // how many, for the tests

	static u32 number(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<u32>(p[3]) << 24; }
	const u8 *ask(u32 command, u32 cursor)
	{
		const u8 *b = disc.ask(command);
		asked++;
		if (!b || number(b + AT_COMMAND) != command || number(b + AT_CURSOR) != cursor) return nullptr;
		for (u32 i = 0; i < 8; i++) if (b[i] != MAGIC[i]) return nullptr;
		return b;
	}
	bool ready()
	{
		const u8 *b = disc.ask(STATUS);                         // the cursor can be anywhere
		if (!b || number(b + AT_COMMAND) != STATUS || !number(b + AT_FOUND)) return false;
		for (u32 i = 0; i < 8; i++) if (b[i] != MAGIC[i]) return false;
		return true;
	}
	static u32 different(const u8 *a, const u8 *b) { u32 n = 0; for (u32 i = 0; i < SECTOR; i++) n += a[i] != (b ? b[i] : 0); return n; }

	bool write(u32 sector, const u8 *from)
	{
		for (int i = 0; i < 3; i++) if (sector < MOST && attempt(sector, from)) return true;
		return false;
	}
	bool attempt(u32 sector, const u8 *from)
	{
		const u8 *b = ask(LOAD + sector, 0);
		if (!b || number(b + AT_RESULT) != SECTOR) return false;
		const u32 change = different(from, b + BYTES);
		if (!change) return true;                               // it's there already, as most of the table is
		if (different(from, nullptr) < change && !(b = ask(CLEAR, 0))) return false;
		for (u32 i = 0, cursor = 0; i < SECTOR; ) {
			const u8 *now = b + BYTES;
			const bool pair = i + 1 < SECTOR && from[i] < 128 && from[i + 1] < 128;
			if (now[i] == from[i] && !(pair && cursor == i && now[i + 1] != from[i + 1])) { i++; continue; }
			if (cursor != i && !(b = ask(SEEK + i, i))) return false;
			const u32 next = i + (pair ? 2 : 1);
			b = ask(pair ? PAIR + from[i] + from[i + 1] * 128 : BYTE + from[i], next % SECTOR);
			if (!b) return false;
			cursor = i = next;
		}
		if (different(from, b + BYTES)) return false;
		b = ask(WRITE + sector, 0);
		if (!b || static_cast<int>(number(b + AT_RESULT)) < 0) return false;
		b = ask(LOAD + sector, 0);                              // is it really there?
		return b && number(b + AT_RESULT) == SECTOR && !different(from, b + BYTES);
	}
};

/* overlay.vfs for irxme/vfs.hpp. What is written waits in a Block until something else is written, or flush(), because mods often write a few
   letters at a time. An error can come that much later, so after one nothing is written anymore, and the table on the drive stays the old one.
   Disc also has: bool file(u32 sector, void *to, u32 n) reads overlay.vfs, u32 settle(const void *, u32 size) makes the emulator write the
   memory back and returns its address. */
template <class Disc> struct Gather {
	Disc &disc;
	Block *block = nullptr;                                  // at a multiple of 256. Without one everything goes the slow way
	bool failed = false;
	u32 asked = 0, slow = 0;                                 // slow: how often it went that way, for the tests

	static void copy(void *to, const void *from, u32 n) { for (u32 i = 0; i < n; i++) static_cast<u8 *>(to)[i] = static_cast<const u8 *>(from)[i]; }
	bool waits(u32 sector) const { return block && block->which && sector / TOGETHER == block->sector / TOGETHER && block->which >> sector % TOGETHER & 1; }
	void begin(Block *b) { block = b; b->which = b->number = 0; }
	bool read(u32 sector, void *to, u32 n)
	{
		u8 *p = static_cast<u8 *>(to);
		if (n != 1 || !waits(sector)) if (!disc.file(sector, to, n)) return false;
		for (u32 i = 0; i < n; i++) if (waits(sector + i)) copy(p + i * SECTOR, block->bytes + (sector + i) % TOGETHER * SECTOR, SECTOR);
		return true;
	}
	bool write(u32 sector, const void *from, u32 n)
	{
		const u8 *p = static_cast<const u8 *>(from);
		for (u32 i = 0; i < n; i++, sector++, p += SECTOR) {
			if (failed) return false;
			if (!block) { if (!one(sector, p)) return false; continue; }
			if (block->which && block->sector != sector / TOGETHER * TOGETHER && !flush()) return false;
			block->sector = sector / TOGETHER * TOGETHER;
			copy(block->bytes + sector % TOGETHER * SECTOR, p, SECTOR);
			block->which |= 1u << sector % TOGETHER;
		}
		return true;
	}
	bool flush()
	{
		if (failed) return false;
		if (!block || !block->which) return true;
		int r = send();
		if (!r) {
			slow++;
			r = 1;
			for (u32 i = 0; i < TOGETHER && r > 0; i++) if (block->which >> i & 1 && !one(block->sector + i, block->bytes + i * SECTOR)) r = -1;
		}
		block->which = 0;
		return r > 0;
	}
	bool one(u32 sector, const u8 *from)
	{
		Writer<Disc> w{ disc };
		failed = !w.write(sector, from);
		asked += w.asked;
		return !failed;
	}
	int send()                                               // 1 written, 0 the patch can't see it, -1 an error
	{
		const u32 *words = reinterpret_cast<const u32 *>(block->bytes);
		block->magic = BLOCK_MAGIC;
		for (int i = 0; i < 4; i++) {
			block->number++;
			u32 sum = add_up(add_up(add_up(0x811C9DC5, block->number), block->sector), block->which);
			for (u32 k = 0; k < BLOCK_BYTES / 4; k++) sum = add_up(sum, words[k]);
			block->sum = sum;
			const u32 command = BLOCK + disc.settle(block, sizeof(Block)) / 256;
			const u8 *b = disc.ask(command);
			asked++;
			if (!b || Writer<Disc>::number(b + AT_COMMAND) != command || Writer<Disc>::number(b + AT_NUMBER) != block->number) continue;
			bool ours = true;
			for (u32 k = 0; k < 8; k++) ours = ours && b[k] == MAGIC[k];
			const u32 result = Writer<Disc>::number(b + AT_RESULT);
			if (ours && result == BLOCK_BYTES) return 1;
			if (ours && static_cast<int>(result) < 0) { failed = true; return -1; }
		}
		return 0;
	}
};
}
