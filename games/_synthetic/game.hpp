// Not a real game. It exists to prove that nothing in the shared code depends on
// one game's addresses, so everything here differs from the real ones.
#pragma once
#include <irxme/game.hpp>

namespace games::_synthetic {
inline constexpr irxme::Game game{
	.id     = "_synthetic",
	.name   = "Synthetic test game",
	.serial = "TEST-00001",
	.crc    = 0x0BADF00D,

	.entry            = 0x00412340,
	.entry_code       = { 0x3C101234, 0x36105678 },   // lui s0, 0x1234; ori s0, s0, 0x5678
	.load_module      = 0x00455670,
	.load_module_hook = 0x00455670,                   // no separate internal function
	.trigger          = 0x00455670,
	.late_trigger     = 0,
	.code_loader      = 0x00466660,
	.code_start       = 0x00314000,
	.code_end         = 0x00314040,

	.memory_start = 0x01230040,
	.memory_end   = 0x01290000,
	.patches = {
		{ 0x00470000, 0x01230000, 0x01290000, "heap start" },
		{ 0x00470010, 0x00DD0000, 0x00D70000, "heap size" },
	},
	.iop_needed = 512 * 1024,
	.late_load = 0x00312000,
	.iop_needed_late = 384 * 1024,
	.neutrino = {},
};
static_assert(!irxme::problem(game));
}
