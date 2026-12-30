/* Starting point for a plugin: copy this folder, rename NAME in the Makefile.
 * It works in every supported game, because the only address it uses comes from
 * the game description: it logs the IOP modules the game loads. */
#include <loadcore.h>
#include <stdio.h>
#include <irxme.h>

IRX_ID("irxme_template", 1, 0);

static void before_load(IrxmeCtx *ctx)
{
	char name[128];
	if (irxme_read_str(name, ctx->r[IRXME_A0], sizeof(name)) > 0)
		printf("[template] load %s\n", name);
	*ctx->cookie = ctx->r[IRXME_A1];            /* remembered for after_load */
	/* ctx->r[IRXME_A0] = ...;                     change an argument        */
	/* irxme_ctx_return(ctx, 0);                   don't call the original   */
}
static void after_load(IrxmeCtx *ctx)
{
	printf("[template] %d argument bytes -> module %d\n", (int)*ctx->cookie, (int)ctx->r[IRXME_V0]);
}
static void each_frame(void *user)
{
	/* irxme_write32(0x00xxxxxx, 999);             e.g. pin a value          */
	(*(int *)user)++;
}

int _start(int argc, char *argv[])
{
	static int frames;
	(void)argc; (void)argv;

	printf("[template] running in %s, %d bytes for plugins\n", IRXME_GAME_NAME, IRXME_EE_HEAP_END - IRXME_EE_HEAP);
	if (irxme_hook(IRXME_LOAD_MODULE_HOOK, before_load, after_load, 0) < 0)
		return MODULE_NO_RESIDENT_END;
	irxme_on_frame(each_frame, &frames);
	return MODULE_RESIDENT_END;
}
