// Makes the patched emulator on the console, without the key ever leaving it: decrypt the player's own ps2_netemu with
// their LV2 key, put our code in (ps3/emulator/patch.hpp), and re-sign it (ps3/self). The result goes to a file that
// core.hpp's install() swaps in with a backup. Nothing of Sony's is shipped: only our own bytes, and the player's key.
#pragma once
#include <vector>
#include "../self/self.hpp"
#include "../emulator/patch.hpp"
#include "core.hpp"

namespace launcher {

inline bool read_file(const string &path, std::vector<u8> &out)
{
	File f(path, "rb");
	if (!f.f || std::fseek(f.f, 0, SEEK_END)) return false;
	const long n = std::ftell(f.f);
	if (n < 0 || std::fseek(f.f, 0, SEEK_SET)) return false;
	out.resize(static_cast<std::size_t>(n));
	return out.empty() || f.read(out.data(), out.size());
}
inline bool write_file(const string &path, const std::vector<u8> &data)
{
	File f(path, "wb");
	return f.f && (data.empty() || f.write(data.data(), data.size())) && f.close();
}

/* Decrypt stock_self with erk/riv, inject payload, re-sign to out_path. rnd(p,n) fills the fresh metadata keys.
 * Returns what went wrong (wrong key, not the right build, no room, disk), or nullptr. out_path is not touched on failure. */
template <class Rand>
inline Error make_patched_self(const string &stock_self, const u8 *erk, const u8 *riv, const std::vector<u8> &payload, Rand rnd, const string &out_path)
{
	std::vector<u8> self;
	if (!read_file(stock_self, self)) return "Can't read the emulator";
	std::vector<u8> elf;
	selfcrypt::Template tpl;
	if (const char *e = selfcrypt::to_elf(self, erk, riv, elf, &tpl)) return e;       // wrong key, or not a SELF
	if (const char *e = discmap::patch(elf, payload)) return e;                        // not the build we patch, or no room
	std::vector<u8> out;
	if (const char *e = selfcrypt::from_elf(elf, tpl, erk, riv, rnd, out)) return e;
	return write_file(out_path, out) ? nullptr : "Can't write the patched emulator";
}
}
