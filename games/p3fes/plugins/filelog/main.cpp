// Logs which files Persona 3 FES opens, with the result. Handy to find out what
// to replace. Also shows a call to a game function.
#include <irxme.hpp>
#include <p3fes/p3fes.hpp>
using namespace irxme;

static void before_open(Context &ctx)
{
	char name[128];
	if (read_string(name, ctx.r[A0], sizeof(name)) > 0)
		printf("[filelog] open %s\n", name);
	ctx.cookie = ctx.r[A2];                 // remembered for after_open
}
static void after_open(Context &ctx)
{
	printf("[filelog] mode %d -> handle %x\n", (int)ctx.cookie, (int)ctx.r[V0]);
}

IRXME_PLUGIN("filelog", 1, 0)
{
	// Call the game's own printf, with a string in EE memory.
	static const char hello[] = "[filelog] hello from the EE, heap at %08X\n";
	if (u32 text = alloc(sizeof(hello))) {
		write(text, hello, sizeof(hello));
		call(p3f::printf, text, get<u32>(p3f::heap_start));
	}
	hook(p3f::cvFsOpen, before_open, after_open);
	return MODULE_RESIDENT_END;
}
