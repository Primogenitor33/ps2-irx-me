// How mods save something on a PS3. The game can only read its disc, so there are sectors behind the real ones where reading is a command: the
// emulator's patch (disc.hpp) puts together 512 bytes that way and writes them into overlay.vfs, discfs.irx gives the commands. disc.map says
// where these sectors begin. Nobody else reads there.
//
// A command is one sector read by itself. Its answer shows the 512 bytes as they are now, so nothing is written before all of them are
// right, and a command that got lost or came twice is noticed.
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
	SECTORS = PAIR + 128 * 128,
};
/* The answer, numbers little-endian: magic, command, where the next byte goes, result (an error below 0, 512 after LOAD),
   1 if there is an overlay.vfs. At BYTES the 512 bytes. */
constexpr u32 AT_COMMAND = 8, AT_CURSOR = 12, AT_RESULT = 16, AT_FOUND = 20, BYTES = 512;
constexpr u8 MAGIC[8] = { 'I', 'R', 'X', 'M', 'E', 'S', 'A', 'V' };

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
}
