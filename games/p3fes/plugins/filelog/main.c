/* Logs which files Persona 3 FES opens, with the result. Handy to find out what
 * to replace. Also shows a call to a game function and a per-frame callback. */
#include <loadcore.h>
#include <stdio.h>
#include <sysclib.h>
#include <irxme.h>
#include <p3fes.h>

IRX_ID("irxme_filelog", 1, 0);

static void before_open(IrxmeCtx *ctx)
{
	char name[128];
	if (irxme_read_str(name, ctx->r[IRXME_A0], sizeof(name)) > 0)
		printf("[filelog] open %s\n", name);
	*ctx->cookie = ctx->r[IRXME_A2];           /* remembered for after_open */
	/* ctx->r[IRXME_A0] = ...;                    change an argument        */
	/* irxme_ctx_return(ctx, 0);                  don't call the original   */
}
static void after_open(IrxmeCtx *ctx)
{
	printf("[filelog] mode %d -> handle %x\n", (int)*ctx->cookie, (int)ctx->r[IRXME_V0]);
}
static void each_frame(void *user)
{
	/* irxme_write32(0x00xxxxxx, 999);            e.g. pin a value          */
	(*(int *)user)++;
}

int _start(int argc, char *argv[])
{
	static int frames;
	static const char hello[] = "[filelog] hello from the EE, heap at %08X\n";
	u32 text;
	(void)argc; (void)argv;

	/* Call a game function: its own printf, with a string in EE memory. */
	text = irxme_alloc(64);
	if (text) {
		irxme_write(text, hello, sizeof(hello));
		irxme_call(P3F_printf, text, irxme_read32(P3F_heap_start), 0, 0);
	}
	irxme_hook(P3F_cvFsOpen, before_open, after_open, 0);
	irxme_on_frame(each_frame, &frames);
	return MODULE_RESIDENT_END;
}
