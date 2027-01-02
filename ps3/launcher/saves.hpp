// Where mods save: on the PS3, or on a USB drive. Each has its own saves. While the game runs, the emulator's patch writes to the drive itself,
// see ps3/emulator/usb.hpp. It needs the file to be there in its full size, and a copy of it on the PS3, from which the game reads.
#pragma once
#include "core.hpp"

namespace launcher {
inline bool saves_on_usb(const string &data)
{
	File f(data + "/saves.txt", "rb");
	char word[8] = "";
	return f.f && std::fgets(word, sizeof(word), f.f) && !std::strncmp(word, "usb", 3);
}
inline bool set_saves_on_usb(const string &data, bool usb)
{
	File f(data + "/saves.txt", "wb");
	const string word = usb ? "usb\n" : "internal\n";
	return f.f && f.write(word.data(), word.size()) && f.close();
}

/* The size has to be exact, see make_overlay(). One of the two headers may be half written. */
inline bool is_overlay(const string &path)
{
	struct stat s;
	File f(path, "rb");
	u8 a[8], b[8];
	if (!f.f || stat(path.c_str(), &s) || s.st_size != OVERLAY_SIZE || !f.read(a, 8) || !f.at(SECOND_HEADER) || !f.read(b, 8)) return false;
	return !std::memcmp(a, overlay_headers[0], 8) || !std::memcmp(b, overlay_headers[1], 8);
}

inline string usb_saves(const Game &g) { return string("irxme/saves/") + g.id + "/overlay.vfs"; }      // on the drive
inline string usb_copy(const string &data) { return data + "/usb.vfs"; }
inline string usb_drive(const Game &g, const std::vector<string> &drives)      // the one with saves of this game, otherwise the first. "": none
{
	for (auto &d : drives) if (exists(d + "/" + usb_saves(g)) || exists(d + "/" + usb_saves(g) + ".before")) return d;
	return drives.empty() ? "" : drives[0];
}
/* Before the game starts. A drive without saves begins with those on the PS3. */
inline Error prepare_usb(const Game &g, const string &drive, const string &mods, const string &data)
{
	const string there = drive + "/" + usb_saves(g), here = mods + "/overlay.vfs";
	if (drive.empty()) return "No USB drive";
	if (!make_folder(drive + "/irxme") || !make_folder(drive + "/irxme/saves") || !make_folder(drive + "/irxme/saves/" + g.id) || !finish_replacing(there)) return "Can't write to the USB drive";
	if (!exists(there)) {
		if (is_overlay(here) ? !replace_by_copy(here, there) : make_overlay(there) != nullptr) return "Can't write to the USB drive. Is it full?";
	}
	if (!is_overlay(there)) return "The saves on the USB drive are damaged";
	return replace_by_copy(there, usb_copy(data)) ? nullptr : "Can't copy the saves. Is the PS3's drive full?";
}
}
