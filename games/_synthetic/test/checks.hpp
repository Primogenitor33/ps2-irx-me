// Both loader and agent must sit where game.hpp says, and nowhere a real game does.
#pragma once
#include "../../../tools/tests.hpp"
#include <algorithm>

namespace games::_synthetic {
inline void checks(Tests &t)
{
	Machine m = t.machine(t.host("hostfs.irx\n"), "basic", t.early);
	m.run();
	t.expect("entry code of this game ran", m.ee.word(0x300060) == 0x12345678);
	auto old = m.ee.memory.begin();
	t.expect("agent at this game's address, nothing at another's",
		m.ee.word(t.game.agent()) == 0x4D585249 && std::all_of(old + 0x9AC000, old + 0xAAD000, [](u8 b) { return !b; }));
}
}
