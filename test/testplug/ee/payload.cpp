#include <irxme_ee.hpp>
IRXME_ORIGINAL(int, original, int);
IRXME_FUNCTION(int, sum9, 0x310000, int, int, int, int, int, int, int, int, int);
IRXME_EXPORT int native(int x) { return original(x + 40) ? 0x7777 : 0; }
IRXME_EXPORT __attribute__((noinline)) int deep(int n)      /* calls itself, so hooks on it pile up */
{
	int (*volatile again)(int) = deep;
	return n ? again(n - 1) + 1 : 0;
}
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
