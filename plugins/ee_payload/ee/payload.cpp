// Runs on the EE, inside the game's threads. No IOP round trip, so this is
// the way to hook functions that run many times per frame.
#include <irxme_ee.hpp>

IRXME_SHARED(u32, load_count);              // read by main.cpp
IRXME_ORIGINAL(int, original_load, const char *, int, const void *, int *, int);

IRXME_EXPORT int my_load(const char *path, int arglen, const void *args, int *result, int mode)
{
	load_count = load_count + 1;
	return original_load(path, arglen, args, result, mode);
}
