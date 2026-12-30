/* Behaviour of the stand-ins in fns.h on real hardware or PCSX2. */
int impl_printf(const char *f, u32 a, u32 b) { P("GAMEPRINTF "); P(f, a, b); return 0; }
int impl_exists(const char *p) { int f = fioOpen(p, O_RDONLY); if (f < 0) return 0; fioClose(f); return 1; }
int impl_cvFsInit(int a, int b, int c) { P("CALL cvFsInit %d %d %d\n", a, b, c); return 1; }
int impl_cvFsAddDev(const char *n, void *i, int z) { P("CALL cvFsAddDev %s %x %d\n", n, i, z); return 1; }
int impl_fsSetDir(const char *n) { P("CALL fsSetDir %s\n", n); return 1; }
int impl_cvFsOpen(const char *n, void *d, int m)
{
	int hit = -1, f;
	if (n[0] == 'h') { f = fioOpen(n, O_RDONLY); hit = f >= 0; if (hit) fioClose(f); }
	P("CALL cvFsOpen %s %x %d readable=%d\n", n, d, m, hit);
	return 1;
}
#define N(x) int impl_##x(const char *n) { P("CALL " #x " %s\n", n); return 1; }
N(n5566d0) N(n556790) N(n556be8) N(n557050)
#define I(x) int impl_##x(int n) { P("CALL " #x " %d\n", n); return 1; }
I(n556b28) I(n556ed0) I(n556f90) I(n566b08)
