#include "scenario.h"
void scenario(void)
{
	void *snd = (void *)0x638320;
	sceSifLoadModule("cdrom0:\\IRX\\SOUND.IRX;1", 4, "abc");
	sceSifLoadModule("cdrom0:\\IRX\\MISSING.IRX;1", 0, 0);
	cvFsInit(1, 2, 3);
	cvFsOpen("VOL:ROOT.BIN", 0, 1);
	fsSetDir("VOL:/FIELD");
	cvFsOpen("VOL:A.BIN", 0, 7);
	cvFsOpen("BTL:A.BIN", 0, 7);         /* VOL also moves BTL */
	fsSetDir("BTL:/BATTLE");
	check("kept", kept(0x556048, "BTL:B.BIN", 0, 0));
	cvFsOpen("BTL:NOPE.BIN", 0, 0);
	cvFsOpen("VOL:S.BIN", snd, 0);
	cvFsOpen("CDV:data.cvm", 0, 0);
	cvFsOpen("CDV:/data.cvm", 0, 0);
	cvFsOpen("XYZ:A.BIN", 0, 0);
	n5566d0("BTL:B.BIN");
	n556790("BTL:B.BIN", 0x55);
	n556be8("BGM:M.ADX");
	fsSetDir("ENV:/E");
	n557050("ENV:X.ADX");
	n556b28(5); n556ed0(6); n556f90(7); n566b08(8);
	fsSetDir("CDV:/C");
	cvFsOpen("CDV:Z.BIN", 0, 0);
	/* the caller's name buffer may change after fsSetDir returns */
	n5566d0("VOL:A.BIN");
}
