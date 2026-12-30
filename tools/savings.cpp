// Ways to leave more IOP memory for mods on a real console: see Saving in include/irxme/game.hpp.
//
// Each is a smaller version of one of Neutrino's drivers and a drive setting that uses it, such as
// "-bsd=usb-small". Neutrino's own files stay as they are, and other games keep using them.
#include "tool.hpp"

namespace {
struct Small {
	irxme::Saving what;
	const char *drive;                  // Neutrino's name for it, ours is this with "-small"
	const char *module, *ours;
	std::vector<u32> before, after;     // values in the driver's data
};
const Small all_small[] = {
	// usbd has arguments for these, but it never reads their values: ParseOptionInput() in ps2sdk's usbd_main.c gets
	// the whole "dev=4" and stops at the "d". So they are changed where the driver keeps them:
	//   devices, endpoints, transfers, isochronous transfers, requests, bytes for descriptors, hubs, ports of a hub,
	//   memory used, priorities of the two threads
	// Requests are the big ones, 104 bytes each. The driver of the drive waits for each of its transfers.
	{ irxme::SMALL_USB, "usb", "usbd_mini.irx", "usbd_small.irx",
	  { 16, 32, 64, 64, 256, 512, 4, 4, 0, 30, 36 },
	  {  6, 16, 64,  4,  32, 512, 4, 4, 0, 30, 36 } },
};
}

// The drives for which this game uses a small driver: " usb " or ""
std::string small_drives(const irxme::Game &g)
{
	std::string s;
	for (auto &x : all_small) if (g.neutrino.savings & x.what) s += (s.empty() ? " " : "") + std::string(x.drive) + " ";
	return s;
}

// Adds them to Neutrino's folder.
void make_small_drivers(const fs::path &neutrino)
{
	for (auto &x : all_small) {
		Bytes b = load(neutrino / "modules" / x.module);
		const auto *from = reinterpret_cast<const std::byte *>(x.before.data());
		const std::size_t size = x.before.size() * 4;
		auto is = [&](std::size_t i) { return !std::memcmp(b.data() + i, from, size); };
		std::size_t at = 0, found = 0;
		for (std::size_t i = 0; i + size <= b.size(); i += 4) if (is(i)) { at = i; found++; }
		if (found != 1) fail("{} of this Neutrino is another version, tools/savings.cpp has to be adapted to it", x.module);
		std::memcpy(b.data() + at, x.after.data(), size);
		save(neutrino / "modules" / x.ours, b);
		save(neutrino / "config" / std::format("bsd-{}-small.toml", x.drive), std::format(
			"# {} with less IOP memory, for games that have little of it. Generated.\n"
			"depends = [\"bsd-{}\"]\n\n"
			"[[module]]\nfile = \"{}\"  # only until the game starts\nenv = [\"LE\"]\n\n"
			"[[module]]\nfile = \"{}\"\nload_order = 19  # before the drivers that need it\nenv = [\"EE\"]\n",
			x.drive, x.drive, x.module, x.ours));
	}
}
