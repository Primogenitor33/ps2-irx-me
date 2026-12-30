// Starting point for a plugin that lives in main RAM only: copy this folder. Its
// name becomes the plugin's. It runs inside the game at full speed and takes no
// IOP memory. It works in every supported game: it counts the IOP modules the
// game loads and says so in the log.
#include <irxme_ram.hpp>
using namespace irxme;

static int loaded, frames;

IRXME_ORIGINAL(int, original_load, int, int, int, int);      // the hooked original
static int my_load(int a, int b, int c, int d)               // runs instead of it, on the game's thread
{
	loaded++;
	return original_load(a, b, c, d);
}

IRXME_RAM_PLUGIN("ram_template")
{
	hook(game.any_module_load(), my_load, original_load_slot);
	print("[ram_template] running in %s\n", game.name);
}

IRXME_EVERY_FRAME
{
	// IRXME_VARIABLE(int, 0x00xxxxxx) = 999;                e.g. pin a value
	if (++frames == 600) print("[ram_template] the game loaded %d modules so far\n", loaded);
}
