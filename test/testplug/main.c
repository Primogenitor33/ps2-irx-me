#include <loadcore.h>
#include <stdio.h>
#include <sysclib.h>
#include <thbase.h>
#include <irxme.h>
#include "ee_payload.h"
IRX_ID("irxme_test", 1, 0);
#define V(n) (0x300000 + 4 * (n))
#define T(c) do { n++; if (!(c)) { bad++; printf("FAIL line %d\n", __LINE__); } } while (0)
static int n, bad, frames, chain1, chain2;
static void sum_pre(IrxmeCtx *c) { c->r[IRXME_A0] = 100; *c->cookie = 1; }
static void sum_post(IrxmeCtx *c) { c->r[IRXME_V0] += *c->cookie; }
static void f_pre(IrxmeCtx *c) { T(c->f[12] == irxme_f2u(1.5f)); T(c->f[13] == irxme_f2u(2.5f)); T(c->r[IRXME_A1] == 3); c->f[12] = irxme_f2u(8.0f); }
static void nest_pre(IrxmeCtx *c) { T(irxme_call(0x310000, 1, 0, 0, 0) == 101); }
static void mid(IrxmeCtx *c) { T(c->r[IRXME_V0] == 10 && c->r[IRXME_T0] == 7); c->r[IRXME_T0] = 90; }
/* A slow callback must not keep the EE from taking interrupts. V(20) counts
 * vblanks in the PCSX2 stand-in; the simulator leaves it at 0. */
static void skip(IrxmeCtx *c)
{
	int a = irxme_read32(V(20)), b;
	DelayThread(500000);
	b = irxme_read32(V(20));
	printf("vblanks during a 0.5 s callback: %d\n", b - a);
	T(!a || b - a >= 28);
	irxme_ctx_return(c, 0x1234);
}
static void ch1(IrxmeCtx *c) { *(int *)c->user += 1; }
static void frame(void *u) { frames++; irxme_write32(V(12), frames); }
static void late(void *u)
{
	IrxmeCall k; u32 i;
	while (!irxme_read32(V(10))) DelayThread(1000);
	T(chain1 == 1 && chain2 == 1);
	T(irxme_unhook((int)((u32 *)u)[0]) == IRXME_ERR_BUSY);   /* bottom of the chain */
	T(irxme_unhook((int)((u32 *)u)[1]) == 0);
	memset(&k, 0, sizeof(k)); k.func = 0x310000;
	for (i = 0; i < 8; i++) k.a[i] = i + 1;
	k.a[0] = 0; k.stack[0] = 9;
	T(irxme_callx(&k) == 0 && k.v0 == 100 + 4 + 9 + 16 + 25 + 36 + 49 + 64 + 81 + 1);
	memset(&k, 0, sizeof(k)); k.func = 0x311000;
	k.a[0] = 1; k.a[1] = 3; k.f[0] = irxme_f2u(1.5f); k.f[1] = irxme_f2u(2.5f);
	T(irxme_callx(&k) == 0 && k.f0 == irxme_f2u(2.5f));
	k.func = 0x40000000; T(irxme_callx(&k) == IRXME_ERR_FAULT);
	printf("late: %d checks, %d bad\n", n, bad);
	irxme_write32(V(11), bad ? 2 : 1);
	ExitDeleteThread();
}
int _start(int argc, char *argv[])
{
	static u8 a[700], b[700];
	static u32 ids[2];
	u32 i, j, p, q, r; iop_thread_t t; char s[8];
	T(argc == 3 && !strcmp(argv[1], "one") && !strcmp(argv[2], "two"));
	for (i = 0; i < sizeof(a); i++) a[i] = i * 7;
	for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) {
		memset(b, 0, sizeof(b));
		T(irxme_write(0x301000 + i, a + j, 600 + i) == 0);
		T(irxme_read(b + 3 - j, 0x301000 + i, 600 + i) == 0);
		T(!memcmp(a + j, b + 3 - j, 600 + i) && b[3 - j + 600 + i] == 0);
	}
	T(irxme_fill(0x301001, 0xAB, 5) == 0 && irxme_read8(0x301005) == 0xAB && irxme_read8(0x301006) != 0xAB);
	T(irxme_write(0x301000, "hello", 6) == 0);
	T(irxme_read_str(s, 0x301000, 8) == 5 && !strcmp(s, "hello"));
	T(irxme_read_str(s, 0x301000, 4) == 3 && !strcmp(s, "hel"));
	T(irxme_read(b, 0, 4) == IRXME_ERR_FAULT && irxme_write(0x1FFFFFF, a, 4) == IRXME_ERR_FAULT);
	T(irxme_write(0x70000010, a, 16) == 0 && irxme_read8(0x70000011) == 7);
	p = irxme_alloc(100); q = irxme_alloc(16); T(p == IRXME_EE_HEAP && q == p + 112);
	T(irxme_reserve(p + 200, 32) == 0 && irxme_reserve(p + 190, 32) == IRXME_ERR_FULL);
	T(irxme_free(p) == 0 && irxme_free(p) < 0 && irxme_alloc(112) == p);
	r = irxme_alloc(IRXME_EE_HEAP_END - IRXME_EE_HEAP); T(r == 0);
	T(irxme_reserve(IRXME_EE_HEAP - 16, 16) < 0 && irxme_reserve(IRXME_EE_HEAP_END - 16, 32) < 0);
	T(irxme_reserve(EE_BASE, ee_payload_size) == 0);
	T(irxme_patch_code(EE_BASE, ee_payload, ee_payload_size) == 0);
	T(irxme_call(EE_frames, 7, 0, 0, 0) == 0x600D);
	T(irxme_hook(0x310000, sum_pre, sum_post, 0) >= 0);
	T(irxme_hook(0x311000, f_pre, 0, 0) >= 0);
	T(irxme_hook(0x312000, nest_pre, 0, 0) >= 0);
	T(irxme_hook_mid(0x320008, mid, 0) >= 0);
	T(irxme_hook_mid(0x320018, mid, 0) == IRXME_ERR_RELOC);
	T(irxme_hook(0x320018, skip, 0, 0) == IRXME_ERR_RELOC);
	T(irxme_hook(0x330100, skip, 0, 0) >= 0);
	ids[0] = irxme_hook(0x330300, ch1, 0, &chain1);
	ids[1] = irxme_hook(0x330300, ch1, 0, &chain2);
	T(irxme_hook_native(0x330200, EE_native, EE_orig_slot) >= 0);
	T(irxme_on_frame(frame, 0) == 0);
	t.attr = TH_C; t.option = 0; t.thread = late; t.stacksize = 0x1000; t.priority = 50;
	StartThread(CreateThread(&t), ids);
	printf("boot: %d checks, %d bad\n", n, bad);
	return MODULE_RESIDENT_END;
}
