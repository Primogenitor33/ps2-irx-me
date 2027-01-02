// The screens of the PS3 launcher, without anything that needs a PS3.
#pragma once
#include "core.hpp"
#include "look.hpp"
#include "saves.hpp"

namespace launcher {
/* What was found. Looking takes a moment, so only once at the start and after each change. */
struct Found {
	Emulator emulator;
	State state = State::MISSING;
	std::vector<string> images;
	std::size_t at = 0;                                      // the one to start
	string patched;                                          // a finished emulator next to the launcher
	Mods mods;
	bool on_usb = false, drive = false;                      // where mods save: on a USB drive, and is there one
	string image() const { return images.empty() ? "" : images[at]; }
	bool next(int by)                                        // false if there is no other
	{
		if (images.size() < 2) return false;
		at = (at + images.size() + by) % images.size();
		return true;
	}
	bool can_install() const { return state == State::KNOWN || state == State::OURS; }      // the launcher builds `patched` itself
	bool can_restore() const { return state == State::OURS; }
	Error problem() const                                    // why the game can't start with mods
	{
		return images.empty() ? "No Persona 3 FES ISO in PS2ISO" : mods.error ? mods.error : state != State::OURS ? "The emulator isn't patched" : nullptr;
	}
};
inline Found find(const string &images, const string &data, const string &system, bool drive)
{
	Found f{ { system + "/ps2_netemu.self", data } };
	f.state = state(f.emulator);
	f.images = images_of(games[0], images);
	f.at = chosen(f.images, data);
	f.mods = mods_of(games[0], data);
	f.patched = data + "/ps2_netemu.irxme.self";            // the launcher builds it here at install time
	f.on_usb = saves_on_usb(data);
	f.drive = drive;
	return f;
}

inline void row(int y, const char *name, const string &value, int good)      // good: 1 yes, 0 no, -1 not needed
{
	look::text(look::TEXT, look::LEFT, y, name, look::GREY);
	look::disc(292, y - 10, 9, good > 0 ? look::GOOD : good ? look::DARK : look::BAD);
	look::text(look::TEXT, 320, y, value.c_str(), look::WHITE, 320);
}
inline void menu(const Found &f, const char *says, bool bad = false)
{
	using namespace look;
	frame();
	ps2(656, 276, bad ? IRKED : BORED);
	bubble(780, 196, says);
	text(BIG, LEFT, 210, games[0].title, WHITE);
	const string name = f.images.empty() ? "No ISO found" : file_name(f.image()), count = std::to_string(f.at + 1) + " of " + std::to_string(f.images.size());
	row(280, "Game", f.images.empty() ? name : name.substr(0, name.size() - 4), !f.images.empty());
	if (f.images.size() > 1) {                               // the whole name, they may differ only at the end
		for (int s = -1; s <= 1; s += 2) for (int k = -1; k <= 1; k += 2) line(LEFT + 8 + s * 5.f, 562 + k * 9.f, LEFT + 8 + s * 5.f + s * 7.f, 562, 3, accent);
		text(SMALL, LEFT + 36, 570, (count + ":  " + name).c_str(), WHITE, 530);
	}
	row(330, "Mods", f.mods.error ? f.mods.error : std::to_string(f.mods.plugins) + (f.mods.plugins == 1 ? " plugin" : " plugins"), !f.mods.error);
	row(380, "Mod saves", !f.on_usb ? "Internal storage" : f.drive ? "USB drive" : "USB drive not found", !f.on_usb || f.drive);
	for (int s = -1; s <= 1; s += 2) for (int k = -1; k <= 1; k += 2) line(268 + k * 6.f, 370 + s * 5.f, 268, 370 + s * 11.f, 3, accent);      // up and down change it
	static const char *const states[] = { "Not found", "Version not supported", "Original", "Patched" };
	row(430, "Emulator", states[static_cast<int>(f.state)], f.state == State::OURS);
	text(SMALL, LEFT, 520, f.problem() ? f.problem() : "Ready to play with mods", f.problem() ? accent : GREY, 560);
	int x = button(LEFT, CROSS, "Start");
	if (f.can_install()) x = button(x, SQUARE, f.can_restore() ? "Update Patch" : "Install Patch");
	if (f.can_restore()) x = button(x, TRIANGLE, "Restore Original");
	button(x, CIRCLE, "Quit");
}
inline void message(const char *title, const char *more, const char *cross, const char *circle, bool bad = false)
{
	using namespace look;
	frame();
	ps2(656, 276, bad ? IRKED : WAITING);
	text(BIG, LEFT, 210, title, WHITE, 1100);
	int y = 270;
	for (const char *p = more; *p; y += 42) {
		const char *end = std::strchr(p, '\n');
		string s(p, end ? end - p : std::strlen(p));
		const std::size_t whole = s.size();
		while (width(TEXT, s.c_str()) > 560 && s.rfind(' ') != string::npos) s.resize(s.rfind(' '));      // the rest goes into the next line
		text(TEXT, LEFT, y, s.c_str(), GREY, 560);
		p += s.size();
		if (s.size() < whole || end) p++;
	}
	int x = LEFT;
	if (cross) x = button(x, CROSS, cross);
	if (circle) button(x, CIRCLE, circle);
}
}
