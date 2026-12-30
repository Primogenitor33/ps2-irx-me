// Fits only once the made-up game's drivers are in place, see late_load in games/_synthetic/game.hpp.
#define IRXME_ANY_GAME
#include <irxme.hpp>
using namespace irxme;
static volatile unsigned char big[0x148000];
static void now() { printf("[late] on_loaded\n"); }
IRXME_PLUGIN("lateplug", 1, 0)
{
	big[0] = 1;
	printf("[late] starts with %d: %s %s\n", argc, argc > 1 ? argv[1] : "", argc > 2 ? argv[2] : "");
	on_loaded(now);
	return MODULE_RESIDENT_END;
}
