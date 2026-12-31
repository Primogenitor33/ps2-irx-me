#include "scenario.hpp"
/* targets for the test plugin, at fixed addresses via game.ld */
__attribute__((section(".t0"), noinline)) int sum9_impl(int a,int b,int c,int d,int e,int f,int g,int h,int i)
{ return a+2*b+3*c+4*d+5*e+6*f+7*g+8*h+9*i; }
__attribute__((section(".t1"), noinline)) float pickf_impl(int a, float x, int b, float y)
{ V(0) = a; V(1) = b; return a > b ? x : y; }
__attribute__((section(".t2"), noinline)) int nested_impl(int x) { return inner("in-nested", x, 0) ? x * 10 : 0; }
IRXME_FUNCTION(int, sum9, 0x310000, int,int,int,int,int,int,int,int,int);
/* a "level": swap(n) puts code for x + n + 0x55 at 314000 + n * 16, and nothing where it was before */
__attribute__((section(".t5"), noinline)) int swap_impl(int version)
{
	auto place = reinterpret_cast<volatile u32 *>(0x314000);
	for (int i = 0; i < 16; i++) if (version != 2 || game.code_end <= 0x314000) place[i] = 0;   /* 2 leaves the old hook standing, if that is in the replaced area */
	place += version * 4;
	place[0] = 0x24820000 | version; place[1] = 0x24420055; place[2] = 0x03E00008;
	for (int what = 0; what <= 2; what += 2) {
		register int a asm("$4") = what; register int n asm("$3") = 0x64;
		asm volatile("syscall" : "+r"(a), "+r"(n) :: "$2", "$5", "$6", "$7", "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25", "memory");
	}
	return version;
}
asm(".section .t6, \"ax\"\n .word 0x24820000, 0x24420055, 0x03E00008, 0\n .space 48\n .text\n");
IRXME_THUNK_(swap, " la $25, swap_address\n");
asm(".globl swap_address\n swap_address = %0\n" :: "i"(game.code_loader ? game.code_loader : 0x314000));
extern "C" int swap(int version);
IRXME_FUNCTION(int, code0, 0x314000, int);
IRXME_FUNCTION(int, code1, 0x314010, int);
IRXME_FUNCTION(int, code2, 0x314020, int);
IRXME_FUNCTION(float, pickf, 0x311000, int, float, int, float);
IRXME_FUNCTION(int, nested, 0x312000, int);
IRXME_FUNCTION(int, mid, 0x320000, int);
IRXME_FUNCTION(int, changed, 0x321000);
/* Runs with this in $sp until the plugin has seen that many more frames, or for as many rounds. Returns the frames. */
extern "C" int with_sp(u32 sp, int frames, int rounds);
asm(R"(
	.text
	.set push
	.set noreorder
	.globl with_sp
with_sp:
	move  $8, $29
	move  $29, $4
	lui   $9, 0x30
	lw    $10, 0x30($9)
1:	lw    $2, 0x30($9)
	subu  $2, $2, $10
	slt   $11, $2, $5
	beqz  $11, 2f
	 addiu $6, $6, -1
	bgtz  $6, 1b
	 nop
2:	jr    $31
	 move  $29, $8
	.set pop
)");
alignas(16) static char own_stack[4096];
extern "C" void scenario()
{
	int i;
	load_module("x", 0, 0);              /* boots everything */
	check("sum9", sum9(1,2,3,4,5,6,7,8,9));   /* pre a0=100, post +1 */
	check("sum9again", sum9(1,1,1,1,1,1,1,1,1));
	V(2) = 0; { union { float f; int i; } u; u.f = pickf(9, 1.5f, 3, 2.5f); check("pickf", u.i); }
	check("nested", nested(4));               /* callback calls into a hooked function */
	check("mid", mid(5));
	check("changed", changed());               /* registers lost by a hook in the middle */
	check("skip", ta(1, 2));
	check("kept", kept(0x310000, 1, 2, 3));
	check("native", tb(3));
	check("chain", tc(1));
	V(10) = 1;                                /* wake the plugin's own thread */
	for (i = 0; V(11) != 1 && i < 60000000; i++) ;
	check("thread", V(11));
	check("frames", V(12) > 0);
	with_sp(0x47800080, 1000, 2000000);       /* data in $sp, as Ratchet & Clank has while it draws: nothing may interrupt this */
	check("frames after data in $sp", with_sp(reinterpret_cast<u32>(&i) & ~15u, 2, 20000000) >= 2);
	check("frames on a stack of the game's own", with_sp(reinterpret_cast<u32>(own_stack + sizeof(own_stack)), 3, 40000000) >= 3);
	check("unhooked", tc(1));
	if (game.code_loader) {
		check("code0", code0(5));               /* +1000 by the plugin's hook */
		check("swap", swap(1));
		check("code1", code1(5));
		swap(2); swap(2);
		check("code2", code2(5));
		check("changes", V(14));
	}
	V(13) = 1;
}
