// Takes more IOP memory than any game leaves, so the core has to refuse it.
#define IRXME_ANY_GAME
#include <irxme.hpp>
static volatile unsigned char big[0x170000];
IRXME_PLUGIN("bigplug", 1, 0)
{
	big[0] = 1;
	printf("[big] must not run\n");
	return MODULE_RESIDENT_END;
}
