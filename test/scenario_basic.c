#include "scenario.h"
void scenario(void)
{
	int i;
	sceSifLoadModule("cdrom0:\\IRX\\SOUND.IRX;1", 4, "abc");
	sceSifLoadModule("cdrom0:\\IRX\\MISSING.IRX;1", 0, 0);
	check("kept", kept(IRXME_LOAD_MODULE, "cdrom0:\\IRX\\SOUND.IRX;1", 0, 0));
	sceSifLoadModule("host0:IRX/SOUND.IRX", 0, 0);
	for (i = 0; i < 12; i++) ta(i);
	sceSifLoadModule("cdrom0:\\IRX\\SOUND.IRX;1", 0, 0);
	check("end", 1);
}
