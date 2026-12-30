// Makes every bolt you pick up count several times. "bolts.irx 5" in plugins.txt
// sets how many, 10 without a number.
#include <irxme.hpp>
#include <rac1/rac1.hpp>
extern "C" {
#include <sysclib.h>
}
using namespace irxme;

static int factor = 10;

static void each_frame(void *)
{
	static int had, had_collected;
	int now = get<int>(rac1::bolts), collected = get<int>(rac1::bolts_collected);
	int more = now - had;
	// Loading a saved game changes both as well, but by a lot at once.
	if (more > 0 && more <= 250 && more == collected - had_collected) {
		now += more * (factor - 1);
		put(rac1::bolts, now);
	}
	had = now;
	had_collected = collected;
}

IRXME_PLUGIN("bolts", 1, 0)
{
	if (argc > 1) factor = strtol(argv[1], nullptr, 10);
	if (factor < 1 || factor > 1000) factor = 10;
	printf("[bolts] each one counts %d times\n", factor);
	return on_frame(each_frame) < 0 ? MODULE_NO_RESIDENT_END : MODULE_RESIDENT_END;
}
