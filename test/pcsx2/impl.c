/* Runs on real PCSX2 + BIOS. Prints over EE SIO, which PCSX2 logs. */
#include <tamtypes.h>
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <iopcontrol.h>
#include <sio.h>
#include <stdarg.h>
#include <irxme_game.h>
#include <fcntl.h>
#define NEWLIB_PORT_AWARE
#include <fileio.h>
extern void scenario(void);
#include <stdio.h>
static void P(const char *f, ...)
{
	char b[400]; va_list v; int i;
	va_start(v, f); vsnprintf(b, sizeof(b), f, v); va_end(v);
	for (i = 0; b[i]; i++) sio_putc(b[i]);
}
int impl_load_module(const char *p, int n, const char *a, int *res, int mode)
{
#if IRXME_LOAD_MODULE_HOOK != IRXME_LOAD_MODULE
	if (mode || !res) P("BAD module load arguments %x %x\n", res, mode);
	*res = 0;
#endif
	int r = SifLoadModule(p, n, a);
	P("CALL sceSifLoadModule %s %d -> %s\n", p, n, r < 0 ? "error" : "ok");
	return r;
}
int impl_ta(int n) { P("CALL ta %d\n", n); return 1; }
int impl_tb(int n) { P("CALL tb %d\n", n); return 1; }
int impl_tc(int n) { P("CALL tc %d\n", n); return 1; }
int impl_inner(const char *n) { P("CALL inner %s\n", n); return 1; }
#include "impl.inc"
int impl_check(const char *n, int v) { P("CHECK %s %x\n", n, v); return 0; }

static int on_vb(int c) { (*(volatile int *)0x300050)++; __asm__ volatile("sync.l\n ei"); return 0; }
void real_main(void)
{
	SifInitRpc(0);
	while (!SifIopReset("", 0)) ;
	while (!SifIopSync()) ;
	SifInitRpc(0);
	SifLoadFileInit();
	fioInit();
	*(volatile int *)0x300050 = 0; AddIntcHandler(2, on_vb, 0); EnableIntc(2);
	P("GAME start\n");
	scenario();
	P("GAME done\n");
	for (;;) SleepThread();
}
