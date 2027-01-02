// What the PS3 launcher does, without its screen and buttons: finds the game and the mods, makes
// overlay.vfs and replaces the emulator. Only uses the C library's files, so that ps3/launcher/test.cpp
// can run all of it on a PC.
//
// A PS3 stores numbers the other way round than a PS2. Nothing here copies them as they lie in memory.
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <string>
#include <strings.h>
#include <sys/stat.h>
#include <vector>

namespace launcher {
using u8 = std::uint8_t; using u32 = std::uint32_t; using u64 = std::uint64_t;
using std::string;
using Error = const char *;                               // what went wrong, for the player. nullptr: nothing

/* ---- files ------------------------------------------------------------------- */
inline bool (*may_write)() = nullptr;                     // the tests cut the power here
inline bool powered() { return !may_write || may_write(); }

struct File {
	FILE *f;
	File(const string &path, const char *mode) : f(*mode == 'r' || powered() ? std::fopen(path.c_str(), mode) : nullptr) {}
	~File() { if (f) std::fclose(f); }
	File(const File &) = delete;
	bool at(u64 place) { return !std::fseek(f, static_cast<long>(place), SEEK_SET); }
	bool read(void *p, std::size_t n) { return std::fread(p, 1, n, f) == n; }
	bool write(const void *p, std::size_t n) { return powered() && std::fwrite(p, 1, n, f) == n; }
	bool close() { FILE *old = f; f = nullptr; return !std::fclose(old); }      // errors may only show up here
};
inline bool exists(const string &path) { struct stat s; return !stat(path.c_str(), &s); }
inline bool is_folder(const string &path) { struct stat s; return !stat(path.c_str(), &s) && S_ISDIR(s.st_mode); }
inline bool rename(const string &a, const string &b) { return powered() && !std::rename(a.c_str(), b.c_str()); }
inline bool remove(const string &path) { return powered() && !std::remove(path.c_str()); }
inline bool make_folder(const string &path)
{
	if (is_folder(path)) return true;
#ifdef _WIN32
	return powered() && !mkdir(path.c_str());
#else
	return powered() && !mkdir(path.c_str(), 0777);
#endif
}
template <class F> void each_name(const string &folder, F f)      // until f returns true
{
	DIR *d = opendir(folder.c_str());
	if (!d) return;
	while (dirent *e = readdir(d)) if (std::strcmp(e->d_name, ".") && std::strcmp(e->d_name, "..") && f(string(e->d_name))) break;
	closedir(d);
}

/* ---- SHA-256, to be sure that a copy is a copy --------------------------------- */
struct Sha256 {
	u32 h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	u8 block[64];
	u64 size = 0;
	static constexpr u32 turn(u32 v, int n) { return v >> n | v << (32 - n); }
	void work()
	{
		static constexpr u32 k[64] = {
			0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
			0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
			0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
			0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
			0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
			0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
		u32 w[64], s[8];
		for (int i = 0; i < 16; i++) w[i] = u32{block[i * 4]} << 24 | u32{block[i * 4 + 1]} << 16 | u32{block[i * 4 + 2]} << 8 | block[i * 4 + 3];
		for (int i = 16; i < 64; i++) w[i] = w[i - 16] + w[i - 7] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
		std::memcpy(s, h, sizeof(s));
		for (int i = 0; i < 64; i++) {
			const u32 a = s[7] + (turn(s[4], 6) ^ turn(s[4], 11) ^ turn(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i];
			const u32 b = (turn(s[0], 2) ^ turn(s[0], 13) ^ turn(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
			s[7] = s[6]; s[6] = s[5]; s[5] = s[4]; s[4] = s[3] + a; s[3] = s[2]; s[2] = s[1]; s[1] = s[0]; s[0] = a + b;
		}
		for (int i = 0; i < 8; i++) h[i] += s[i];
	}
	void add(const u8 *p, std::size_t n) { while (n--) { block[size++ % 64] = *p++; if (size % 64 == 0) work(); } }
	string text()                                            // and no add() after it
	{
		const u64 bits = size * 8;
		const u8 one = 0x80, zero = 0;
		add(&one, 1);
		while (size % 64 != 56) add(&zero, 1);
		for (int i = 56; i >= 0; i -= 8) { const u8 b = static_cast<u8>(bits >> i); add(&b, 1); }
		string t;
		for (u32 v : h) for (int i = 28; i >= 0; i -= 4) t += "0123456789abcdef"[v >> i & 15];
		return t;
	}
};
constexpr std::size_t PART = 64 * 1024;
inline string hash(const string &path)                    // "" if it can't be read
{
	File f(path, "rb");
	if (!f.f) return "";
	std::vector<u8> part(PART);
	Sha256 s;
	while (const std::size_t n = std::fread(part.data(), 1, PART, f.f)) s.add(part.data(), n);
	return std::ferror(f.f) ? "" : s.text();
}
inline bool copy(const string &from, const string &to)    // and reads it again
{
	const string wanted = hash(from);
	if (wanted.empty()) return false;
	{
		File a(from, "rb"), b(to, "wb");
		if (!a.f || !b.f) return false;
		std::vector<u8> part(PART);
		while (const std::size_t n = std::fread(part.data(), 1, PART, a.f)) if (!b.write(part.data(), n)) return false;
		if (!b.close()) return false;
	}
	return hash(to) == wanted;
}

/* Puts a copy of one file in the place of another. If the power fails, finish_replacing() brings the old one back. */
inline bool finish_replacing(const string &path)
{
	const string before = path + ".before", fresh = path + ".new";
	if (exists(before) && !(exists(path) ? remove(before) : rename(before, path))) return false;
	return !exists(fresh) || remove(fresh);
}
inline bool replace_by_copy(const string &from, const string &to)
{
	const string before = to + ".before", fresh = to + ".new";
	if (!finish_replacing(to)) return false;
	if (!copy(from, fresh)) { remove(fresh); return false; }
	if (exists(to) && !rename(to, before)) return false;
	if (!rename(fresh, to)) { finish_replacing(to); return false; }
	if (exists(before)) remove(before);                      // if not, finish_replacing() does
	return true;
}

/* ---- games and mods ------------------------------------------------------------- */
struct Game { const char *id, *title, *program; };
inline constexpr Game games[] = { { "p3fes", "Persona 3 FES", "SLUS_216.21" } };

inline bool has_program(const string &image, const char *program)      // in the main folder of the disc
{
	File f(image, "rb");
	if (!f.f) return false;
	u8 part[2048];
	auto sector = [&](u32 n) { return n < 0x100000 && f.at(n * 2048) && f.read(part, sizeof(part)); };
	auto number = [&](int i) { return u32{part[i]} | u32{part[i + 1]} << 8 | u32{part[i + 2]} << 16 | u32{part[i + 3]} << 24; };
	if (!sector(16) || std::memcmp(part + 1, "CD001", 5)) return false;
	const u32 at = number(158), size = number(166);
	const std::size_t length = std::strlen(program);
	for (u32 n = 0; n < 16 && n * 2048 < size && sector(at + n); n++)
		for (std::size_t i = 0; i + length < sizeof(part); i++) if (!std::memcmp(part + i, program, length) && part[i + length] == ';') return true;
	return false;
}
inline std::vector<string> images_of(const Game &g, const string &folder)      // whatever their names, in order of them
{
	std::vector<string> found;
	each_name(folder, [&](const string &name) {
		if (name.size() > 4 && !strcasecmp(name.c_str() + name.size() - 4, ".iso") && has_program(folder + "/" + name, g.program)) found.push_back(folder + "/" + name);
		return false;
	});
	std::sort(found.begin(), found.end(), [](const string &x, const string &y) { return strcasecmp(x.c_str(), y.c_str()) < 0; });
	return found;
}
inline string file_name(const string &path) { return path.substr(path.rfind('/') + 1); }

/* Which of several disc images the player wants: its name is kept in our folder. */
inline std::size_t chosen(const std::vector<string> &images, const string &data)
{
	File f(data + "/game.txt", "rb");
	char name[512] = "";
	if (f.f && std::fgets(name, sizeof(name), f.f)) for (std::size_t i = 0; i < images.size(); i++) if (file_name(images[i]) == name) return i;
	return 0;
}
inline bool choose(const string &image, const string &data)
{
	const string name = file_name(image);
	File f(data + "/game.txt", "wb");
	return f.f && f.write(name.data(), name.size());
}

/* What webMAN is asked for. Not /mount.ps3: while a program like ours runs, that only answers with a link to this one, and mounts nothing. */
inline string mount_request(const string &image)
{
	string request = "GET /mount_ps3";
	for (const unsigned char c : image) {
		if (std::isalnum(c) || std::strchr("/._-", c)) { request += static_cast<char>(c); continue; }
		request += '%'; request += "0123456789ABCDEF"[c >> 4]; request += "0123456789ABCDEF"[c & 15];
	}
	return request + " HTTP/1.0\r\n\r\n";
}
/* What Cobra says about the mounted disc, as its system call fills it in. webMAN's own answer doesn't tell whether it mounted anything. */
struct Mounted {
	u32 size = sizeof(Mounted);
	u32 kind = 0;                                            // 2: PS2 DVD, 3: PS2 CD
	char path[0x420] = "";
	bool is(const string &image) const { return (kind == 2 || kind == 3) && memchr(path, 0, sizeof(path)) && file_name(path) == file_name(image); }
};
static_assert(sizeof(Mounted) == 0x428);

/* The folder as on a USB drive for a PS2: mods/<game>, in it irxme/<game>/plugins.txt. */
struct Mods { string folder; int plugins = 0; Error error = nullptr; };
inline Mods mods_of(const Game &g, const string &root)
{
	Mods m{ root + "/mods/" + g.id };
	if (!is_folder(m.folder)) { m.error = "No mods folder"; return m; }
	File f(m.folder + "/irxme/" + g.id + "/plugins.txt", "rb");
	if (!f.f) { m.error = "No plugins.txt"; return m; }
	char line[256];
	while (std::fgets(line, sizeof(line), f.f)) {
		const char *p = line + std::strspn(line, " \t\r\n");
		m.plugins += *p && *p != '#';
	}
	return m;
}

/* ---- overlay.vfs, where mods save something ---------------------------------------- */
/* An empty one of 1 MB as irxme/vfs.hpp makes it: two headers, zeros otherwise. The PS3 couldn't make the headers with that code, see above.
 * All of it is written, because the emulator can't make a file longer or fill a gap in it. */
constexpr u32 OVERLAY_SIZE = 1024 * 1024, SECOND_HEADER = 16 * 512;
inline constexpr u8 overlay_headers[2][32] = {
#include "overlay.inc"
};
inline Error make_overlay(const string &path)               // unless there is one
{
	const string fresh = path + ".new";
	if (!finish_replacing(path)) return "Can't read overlay.vfs";
	if (exists(path)) return nullptr;                        // the player's. Damaged or not, we leave it alone
	{
		File f(fresh, "wb");
		if (!f.f) return "Can't make overlay.vfs";
		std::vector<u8> part(PART);
		for (u32 n = 0; n < OVERLAY_SIZE; n += PART) {
			std::memset(part.data(), 0, PART);
			if (!n) for (u32 i = 0; i < 2; i++) std::memcpy(part.data() + i * SECOND_HEADER, overlay_headers[i], 32);
			if (!f.write(part.data(), PART)) return "Can't write overlay.vfs. Is the drive full?";
		}
		if (!f.close()) return "Can't write overlay.vfs. Is the drive full?";
	}
	return rename(fresh, path) ? nullptr : "Can't make overlay.vfs";
}
inline Error prepare_overlay(const string &mods) { return is_folder(mods) ? make_overlay(mods + "/overlay.vfs") : "No mods folder"; }

/* ---- the emulator ------------------------------------------------------------------- */
/* Replacing it: the new one is written next to it and read again, then the two change names. Nothing ever writes into the one in use.
 * If the power fails in between, recover() puts things right at the next start. */
struct Emulator {
	string path;                                             // .../ps2emu/ps2_netemu.self
	string data;                                             // our folder, for the backup and notes
	string fresh() const { return path + ".irxme"; }
	string before() const { return path + ".before"; }
	string backup() const { return data + "/ps2_netemu.backup.self"; }
	string notes() const { return data + "/emulator.txt"; }
};
enum class State { MISSING, UNKNOWN, KNOWN, OURS };

/* Is this build 17495 with Cobra's addition? The contents are encrypted, but not how large the parts are. The patch itself looks closer. */
/* With our code in it, the last part needs more memory (STATE_END in ps3/emulator/patch.hpp): one of ours is never taken for an original. */
inline bool right_version(const string &path, bool with_our_code = false)
{
	File f(path, "rb");
	u8 h[0xD0 + 3 * 56];
	if (!f.f || !f.read(h, sizeof(h))) return false;
	auto number = [&](int i) { u64 v = 0; for (int k = 0; k < 8; k++) v = v << 8 | h[i + k]; return v; };
	if (std::memcmp(h, "SCE\0", 4) || std::memcmp(h + 0x90, "\x7f""ELF", 4) || number(0x38) != 0xD0) return false;
	const u64 sizes[3][2] = { { 0x28F940, 0x28F940 }, { 0x44E930, 0x44E930 }, { 0x2FFA00, with_our_code ? 0x2958480u : 0x2954478u } };
	for (int i = 0; i < 3; i++) if (number(0xD0 + i * 56 + 32) != sizes[i][0] || number(0xD0 + i * 56 + 40) != sizes[i][1]) return false;
	return true;
}
/* The hashes of the original, of our emulator and of the one we had before it. Written before anything is replaced: if the power fails then,
 * an emulator of ours must never be taken for an original, or it would become the backup. */
struct Notes { string original, ours, older; };
inline Notes read_notes(const Emulator &e)
{
	Notes n;
	File f(exists(e.notes()) ? e.notes() : e.notes() + ".new", "rb");      // the power failed between the two names
	char a[65] = "", b[65] = "", c[65] = "";
	if (f.f && std::fscanf(f.f, "original %64[0-9a-f] ours %64[0-9a-f] older %64[0-9a-f] end", a, b, c) == 3 && std::strlen(c) == 64) n = { a, b, c };
	return n;
}
inline bool write_notes(const Emulator &e, const Notes &n)
{
	const string fresh = e.notes() + ".new", text = "original " + n.original + "\nours " + n.ours + "\nolder " + n.older + "\nend\n";
	{
		File f(fresh, "wb");
		if (!f.f || !f.write(text.data(), text.size()) || !f.close()) return false;
	}
	if (exists(e.notes()) && !remove(e.notes())) return false;      // the PS3 doesn't replace a file when renaming
	return rename(fresh, e.notes());
}
inline State state(const Emulator &e)
{
	const string now = hash(e.path);
	if (now.empty()) return State::MISSING;
	const Notes n = read_notes(e);
	if (now == n.ours || now == n.older || right_version(e.path, true)) return State::OURS;
	return right_version(e.path) ? State::KNOWN : State::UNKNOWN;
}
inline Error recover(const Emulator &e)                   // call it first at every start
{
	if (exists(e.before())) {
		const bool whole = exists(e.path);                     // it was read again before it got this name
		if (!whole && !rename(e.before(), e.path)) return "Can't put the emulator back";
		if (whole) remove(e.before());
	}
	if (exists(e.fresh())) remove(e.fresh());
	return nullptr;
}
inline Error replace(const Emulator &e, const string &by)
{
	if (exists(e.before())) return "The last change wasn't finished";
	if (exists(e.fresh()) && !remove(e.fresh())) return "Can't write to the system folder";
	if (!copy(by, e.fresh())) { remove(e.fresh()); return "Can't write to the system folder. Is it full?"; }
	if (!rename(e.path, e.before())) { remove(e.fresh()); return "Can't replace the emulator"; }
	if (!rename(e.fresh(), e.path)) { rename(e.before(), e.path); return "Can't replace the emulator"; }
	remove(e.before());                                      // if not, recover() does
	return nullptr;
}
inline Error install(const Emulator &e, const string &patched)
{
	if (Error r = recover(e)) return r;
	const State s = state(e);
	if (s == State::MISSING) return "No PS2 emulator found";
	if (s == State::UNKNOWN) return "This version isn't supported yet";
	if (!right_version(patched, true)) return "The patched emulator is damaged";
	Notes n = read_notes(e);
	if (s == State::KNOWN) {                                 // what is there now is what "restore" brings back
		n.original = hash(e.path);
		const string fresh = e.backup() + ".new";
		if (!copy(e.path, fresh)) return "Can't make a backup";
		if (exists(e.backup()) && !remove(e.backup())) return "Can't make a backup";
		if (!rename(fresh, e.backup())) return "Can't make a backup";
	}
	if (hash(e.backup()) != n.original) return "The backup is damaged";
	const string next = hash(patched);
	if (next == n.original) return "This is the original";
	const string now = hash(e.path);
	n.older = s == State::OURS ? now : next;
	n.ours = next;
	if (!write_notes(e, n)) return "Can't write to our folder";
	return now == next ? nullptr : replace(e, patched);
}
inline Error restore(const Emulator &e)
{
	if (Error r = recover(e)) return r;
	const Notes n = read_notes(e);
	if (n.original.empty() || hash(e.backup()) != n.original) return "No backup";
	if (hash(e.path) == n.original) return nullptr;
	if (state(e) != State::OURS) return "The emulator was changed by something else";
	return replace(e, e.backup());
}
}
