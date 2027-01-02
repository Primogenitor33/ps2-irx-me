// The LV2 key the launcher needs to decrypt and re-sign the console's own ps2_netemu. We never ship it: the player puts a
// scetool keyfile on a USB drive the first time, we read the one keyset for their emulator and keep just those 48 bytes in
// our own folder, so later updates need no stick. "Forget" deletes them again. The keys are the player's own, from their
// console's CFW; nothing here leaves the console.
#pragma once
#include <cstring>
#include <string>
#include "../self/keys.hpp"
#include "core.hpp"

namespace launcher {

inline string keys_path(const string &data) { return data + "/keys.bin"; }     // erk (32) then riv (16)
inline bool have_keys(const string &data) { return exists(keys_path(data)); }
inline void forget_keys(const string &data) { remove(keys_path(data)); }

inline bool load_keys(const string &data, u8 erk[32], u8 riv[16])
{
	File f(keys_path(data), "rb");
	u8 b[48];
	if (!f.f || !f.read(b, sizeof(b))) return false;
	std::memcpy(erk, b, 32);
	std::memcpy(riv, b + 32, 16);
	return true;
}
inline bool save_keys(const string &data, const u8 erk[32], const u8 riv[16])
{
	u8 b[48];
	std::memcpy(b, erk, 32);
	std::memcpy(b + 32, riv, 16);
	File f(keys_path(data), "wb");
	return f.f && f.write(b, sizeof(b)) && f.close();
}

/* Read a scetool keyfile (text) from keyfile, pick the keyset that matches the stock self, and cache those 48 bytes in data.
 * self_type / key-revision / firmware version come from the self's own cleartext header, so the right LV2 keyset is chosen. */
inline Error import_keys(const string &keyfile, const string &stock_self, const string &data, u8 erk[32], u8 riv[16])
{
	u8 h[0x90];
	{
		File f(stock_self, "rb");
		if (!f.f || !f.read(h, sizeof(h))) return "Can't read the emulator";
	}
	if (std::memcmp(h, "SCE\0", 4)) return "The emulator isn't a SELF";
	const selfcrypt::u16 key_revision = selfcrypt::g16(&h[0x0A]);
	const u32 self_type = selfcrypt::g32(&h[0x7C]);
	const u64 version = selfcrypt::g64(&h[0x80]);

	std::string text;
	{
		File f(keyfile, "rb");
		if (!f.f) return "No keys on the drive";
		char buf[4096];
		std::size_t n;
		while ((n = std::fread(buf, 1, sizeof(buf), f.f)) > 0) text.append(buf, n);
	}
	if (!selfcrypt::find_self_keyset(text, self_type, key_revision, version, erk, riv)) return "The keys don't fit this emulator";
	if (!save_keys(data, erk, riv)) return "Can't save the keys";
	return nullptr;
}
}
