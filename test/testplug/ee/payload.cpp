#include <irxme_ee.hpp>
IRXME_ORIGINAL(int, original, int);
IRXME_FUNCTION(int, sum9, 0x310000, int, int, int, int, int, int, int, int, int);
IRXME_EXPORT int native(int x) { return original(x + 40) ? 0x7777 : 0; }
IRXME_EXPORT __attribute__((noinline)) int deep(int n)      /* calls itself, so hooks on it pile up */
{
	int (*volatile again)(int) = deep;
	return n ? again(n - 1) + 1 : 0;
}
/* A native hook changes no register that the original leaves alone. Loads all of them, calls
 * the hooked tb() and looks again. 1: fine, 0: one was changed. */
IRXME_EXPORT int keeps();
IRXME_CODE(R"(
	.globl keeps
keeps:	addiu $sp, $sp, -32
	sd    $31, 0($sp)
	lui   $4, 0x5a00
	.irp r,5,6,7,8,9,10,11,12,13,14,15,24,25
	addiu $\r, $4, \r
	dsll32 $\r, $\r, 0
	ori   $\r, $\r, \r
	.endr
	.irp r,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19
	addiu $2, $4, \r
	mtc1  $2, $f\r
	.endr
	li    $4, 3
	li    $1, 0x1234
	jal   0x330200
	 nop
	li    $3, 3
	bne   $4, $3, 1f
	 li   $3, 0x1234
	bne   $1, $3, 1f
	 nop
	lui   $4, 0x5a00
	.irp r,5,6,7,8,9,10,11,12,13,14,15,24,25
	addiu $3, $4, \r
	dsll32 $3, $3, 0
	ori   $3, $3, \r
	bne   $3, $\r, 1f
	 nop
	.endr
	.irp r,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19
	addiu $3, $4, \r
	mfc1  $2, $f\r
	bne   $2, $3, 1f
	 nop
	.endr
	b     2f
	 li   $2, 1
1:	li    $2, 0
2:	ld    $31, 0($sp)
	jr    $31
	 addiu $sp, $sp, 32
)");
/* Arguments on the stack, and hook_jump(): that code has the caller's own $sp. */
IRXME_EXPORT __attribute__((noinline)) int ten(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j)
{ asm volatile("" ::: "memory"); return a + b + c + d + e + f + g + h + 10 * i + 100 * j; }
IRXME_ORIGINAL(int, original_ten, int, int, int, int, int, int, int, int, int, int);
IRXME_EXPORT int my_ten(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j) { return original_ten(a, b, c, d, e, f, g, h, i, j + 1); }
IRXME_EXPORT int call_ten() { int (*volatile p)(int, int, int, int, int, int, int, int, int, int) = ten; return p(1, 1, 1, 1, 1, 1, 1, 1, 2, 3); }
IRXME_EXPORT int guarded(); IRXME_EXPORT int direct(); IRXME_EXPORT int stack_pointer(); IRXME_EXPORT int distances();
IRXME_CODE(R"(
	.globl guarded, direct, stack_pointer, distances
guarded: li   $2, 0
	li    $2, 0
	jr    $31
	 nop
direct:	li    $2, 0
	li    $2, 0
	jr    $31
	 nop
stack_pointer:
	jr    $31
	 move $2, $sp
distances:
	addiu $sp, $sp, -16
	sd    $31, 0($sp)
	jal   direct
	 nop
	subu  $3, $sp, $2
	sll   $3, $3, 16
	sw    $3, 8($sp)
	jal   guarded
	 nop
	subu  $2, $sp, $2
	lw    $3, 8($sp)
	or    $2, $2, $3
	ld    $31, 0($sp)
	jr    $31
	 addiu $sp, $sp, 16
)");
/* hook_jump() in the middle of a function: goes back behind the hook, or for 0 to another place. */
IRXME_EXPORT int middle(int); IRXME_EXPORT int detour();
IRXME_SHARED(u32, after_middle);
IRXME_CODE(R"(
	.globl middle, detour
middle:	addiu $sp, $sp, -16
	sd    $4, 0($sp)
	li    $2, 1
	li    $25, 2
	addu  $2, $2, $25
	ld    $4, 0($sp)
	jr    $31
	 addiu $sp, $sp, 16
detour:	lui   $24, %hi(after_middle)
	lw    $24, %lo(after_middle)($24)
	beqz  $4, 1f
	 nop
	jr    $24
	 nop
1:	li    $2, 500
	jr    $31
	 addiu $sp, $sp, 16
)");
IRXME_SHARED(u32, target);
IRXME_REPLACE(00300100, volatile u32 *, &target);      /* a word of the "game" that points here */
IRXME_CODE(".globl counter_code\n counter_code: lui $2, %hi(target)\n jr $31\n lw $2, %lo(target)($2)");
IRXME_PATCH(00300110, "j counter_code\n nop");

/* Functions whose stack frames the compiler makes 8, 24, 40.. bytes. They have
 * to come out right and aligned: see align_stack() in tools/build.cpp. */
#define NI __attribute__((noinline))
static NI int leaf(volatile int *p, int n) { int s = 0; while (n--) s += *p++; return s; }
static NI int small(int a) { return leaf(&a, 1) + 1; }
static NI int buffers(int a, int b) { int x[5], *p; for (p = x; p < x + 5; p++) *p = a++; return leaf(x, 5) * b + small(a); }
static NI int stack_in(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j)
{ int t = small(a); return t + b + c + d + e + f + g + h + i * 100 + j * 1000; }
static NI int stack_out(int a) { int k = small(a); return stack_in(k, 1, 1, 1, 1, 1, 1, 1, a, k) + k; }
static NI float mixed(int a, float x, int b, float y) { int t[3] = { a, b, a }; return x * leaf(t, 3) + y; }
static NI int varsum(int n, ...)
{ __builtin_va_list v; int s = 0; __builtin_va_start(v, n); while (n--) s += __builtin_va_arg(v, int); __builtin_va_end(v); return s + small(n); }
IRXME_EXPORT int frames(int a)
{
	if (small(a) != a + 1) return 1;
	if (buffers(a, 3) != (5 * a + 10) * 3 + a + 6) return 2;
	if (stack_out(a) != (a + 2) + 7 + a * 100 + (a + 1) * 1000 + a + 1) return 3;
	if (mixed(a, 0.5f, 4, 2.0f) != 0.5f * (2 * a + 4) + 2.0f) return 4;
	if (varsum(11, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, a) != 55 + a) return 5;
	if (sum9(1, 1, 1, 1, 1, 1, 1, 1, a) != 36 + 9 * a) return 6;
	return 0x600D;
}
/* Variables far apart: the upper half of an address is rounded by the lower one, and the list of
 * places has to skip more than it can count. */
static int far_apart[5][5000] = { { 1 }, { 2 }, { 3 }, { 4 }, { 5 } };
static int *const ends[] = { &far_apart[0][4999], &far_apart[2][0], &far_apart[4][4999] };
IRXME_EXPORT int rounded()
{
	for (int i = 0; i < 5; i++) if (*(volatile int *)&far_apart[i][0] != i + 1) return i + 1;
	*ends[0] = 7; *ends[2] = 9;
	return *(volatile int *)&far_apart[0][4999] == 7 && *(volatile int *)&far_apart[4][4999] == 9 && *ends[1] == 3 ? 0x600D : 6;
}
