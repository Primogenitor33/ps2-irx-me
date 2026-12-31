// Ratchet & Clank, US release. Compare it with your own disc:
//   ./irxme check rac1 SCUS_971.99
//
// The program has two parts. 00100080-0015EF00 ("core") stays in memory. What
// follows up to 0023D360 belongs to the current level: the game replaces it, code
// included, on every level change. Every address below is in the core.
#pragma once
#include <irxme/game.hpp>

namespace games::rac1 {
inline constexpr irxme::Game game{
	.id     = "rac1",
	.name   = "Ratchet & Clank (U)",
	.serial = "SCUS-97199",
	.crc    = 0xCE4933D0,

	.entry            = 0x0012D9D8,             // main()
	.entry_code       = { 0x27BDFFE0, 0x7FB00000 },
	.load_module      = 0,                      // modules come from memory, without names
	.load_file        = {
		.init     = 0x0011C9E0,                 // sceSifLoadFileInit
		.call_rpc = 0x0011B1C8,                 // sceSifCallRpc
		.client   = 0x00158400,
	},
	.load_module_hook = 0,
	.trigger          = 0x0011CB70,             // _sceSifLoadModuleBuffer
	.late_trigger     = 0,
	.code_loader      = 0x0012D8F8,             // copies a level's code in, returns the level's main()
	.code_start       = 0x0015EF00,
	.code_end         = 0x00300000,             // the longest one seen so far ends below 00250000

	.memory_start = 0x00095000,                 // below the program, nobody uses it
	.memory_end   = 0x00100000,
	// The game turns the vertical blank interrupt off after a movie. It can stay off in the levels, and mods need it.
	// This is its function for turning any interrupt off, but it only uses it for this one.
	.patches = { { 0x00119058, 0x0C0461FC, 0x24020001, "leave the vertical blank interrupt on" } },
	// The sound driver's 240 KB in one piece are what decides: with 1413 KB they just fit, with less the game stops. It
	// also takes the largest free piece for a moment when it loads sounds, but does with less. Tested on every planet.
	.iop_needed = 1432 * 1024,
	// Once it has them, 256 KB are free. With 104 KB left the largest planet still loads (11, its sounds need a piece of
	// 34 KB for good and one to load them through), so 112 have to stay.
	.late_load       = 0x0012D240,              // language and picture settings, called once while the game starts
	.iop_needed_late = 1380 * 1024,

	.neutrino = {
		.elf          = "SCUS_971.99",
		.hook         = 0x0012D8D8,             // "jal main"
		.hook_code    = 0x0C04B676,
		.trigger_code = { 0x27BDFF70, 0xFFB60070 },
		.savings      = irxme::SMALL_USB,
		.accent       = 0xFFA32B,
	},
};
static_assert(!irxme::problem(game));
}
