// For the plugins that live in main RAM, see test/ramplug.
#define scenario sdk_scenario
#include "scenario_sdk.cpp"
#undef scenario
extern "C" void scenario()
{
	load_module("x", 0, 0);
	check("ta", ta(1, 2));
	if (game.code_loader) {
		check("code0", code0(5));
		swap(1);
		check("code1", code1(5));
		swap(2);
		check("code2", code2(5));
	}
	for (int i = 0; i < 6000000; i++) V(21) = i;                /* some frames */
	check("end", 1);
}
