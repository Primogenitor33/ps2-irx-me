// The screens of the PS3 launcher, without anything that needs a PS3.
#pragma once
#include "core.hpp"
#include "look.hpp"

namespace launcher {
/* What was found. Looking takes a moment, so only once at the start and after each change. */
struct Found {
	Emulator emulator;
	State state = State::MISSING;
	string image, patched;                                   // patched: a finished emulator next to the launcher
	Mods mods;
	bool can_install() const { return !patched.empty() && (state == State::KNOWN || state == State::OURS); }
	bool can_restore() const { return state == State::OURS; }
	Error problem() const                                    // why the game can't start with mods
	{
		return image.empty() ? "No Persona 3 FES ISO in PS2ISO" : mods.error ? mods.error : state != State::OURS ? "The emulator isn't patched" : nullptr;
	}
};
inline Found find(const string &images, const string &data, const string &system)
{
	Found f{ { system + "/ps2_netemu.self", data } };
	f.state = state(f.emulator);
	f.image = image_of(games[0], images);
	f.mods = mods_of(games[0], data);
	if (right_version(data + "/ps2_netemu.irxme.self")) f.patched = data + "/ps2_netemu.irxme.self";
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
	const std::size_t slash = f.image.rfind('/');
	row(280, "Game", f.image.empty() ? "No ISO found" : f.image.substr(slash + 1, f.image.size() - slash - 5), !f.image.empty());
	row(330, "Mods", f.mods.error ? f.mods.error : std::to_string(f.mods.plugins) + (f.mods.plugins == 1 ? " plugin" : " plugins"), !f.mods.error);
	row(380, "Saves", f.mods.error ? "-" : exists(f.mods.folder + "/overlay.vfs") ? "Ready" : "Made at the start", f.mods.error ? -1 : 1);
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
		const string s(p, end ? end - p : std::strlen(p));
		text(TEXT, LEFT, y, s.c_str(), GREY, 560);
		p += s.size() + (end != nullptr);
	}
	int x = LEFT;
	if (cross) x = button(x, CROSS, cross);
	if (circle) button(x, CIRCLE, circle);
}
}
