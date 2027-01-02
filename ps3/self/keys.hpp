// Reads the SELF erk/riv the launcher needs out of a scetool-style keyfile found on the console (ManaGunZ, multiMAN and
// other homebrew bundle one under their USRDIR). The text format and the keyset-selection rule are scetool's, so the
// launcher picks the same key scetool would. We take the keys from the player's console at runtime, never ship any.
//
// Format: '#' comments and blank lines ignored, "[name]" starts a keyset, "prop=value" fills it. We keep type=SELF
// keysets and, given a self's self_type / key_revision / version, return erk and riv exactly as scetool's
// _keyset_find_for_self would: keysets sorted by version descending, first one that matches the per-type rule wins.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>
#include "self.hpp"

namespace selfcrypt {

// app_info self_type numbers, which the keyfile's self_type= names map to.
enum : u32 { ST_LV0 = 1, ST_LV1 = 2, ST_LV2 = 3, ST_APP = 4, ST_ISO = 5, ST_LDR = 6, ST_UNK7 = 7, ST_NPDRM = 8 };

struct Keyset {
	u32 self_type = 0; u16 key_revision = 0; u64 version = 0;
	u8 erk[64]{}; u32 erklen = 0; u8 riv[64]{}; u32 rivlen = 0;
	bool is_self = false;
};

inline bool parse_keyfile(const std::string &text, std::vector<Keyset> &out)
{
	auto hexval = [](char c) -> int { if (c >= '0' && c <= '9') return c - '0'; c |= 0x20; return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1; };
	auto unhex = [&](const std::string &s, u8 *dst, u32 max) -> u32 { u32 n = 0; for (std::size_t i = 0; i + 1 < s.size() && n < max; i += 2) { const int hi = hexval(s[i]), lo = hexval(s[i + 1]); if (hi < 0 || lo < 0) break; dst[n++] = u8(hi << 4 | lo); } return n; };
	auto st_num = [](const std::string &v) -> u32 {
		if (v == "LV0") return ST_LV0;
		if (v == "LV1") return ST_LV1;
		if (v == "LV2") return ST_LV2;
		if (v == "APP") return ST_APP;
		if (v == "ISO") return ST_ISO;
		if (v == "LDR") return ST_LDR;
		if (v == "UNK_7") return ST_UNK7;
		if (v == "NPDRM") return ST_NPDRM;
		return 0;
	};
	Keyset cur; bool have = false;
	std::size_t i = 0;
	while (i <= text.size()) {
		std::size_t nl = text.find('\n', i);
		if (nl == std::string::npos) nl = text.size();
		std::string line = text.substr(i, nl - i);
		while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
		i = nl + 1;
		if (line.empty() || line[0] == '#') continue;
		if (line[0] == '[') { if (have) out.push_back(cur); cur = Keyset{}; have = true; continue; }
		const std::size_t eq = line.find('=');
		if (!have || eq == std::string::npos) continue;
		const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
		if (k == "type") cur.is_self = v == "SELF";
		else if (k == "self_type") cur.self_type = st_num(v);
		else if (k == "revision") cur.key_revision = u16(std::strtoul(v.c_str(), nullptr, 16));
		else if (k == "version") { cur.version = 0; for (char c : v) { const int d = hexval(c); if (d < 0) break; cur.version = cur.version << 4 | u64(d); } }
		else if (k == "erk" || k == "key") cur.erklen = unhex(v, cur.erk, 64);
		else if (k == "riv") cur.rivlen = unhex(v, cur.riv, 64);
	}
	if (have) out.push_back(cur);
	return !out.empty();
}

/* Fills erk (32) and riv (16) for the given SELF, as scetool would choose them. Returns true on a usable match. */
inline bool find_self_keyset(const std::string &keyfile_text, u32 self_type, u16 key_revision, u64 version, u8 erk[32], u8 riv[16])
{
	std::vector<Keyset> ks;
	if (!parse_keyfile(keyfile_text, ks)) return false;
	// scetool sorts by version descending, then key_revision descending, and returns the first that matches.
	std::stable_sort(ks.begin(), ks.end(), [](const Keyset &a, const Keyset &b) { return a.version != b.version ? a.version > b.version : a.key_revision > b.key_revision; });
	for (const Keyset &k : ks) {
		if (!k.is_self || k.self_type != self_type) continue;
		bool ok = false;
		switch (self_type) {
		case ST_LV0: case ST_LDR: ok = true; break;
		case ST_LV1: case ST_LV2: ok = version <= k.version; break;
		case ST_APP: case ST_NPDRM: ok = key_revision == k.key_revision; break;
		case ST_ISO: ok = version <= k.version && key_revision == k.key_revision; break;
		default: ok = false;
		}
		if (ok && k.erklen == 32 && k.rivlen == 16) { std::memcpy(erk, k.erk, 32); std::memcpy(riv, k.riv, 16); return true; }
	}
	return false;
}
}
