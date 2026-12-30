// The game's drivers, then the function named as late_load in games/_synthetic/game.hpp, then more drivers.
#include "scenario.hpp"
IRXME_FUNCTION(int, soon_after, 0x312000, int);
extern "C" void scenario()
{
	load_module("cdrom0:\\IRX\\SOUND.IRX;1", 0, 0);
	check("before", soon_after(1));
	check("again", soon_after(1));
	load_module("cdrom0:\\IRX\\LAST.IRX;1", 0, 0);
}
