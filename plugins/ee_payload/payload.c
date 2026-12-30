/* Runs on the EE, inside the game's threads. No IOP round trip, so this is
 * the way to hook functions that run many times per frame. */
#include <irxme_ee.h>

IRXME_EXPORT volatile u32 load_count;                         /* read by the IRX */
IRXME_ORIG(int, orig_load, const char *, int, const void *, int *, int); /* the game's own */

IRXME_EXPORT int my_load(const char *path, int arglen, const void *args, int *result, int mode)
{
	load_count++;
	return orig_load(path, arglen, args, result, mode);
}
