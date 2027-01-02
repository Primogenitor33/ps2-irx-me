// Makes disc.map for the chosen disc image and the mods folder, whenever something in them changed. See ps3/emulator/layout.hpp.
#pragma once
#include "../emulator/layout.hpp"
#include "saves.hpp"

namespace launcher {
/* Every file below folder, with / between folders. */
inline bool list_files(const string &folder, const string &below, std::vector<disclayout::Mod> &out, int depth = 0)
{
	bool good = depth < 16;
	if (good) each_name(folder + "/" + below, [&](const string &name) {
		const string path = below + name;
		struct stat s;
		if (stat((folder + "/" + path).c_str(), &s)) good = false;
		else if (S_ISDIR(s.st_mode)) good = list_files(folder, path + "/", out, depth + 1);
		else if (static_cast<u64>(s.st_size) > 0xFFFFFFFF) good = false;
		else if (path.compare(0, std::strlen(discsave::NAME), discsave::NAME)) out.push_back({ path, static_cast<u32>(s.st_size) });      // overlay.vfs and what is left of copying it
		return !good;
	});
	return good;
}

struct Prepared { string error; bool made = false, saves = false; };      // made: it was out of date. saves: there is room for what mods save
/* kit: what "irxme disc kit" packed. version: of the launcher, a new one makes a new map. Every file is only named in the map with its size,
 * so a file that changed but is as large as before needs no new one. usb: mods save on a USB drive, see saves.hpp. */
inline Prepared prepare_map(const disclayout::Bytes &kit_file, const string &version, const string &image, const Mods &mods, const string &data, bool usb = false)
{
	using disclayout::Bytes;
	const string path = data + "/disc.map", fresh = path + ".new";
	disclayout::Kit kit;
	if (!kit.unpack(kit_file)) return { "The launcher is damaged" };
	std::vector<disclayout::Mod> files;
	if (!list_files(mods.folder, "", files)) return { "Can't read the mods folder" };
	std::sort(files.begin(), files.end(), [](auto &a, auto &b) { return a.path < b.path; });      // the drive's order may change

	File disc(image, "rb");
	struct stat s;
	if (!disc.f || stat(image.c_str(), &s)) return { "Can't read the ISO" };
	auto read = [&](u32 sector, u32 count, Bytes &b) { b.resize(std::size_t{count} * 2048); return disc.at(u64{sector} * 2048) && disc.read(b.data(), b.size()); };
	Bytes volume;
	if (!read(16, 1, volume)) return { "Can't read the ISO" };

	Sha256 sum;
	auto note = [&](const string &t) { sum.add(reinterpret_cast<const u8 *>(t.c_str()), t.size() + 1); };
	note(version); note(usb ? "usb" : "internal"); note(std::to_string(static_cast<u64>(s.st_size))); note(std::to_string(static_cast<u64>(s.st_mtime)));
	sum.add(volume.data(), volume.size()); sum.add(kit_file.data(), kit_file.size());
	for (auto &f : files) { note(f.path); note(std::to_string(f.size)); }
	const string sign = sum.text();
	static_assert(disclayout::SIGN_SIZE == 64);
	{
		File f(path, "rb");
		Bytes head(2048);
		if (f.f && f.read(head.data(), head.size()) && !std::memcmp(&head[disclayout::SIGN], sign.data(), sign.size())) return { "", false, disclayout::get_big(head, 36) != 0 };
	}

	disclayout::Layout l;
	Bytes map;
	if (string e = disclayout::arrange(kit, read, static_cast<u64>(s.st_size), files, true, l); !e.empty()) return { e };
	if (string e = disclayout::make_map(l, static_cast<u64>(s.st_size), kit.id, sign, map, usb ? "irxme/usb.vfs" : "", usb ? "irxme/saves/" + kit.id + "/" + discsave::NAME : ""); !e.empty()) return { e };
	{
		File f(fresh, "wb");
		if (!f.f || !f.write(map.data(), map.size()) || !f.close()) return { "Can't write disc.map. Is the drive full?" };
	}
	Sha256 wanted;
	wanted.add(map.data(), map.size());
	if (hash(fresh) != wanted.text()) return { "Can't write disc.map" };
	if (exists(path) && !remove(path)) return { "Can't replace disc.map" };      // without one the game starts without mods, and the next start makes it
	if (!rename(fresh, path)) return { "Can't replace disc.map" };
	return { "", true, l.save != 0 };
}
/* To start without mods: the patch does nothing without a map. */
inline bool forget_map(const string &data) { return !exists(data + "/disc.map") || remove(data + "/disc.map"); }
}
