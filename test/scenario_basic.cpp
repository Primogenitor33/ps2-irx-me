#include "scenario.hpp"
extern "C" void scenario()
{
	int i;
	load_module("cdrom0:\\IRX\\SOUND.IRX;1", 4, "abc");
	load_module("cdrom0:\\IRX\\MISSING.IRX;1", 0, 0);
	check("kept", kept(game.load_module ? game.load_module : game.trigger, "cdrom0:\\IRX\\SOUND.IRX;1", 0, 0));
	load_module("host0:IRX/SOUND.IRX", 0, 0);
	for (i = 0; i < 12; i++) ta(i);
	load_module("cdrom0:\\IRX\\SOUND.IRX;1", 0, 0);
	check("end", 1);
}
