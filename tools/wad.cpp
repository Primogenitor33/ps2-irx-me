// Insomniac's WAD compression, as in Ratchet & Clank: an LZ format close to LZO1X.
// The game unpacks it in pieces of 8 KB, so nothing may cross such a border. The
// format is described by the game's own unpacker, at 20B618 in the title screen.
//
//   "WAD", packed size with these 16 bytes (4), 9 zeros, then packets:
//   00-0F  literals: 3 + low bits, or 18 + next byte. Never two in a row
//   10-1F  copy from 16385.. bytes back; with distance 0: end of this 8 KB piece, or nothing (11)
//   20-3F  copy up to 16384 bytes back
//   40-FF  copy 3 to 8 bytes, up to 2048 back
//   The low two bits of the last byte but one of a copy: that many literals follow.
#include "tool.hpp"
#include <algorithm>

constexpr std::size_t HEADER = 16, PIECE = 0x2000;

Bytes wad_unpack(std::span<const u8> d)
{
	if (d.size() < HEADER || std::memcmp(d.data(), "WAD", 3)) fail("not WAD-compressed data");
	const std::size_t end = at<u32>(d, 3);
	if (end < HEADER || end > d.size()) fail("the WAD data is damaged: size");
	std::size_t s = HEADER;
	Bytes out;
	auto next = [&] { if (s >= end) fail("the WAD data is damaged: it ends too early"); return d[s++]; };
	auto literals = [&](std::size_t n) { while (n--) out.push_back(next()); };
	if (s < end && d[s] > 17) literals(next() - 17u);
	while (s < end) {
		u32 f = next(), n, back;
		if (f < 0x10) { literals(f ? f + 3 : next() + 18u); continue; }
		if (f >= 0x40) {
			n = (f >> 5) + 1;
			back = next() * 8 + (f >> 2 & 7) + 1;
		} else {
			const bool far = f < 0x20;
			const u32 mask = far ? 7 : 31;
			n = f & mask;
			if (!n) n = next() + mask;
			u32 a = next();
			back = (a >> 2) + next() * 64;
			if (!far) { n += 2; back++; }
			else if (back += (f & 8) << 11) { n += 2; back += 0x4000; }
			else if (n == 1) n = 0;
			else { s = HEADER + (s - HEADER + PIECE - 1) / PIECE * PIECE; continue; }
		}
		if (n && back > out.size()) fail("the WAD data is damaged: distance");
		while (n--) out.push_back(out[out.size() - back]);
		literals(d[s - 2] & 3);
	}
	return out;
}

Bytes wad_pack(std::span<const u8> d)
{
	Bytes out;                                                // without the header
	auto room = [&](std::size_t n) {                          // true if a new piece was started
		if (out.size() % PIECE + n + 3 <= PIECE) return false;
		out.insert(out.end(), { 0x12, 0, 0 });
		out.resize((out.size() + PIECE - 1) / PIECE * PIECE);
		return true;
	};
	bool after_literals = false;
	auto packet = [&](std::initializer_list<u32> head, std::size_t from, std::size_t count) {
		room(head.size() + count);
		for (u32 b : head) out.push_back(static_cast<u8>(b));
		out.insert(out.end(), d.begin() + from, d.begin() + from + count);
		after_literals = false;
	};
	auto run = [&](std::size_t from, std::size_t count) {     // literals that didn't fit into the copy before
		while (count) {
			if (count < 4) { packet({ 0x11, static_cast<u32>(count), 0 }, from, count); return; }
			const std::size_t n = std::min<std::size_t>(count, 273);
			if (!room(2 + n) && after_literals) { packet({ 0x11, 0, 0 }, 0, 0); room(2 + n); }
			if (n <= 18) out.push_back(static_cast<u8>(n - 3)); else { out.push_back(0); out.push_back(static_cast<u8>(n - 18)); }
			out.insert(out.end(), d.begin() + from, d.begin() + from + n);
			after_literals = true;
			from += n; count -= n;
		}
	};
	constexpr int BITS = 15;
	std::vector<int> head(1 << BITS, -1), before(d.size(), -1);
	auto hash = [&](std::size_t i) { return (d[i] | d[i + 1] << 8 | d[i + 2] << 16) * 2654435761u >> (32 - BITS); };
	auto enter = [&](std::size_t i) { if (i + 3 <= d.size()) { auto h = hash(i); before[i] = head[h]; head[h] = static_cast<int>(i); } };
	auto longest = [&](std::size_t i, std::size_t &back) {
		std::size_t best = 0;
		if (i + 3 > d.size()) return best;
		int tries = 128;
		for (int j = head[hash(i)]; j >= 0 && i - j <= 0x4000 && tries--; j = before[j]) {
			std::size_t n = 0, most = std::min<std::size_t>(d.size() - i, 288);
			while (n < most && d[j + n] == d[i + n]) n++;
			if (n > best) { best = n; back = i - j; }
		}
		return best >= 3 ? best : 0;
	};
	std::size_t i = 0, start = 0, length = 0, back = 0;       // literals since start, the copy that waits for them
	auto flush = [&](std::size_t to) {
		std::size_t count = to - start;
		if (length) {
			const std::size_t small = count < 4 ? count : 0;
			const u32 a = static_cast<u32>(back - 1), low = static_cast<u32>(small);
			if (length <= 8 && back <= 2048) packet({ static_cast<u32>(length - 1) << 5 | (a & 7) << 2 | low, a >> 3 }, start, small);
			else if (length <= 33) packet({ 0x20 | static_cast<u32>(length - 2), (a & 63) << 2 | low, a >> 6 }, start, small);
			else packet({ 0x20, static_cast<u32>(length - 33), (a & 63) << 2 | low, a >> 6 }, start, small);
			start += small; count -= small;
		}
		run(start, count);
		start = to;
	};
	while (i < d.size()) {
		std::size_t b = 0, n = longest(i, b);
		if (!n) { enter(i++); continue; }
		flush(i);
		length = n; back = b;
		for (std::size_t k = 0; k < n; k++) enter(i + k);
		i += n; start = i;
	}
	flush(i);
	Bytes all{ 'W', 'A', 'D' };
	const u32 size = static_cast<u32>(out.size() + HEADER);
	for (int k = 0; k < 4; k++) all.push_back(static_cast<u8>(size >> 8 * k));
	all.resize(HEADER);
	all.insert(all.end(), out.begin(), out.end());
	if (wad_unpack(all) != Bytes(d.begin(), d.end())) fail("internal error: the WAD packer made a mistake");
	return all;
}
