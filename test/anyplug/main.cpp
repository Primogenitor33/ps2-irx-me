// Uses no address: no tag, must load in every game.
#define IRXME_ANY_GAME
#include <irxme.hpp>

IRXME_PLUGIN("anyplug", 1, 0)
{
	u32 a = irxme::alloc(16);
	printf("[any] %s\n", a && !irxme::put(a, 5) && irxme::get<int>(a) == 5 ? "works" : "FAIL");
	return MODULE_NO_RESIDENT_END;
}
