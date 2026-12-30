// Stand-ins for functions of the game, for the tests: name, address, id from 16 on.
#pragma once
#define GAME_STAND_INS(X) \
	X(printf, 0x00541760, 16) \
	X(fsSetDir, 0x00101520, 17) \
	X(cvFsInit, 0x00547668, 18) \
	X(cvFsAddDev, 0x00555B10, 19) \
	X(cvFsOpen, 0x00556048, 20) \
	X(n5566d0, 0x005566D0, 21) \
	X(n556790, 0x00556790, 22) \
	X(n556be8, 0x00556BE8, 23) \
	X(n557050, 0x00557050, 24) \
	X(exists, 0x0055BA68, 25) \
	X(n556b28, 0x00556B28, 26) \
	X(n556ed0, 0x00556ED0, 27) \
	X(n556f90, 0x00556F90, 28) \
	X(n566b08, 0x00566B08, 29)
