<!-- Plain text on purpose: it goes into the kit as README.txt. -->
```text
PS2-IRX-ME hardware test, Ratchet & Clank (US, SCUS-97199)
==========================================================

Has run on one console so far, an SCPH-50001 with the disc. Take your memory
cards out, or back them up.

You need a PS2 that starts homebrew, wLaunchELF, and a USB drive (MBR; exFAT, or
FAT32 if your ISO is smaller than 4 GB). The game as an ISO file, or the disc.


PREPARE THE DRIVE

Copy the two folders inside "drive" to the top of the USB drive, and your ISO
next to them, named exactly rac1.iso:

    rac1.iso
    irxme-rac1/      the programs to start
    mods/            everything in here is in the right place already

It can share a drive with the Persona 3 FES kit.


THE TEST

1. In wLaunchELF open mass:/irxme-rac1/ and start

       6-mods-log.elf        with the ISO
       7-disc-mods-log.elf   with the original disc

2. A few lines of text say that Neutrino is being read. Then a blue screen shows
   how each mod loaded. TAKE A PHOTO. Each one should say LOADED, or DONE,
   UNLOADED. Red lines are errors.

3. After 20 seconds the game starts. Play for a while and see whether the
   mods in the kit do what they should.

PLEASE SEND BACK: the photo, whether the game started, which mods
worked, your console's model number and what drive you used.


IF SOMETHING GOES WRONG, start these, each after switching the console off:

    1-game-only.elf       Neutrino and the ISO, without mods. If this fails, the
                          drive or the ISO is the problem.
    2-self-test.elf       Tests the parts one by one and shows the results.
                          4-disc-self-test.elf is the same with the disc.
    3-mods.elf            The mods without the blue screen. 5-disc-mods.elf is
                          the same with the disc.

Movies stutter: normal over USB, also without mods.
Each .elf reads the .txt with the same name. For another drive replace usb in it
by mx4sio, ata or ilink.


THE PS2'S INTERNAL HARD DISK (APA format, as used by HDLoader and OPL)

1. The game has to be installed on it already.
2. Copy the folder drive/mods to any normal partition of the disk, such as +OPL
   or __common. wLaunchELF can do that from a USB drive. Leave irxme-rac1 on
   the USB drive.
3. Open 8-hdd-mods-log.txt and look at the line

       -dvd=hdl:Ratchet & Clank

   After hdl: there has to be the title the game was installed with, exactly.
   The name of its partition works too.
4. Start 8-hdd-mods-log.elf. 9-hdd-mods.elf is the same without the blue screen.
   10-disc-hdd-mods-log.elf takes the game from its disc and only the mods from
   the hard disk.

This is new and has never run on a real console.
```
