// HostFS for games that have no version of their own: replaces IOP modules
// only. To replace other files, copy this to games/<id>/plugins/hostfs and add
// hooks for the functions the game opens files with. games/p3fes has one.
#include <hostfs.hpp>

IRXME_PLUGIN("irxme_hostfs", 1, 0)
{
	hostfs::arguments(argc, argv);
	if (hostfs::hook_modules() < 0) {
		printf("[HostFs] can't hook the module loader\n");
		return MODULE_NO_RESIDENT_END;
	}
	return MODULE_RESIDENT_END;
}
