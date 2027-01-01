// hddfs.irx - irxmefs without Neutrino: makes the mods on the PS2's hard disk readable as "host:", for a game that loads
// this from its own disc. Needs dev9.irx and atad.irx. Doesn't stay if there is no disk or no mods on it, so that
// discfs.irx gets its turn.
#define OWN_DISK
#include "../irxmefs/irxmefs.cpp"
