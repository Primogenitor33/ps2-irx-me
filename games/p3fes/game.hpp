// Persona 3 FES, US release. Compare it with your own disc:
//   ./irxme check p3fes SLUS_216.21
#pragma once
#include <irxme/game.hpp>

namespace games::p3fes {
inline constexpr irxme::Game game{
	.id     = "p3fes",
	.name   = "Shin Megami Tensei: Persona 3 FES (U)",
	.serial = "SLUS-21621",
	.crc    = 0x94A82AAA,

	.entry            = 0x00193980,             // main()
	.entry_code       = { 0x27BDFFF0, 0xFFBF0000 },
	.load_module      = 0x0050C4E8,             // sceSifLoadModule
	.load_module_hook = 0x0050C2C0,             // _sceSifLoadModule, internal
	.trigger          = 0x0050C2C0,
	.late_trigger     = 0x00547668,             // CRI file system start-up

	.memory_start = 0x009ACD00,
	.memory_end   = 0x00AACC80,
	.patches = { { 0x0077F494, 0x009ACC80, 0x00AACC80, "move the heap start up by 1 MiB" } },

	.iop_needed = 896 * 1024,               // 850 KB measured in the opening and after loading a saved game

	.neutrino = {
		.elf          = "SLUS_216.21",
		.hook         = 0x00100208,             // "jal main", after the caches were flushed
		.hook_code    = 0x0C064E60,
		.trigger_code = { 0x27BDFF80, 0xFFB40050 },
		.accent       = 0x35B6FF,
	},
};
static_assert(!irxme::problem(game));
}
