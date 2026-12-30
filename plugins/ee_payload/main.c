/* Uploads payload.c to the EE and redirects a game function to it. */
#include <loadcore.h>
#include <stdio.h>
#include <irxme.h>
#include "ee_payload.h" /* generated: ee_payload[], EE_<symbol> addresses */

IRX_ID("irxme_eepayload", 1, 0);

static void report(void *user)
{
	static u32 last;
	u32 n = irxme_read32(EE_load_count);
	(void)user;
	if (n != last) printf("[ee_payload] %d modules loaded\n", (int)(last = n));
}

int _start(int argc, char *argv[])
{
	(void)argc; (void)argv;
	if (irxme_install(EE_BASE, ee_payload, ee_payload_size, ee_patches) < 0) {
		printf("[ee_payload] address range taken, choose another EE_SLOT\n");
		return MODULE_NO_RESIDENT_END;
	}
	if (irxme_hook_native(IRXME_LOAD_MODULE_HOOK, EE_my_load, EE_orig_load_slot) >= 0)
		irxme_on_frame(report, 0);
	return MODULE_RESIDENT_END;
}
