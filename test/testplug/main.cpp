#include <irxme.hpp>
#include <ee.hpp>
extern "C" {
#include <sysclib.h>
#include <sysmem.h>
#include <thbase.h>
}
using namespace irxme;
#define V(n) (0x300000 + 4 * (n))
#define T(c) do { n++; if (!(c)) { bad++; printf("FAIL line %d\n", __LINE__); } } while (0)
static int many_frames;
static int n, bad, frames, chain1, chain2;
static void sum_pre(Context &c) { c.r[A0] = 100; c.cookie = 1; }
static void sum_post(Context &c) { c.r[V0] += c.cookie; }
static void f_pre(Context &c) { T(c.f[12] == bits(1.5f)); T(c.f[13] == bits(2.5f)); T(c.r[A1] == 3); c.f[12] = bits(8.0f); }
static void nest_pre(Context &c) { T(call(0x310000, 1, 0, 0, 0) == 101); }
static void inside(Context &c) { T(c.r[A1] == 0x5A000005 && c.r[RA] == 0x5A00001F); }
static void mid(Context &c) { T(c.r[V0] == 10 && c.r[T0] == 7); c.r[T0] = 90; }
/* A slow callback must not keep the EE from taking interrupts. V(20) counts
 * vblanks in the PCSX2 stand-in; the simulator leaves it at 0. */
static void skip(Context &c)
{
	int a = get<u32>(V(20)), b;
	DelayThread(500000);
	b = get<u32>(V(20));
	printf("vblanks during a 0.5 s callback: %d\n", b - a);
	T(!a || b - a >= 28);
	c.skip_and_return(0x1234);
}
static void code_hook(Context &c) { c.r[A0] += 1000; }
static int changes, last_hook = -1;
static void code_changed(u32 result)                    // the "level" was replaced, see scenario_sdk.cpp
{
	static const Pattern code[] = { { 0x24820000, 0xFFFF0000 }, { 0x24420055 }, { 0x03E00008 } };
	u32 at = find(0x314000, 0x314040, code);
	T(at == 0x314000u + 16 * (changes > 2 ? 2 : changes));
	T(changes == 0 || unhook(last_hook) == ERR_ARG);       // the core has given it up already
	T((last_hook = hook(at, code_hook)) >= 0);
	T(result == u32(changes > 2 ? 2 : changes));
	put<u32>(V(14), ++changes);
}
static void ch1(Context &c) { *(int *)c.user += 1; }
static void frame(void *u) { frames++; put<u32>(V(12), frames); }
static void late(void *u)
{
	Call k; u32 i;
	while (!get<u32>(V(10))) DelayThread(1000);
	T(chain1 == 1 && chain2 == 1);
	T(many_frames >= 20 && many_frames % 20 == 0);
	T(unhook((int)((u32 *)u)[0]) == ERR_BUSY);   /* bottom of the chain */
	T(unhook((int)((u32 *)u)[1]) == 0);
	memset(&k, 0, sizeof(k)); k.func = 0x310000;
	for (i = 0; i < 8; i++) k.a[i] = i + 1;
	k.a[0] = 0; k.stack[0] = 9;
	T(call(k) == 0 && k.v0 == 100 + 4 + 9 + 16 + 25 + 36 + 49 + 64 + 81 + 1);
	memset(&k, 0, sizeof(k)); k.func = 0x311000;
	k.a[0] = 1; k.a[1] = 3; k.f[0] = bits(1.5f); k.f[1] = bits(2.5f);
	T(call(k) == 0 && k.f0 == bits(2.5f));
	T(call(0x311000, 1, 1.5f, 3, 2.5f) != 0 || get<u32>(V(1)) == 3);
	k.func = 0x40000000; T(call(k) == ERR_FAULT);
	printf("late: %d checks, %d bad\n", n, bad);
	put<u32>(V(11), bad ? 2 : 1);
	ExitDeleteThread();
}
// Far more of everything than fits into the tables' first parts.
static int hits;
static void many_hit(Context &c) { hits++; c.r[A0] += (u32)c.user; }
static void stack_before(Context &c) { c.r[A0] += 1; }
static void stack_after(Context &c) { c.r[V0] += 1; }
static void many_frame(void *) { many_frames++; }
static void many()
{
	constexpr int N = 200;
	static int id[N];
	static u32 block[150];
	int i, ok = 0;
	const u32 code = alloc(16 * N);                 // f(x) = x + 1 + i
	T(code != 0);
	for (i = 0; i < N; i++) {
		const u32 f[4] = { 0x24820000u | i, 0x24420001, 0x03E00008, 0 };
		patch_code(code + 16 * i, f, 16);
	}
	for (i = 0; i < N; i++) ok += (id[i] = hook(code + 16 * i, many_hit, nullptr, (void *)(1000 + i))) >= 0;
	T(ok == N);
	for (i = ok = 0; i < N; i++) ok += call(code + 16 * i, 5) == u32(5 + 1000 + i + 1 + i);
	T(ok == N && hits == N);
	for (i = ok = 0; i < N; i++) ok += unhook(id[i]) == 0;
	T(ok == N);
	for (i = ok = 0; i < N; i++) ok += call(code + 16 * i, 5) == u32(5 + 1 + i);
	T(ok == N && hits == N);
	for (i = ok = 0; i < 12; i++) ok += hook(code, stack_before, stack_after, (void *)i) == id[i];   // the places are used again
	T(ok == 12);
	T(call(code, 5) == 5 + 12 + 1 + 12);
	for (i = ok = 0; i < 150; i++) ok += (block[i] = alloc(16)) != 0;
	T(ok == 150);
	for (i = ok = 0; i < 150; i++) ok += free(block[i]) == 0;
	T(ok == 150);
	for (i = ok = 0; i < 20; i++) ok += on_frame(many_frame) == 0;
	T(ok == 20);
}
// Out of memory: an error, nothing lost, and everything from before still works.
static int deep_hits;
static void deep_hit(Context &) { deep_hits++; }
static void run_out()
{
	static u32 block[64];
	static int id[400];
	int i, made = 0, blocks = 0, before = hits;
	const u32 code = alloc(16 * 400);
	T(code != 0);
	for (i = 0; i < 400; i++) { const u32 f[4] = { 0x24820000u | i, 0x24420001, 0x03E00008, 0 }; patch_code(code + 16 * i, f, 16); }
	for (u32 size = 0x80000; size >= 1024; ) { u32 a = blocks < 64 ? alloc(size) : 0; if (a) block[blocks++] = a; else size /= 2; }
	for (i = 0; i < 400 && (id[i] = hook(code + 16 * i, many_hit, nullptr, (void *)1)) >= 0; i++) made++;
	T(made < 400 && id[made] == ERR_FULL);                       // the EE side is full
	T(call(code + 16 * made, 5) == u32(5 + made + 1) && hits == before);
	T(made == 0 || (call(code, 5) == 7 && hits == before + 1));
	while (blocks) free(block[--blocks]);

	void *iop[64]; int k = 0;                              // and now the IOP side
	for (int size = 0x40000; size >= 256; ) { void *p = k < 64 ? AllocSysMemory(0, size, nullptr) : nullptr; if (p) iop[k++] = p; else size /= 2; }
	for (; made < 400 && (id[made] = hook(code + 16 * made, many_hit, nullptr, (void *)1)) >= 0; made++) ;
	const u32 room = alloc(0x5000);
	T(made < 400 && id[made] == ERR_FULL && room);
	free(room);
	for (i = 0; i < 30; i++) hook(code + 16 * made, many_hit);       // failing again and again costs nothing
	T(alloc(0x5000) == room);
	free(room);
	while (k) FreeSysMemory(iop[--k]);
	for (i = 0; i < made; i++) unhook(id[i]);

	i = hook(ee::deep, deep_hit);                           // 150 calls of one hooked function at the same time
	T(i >= 0 && call(ee::deep, 150) == 150 && deep_hits > 8 && deep_hits < 151);
	unhook(i);
}
IRXME_PLUGIN("testplug", 1, 0)
{
	static u8 a[700], b[700];
	static u32 ids[2];
	u32 i, j, p, q, r; iop_thread_t t; char s[8];
	T(argc == 3 && !strcmp(argv[1], "one") && !strcmp(argv[2], "two"));
	for (i = 0; i < sizeof(a); i++) a[i] = i * 7;
	for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) {
		memset(b, 0, sizeof(b));
		T(write(0x301000 + i, a + j, 600 + i) == 0);
		T(read(b + 3 - j, 0x301000 + i, 600 + i) == 0);
		T(!memcmp(a + j, b + 3 - j, 600 + i) && b[3 - j + 600 + i] == 0);
	}
	T(fill(0x301001, 0xAB, 5) == 0 && get<u8>(0x301005) == 0xAB && get<u8>(0x301006) != 0xAB);
	T(write(0x301000, "hello", 6) == 0);
	T(read_string(s, 0x301000, 8) == 5 && !strcmp(s, "hello"));
	T(read_string(s, 0x301000, 4) == 3 && !strcmp(s, "hel"));
	T(read(b, 0, 4) == ERR_FAULT && write(0x1FFFFFF, a, 4) == ERR_FAULT);
	T(write(0x70000010, a, 16) == 0 && get<u8>(0x70000011) == 7);
	p = alloc(100); q = alloc(16); T(p == game.heap() && q == p + 112);
	T(reserve(p + 200, 32) == 0 && reserve(p + 190, 32) == ERR_FULL);
	T(free(p) == 0 && free(p) < 0 && alloc(112) == p);
	r = alloc(game.heap_end() - game.heap()); T(r == 0);
	T(reserve(game.heap() - 16, 16) < 0 && reserve(game.heap_end() - 16, 32) < 0);
	T(install(ee::payload) == 0 && get<u32>(0x300100) == ee::target);
	put<u32>(ee::target, 77); T(call(0x300110) == 77);
	T(call(ee::frames, 7) == 0x600D);
	T(ee::target >= game.heap() && ee::target < game.heap_end() && !(ee::payload.base & 63) && call(ee::rounded) == 0x600D);
	T(install(ee::payload) == ERR_FULL);                    // it is there already
	T(published("test.irx") == 0 && publish("test.irx", ee::target) == 0 && published("test.irx") == ee::target);
	T(publish("test.irx", ee::target) == 0 && publish("test.irx", 0x300000) == ERR_BUSY && published("test.ir") == 0 && published("test.irx2") == 0);
	T(publish("12345678901234567890123", 0x300000) == 0 && published("12345678901234567890123") == 0x300000);
	T(publish("123456789012345678901234", 0x300000) == ERR_ARG && published("123456789012345678901234") == 0 && publish("", 0x300000) == ERR_ARG && publish("x", 0) == ERR_ARG);
	T(hook(0x310000, sum_pre, sum_post, 0) >= 0);
	T(hook(0x311000, f_pre, 0, 0) >= 0);
	T(hook(0x312000, nest_pre, 0, 0) >= 0);
	T(hook_instruction(0x320008, mid, 0) >= 0);
	T(hook_instruction(0x321100, inside, 0) >= 0);
	T(hook_instruction(0x320018, mid, 0) == ERR_RELOC);
	T(hook(0x320018, skip, 0, 0) == ERR_RELOC);
	T(hook(0x330100, skip, 0, 0) >= 0);
	ids[0] = hook(0x330300, ch1, 0, &chain1);
	ids[1] = hook(0x330300, ch1, 0, &chain2);
	T(hook_native(0x330200, ee::native, ee::original_slot) >= 0);
	T(call(ee::keeps) == 1);
	T(call(ee::call_ten) == 328 && hook_native(ee::ten, ee::my_ten, ee::original_ten_slot) >= 0 && call(ee::call_ten) == 428);
	T(hook_native(ee::guarded, ee::stack_pointer) >= 0 && (r = hook_jump(ee::direct, ee::stack_pointer), int(r) >= 0));
	T(hook_jump(ee::middle + 8, ee::detour, ee::after_middle) >= 0 && call(ee::middle, 1) == 3 && call(ee::middle, 0) == 500);
	T(call(ee::distances) == 272);                          // direct: 0, in the upper half
	T(unhook(int(r)) == 0 && call(ee::direct) == 0);
	T(on_frame(frame, 0) == 0);
	T(find(0x300000, 0x300040, { { 0x12345678 } }) == 0);
	T(on_code_change(code_changed) == (game.code_loader ? 0 : ERR_ARG));
	many();
	run_out();
	t.attr = TH_C; t.option = 0; t.thread = late; t.stacksize = 0x1000; t.priority = 50;
	StartThread(CreateThread(&t), ids);
	printf("boot: %d checks, %d bad\n", n, bad);
	return MODULE_RESIDENT_END;
}
