/* Built with ANY_GAME: no tag, no addresses. Must load everywhere. */
#include <loadcore.h>
#include <stdio.h>
#include <irxme.h>
#ifdef IRXME_EE_HEAP
#error ANY_GAME plugins must not see addresses
#endif
IRX_ID("irxme_any", 1, 0);
int _start(int argc, char *argv[])
{
	u32 a = irxme_alloc(16);
	printf("[any] %s\n", a && !irxme_write32(a, 5) && irxme_read32(a) == 5 ? "works" : "FAIL");
	return MODULE_NO_RESIDENT_END;
}
