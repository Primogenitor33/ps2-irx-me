// Starting point for a plugin: copy this folder. Its name becomes the plugin's.
// It works in every supported game, because the only address it uses comes from
// the game description: it logs the IOP modules the game loads, with their names
// if the game loads them by name.
#include <irxme.hpp>
using namespace irxme;

static void before_load(Context &ctx)
{
	char name[128];
	if (read_string(name, ctx.r[A0], sizeof(name)) > 0)
		printf("[template] load %s\n", name);
	ctx.cookie = ctx.r[A1];                 // remembered for after_load
	// ctx.r[A0] = ...;                        change an argument
	// ctx.skip_and_return(0);                 don't call the original
}
static void after_load(Context &ctx)
{
	printf("[template] %d argument bytes -> module %d\n", (int)ctx.cookie, (int)ctx.r[V0]);
}
static void each_frame(void *)
{
	// put(0x00xxxxxx, 999);                   e.g. pin a value
}

IRXME_PLUGIN("template", 1, 0)
{
	printf("[template] running in %s, %d bytes for plugins\n", game.name, (int)(game.heap_end() - game.heap()));
	if (hook(game.any_module_load(), before_load, after_load) < 0)
		return MODULE_NO_RESIDENT_END;
	on_frame(each_frame);
	return MODULE_RESIDENT_END;
}
