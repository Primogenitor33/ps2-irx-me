// Meets test/ramplug: each looks for the other by name.
#include <irxme.hpp>
#include <ee.hpp>
using namespace irxme;
static void everyone_is_here()
{
	put(ee::other, published("ramplug.hello"));
	printf("[meet] sees %d\n", (int)call(ee::ask));
}
IRXME_PLUGIN("meetplug", 1, 0)
{
	if (install(ee::payload) < 0 || publish("meetplug.hello", ee::meeting) < 0) printf("[meet] FAIL\n");
	on_loaded(everyone_is_here);
	return MODULE_RESIDENT_END;
}
