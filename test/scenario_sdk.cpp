#include "scenario.hpp"
/* targets for the test plugin, at fixed addresses via game.ld */
__attribute__((section(".t0"), noinline)) int sum9_impl(int a,int b,int c,int d,int e,int f,int g,int h,int i)
{ return a+2*b+3*c+4*d+5*e+6*f+7*g+8*h+9*i; }
__attribute__((section(".t1"), noinline)) float pickf_impl(int a, float x, int b, float y)
{ V(0) = a; V(1) = b; return a > b ? x : y; }
__attribute__((section(".t2"), noinline)) int nested_impl(int x) { return inner("in-nested", x, 0) ? x * 10 : 0; }
IRXME_FUNCTION(int, sum9, 0x310000, int,int,int,int,int,int,int,int,int);
IRXME_FUNCTION(float, pickf, 0x311000, int, float, int, float);
IRXME_FUNCTION(int, nested, 0x312000, int);
IRXME_FUNCTION(int, mid, 0x320000, int);
IRXME_FUNCTION(int, changed, 0x321000);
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
	check("unhooked", tc(1));
	V(13) = 1;
}
