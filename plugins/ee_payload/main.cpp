// Uploads ee/payload.cpp to the EE and redirects a game function to it.
#include <irxme.hpp>
#include <ee.hpp>                           // generated: ee::payload and the exported addresses
using namespace irxme;

static void report(void *)
{
	static u32 last;
	if (u32 n = get<u32>(ee::load_count); n != last) printf("[ee_payload] %d modules loaded\n", (int)(last = n));
}

IRXME_PLUGIN("ee_payload", 1, 0)
{
	if (install(ee::payload) < 0) {
		printf("[ee_payload] memory range taken, choose another IRXME_EE_SLOT\n");
		return MODULE_NO_RESIDENT_END;
	}
	if (hook_native(game.any_module_load(), ee::my_load, ee::original_load_slot) >= 0)
		on_frame(report);
	return MODULE_RESIDENT_END;
}
