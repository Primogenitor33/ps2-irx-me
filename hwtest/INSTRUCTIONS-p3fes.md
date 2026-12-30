<!-- Plain text on purpose: it goes into the kit as README.txt. -->
```text
PS2-IRX-ME hardware test, Persona 3 FES (US, SLUS-21621)
========================================================

The self-test and mods have worked on one console so far, an SCPH-50001, with the
ISO on a USB drive. Take your memory cards out for the first tests, or back them up.


YOU NEED

- A PS2 that starts homebrew, and wLaunchELF. For an exFAT drive it has to be a
  version that can read exFAT, such as wLaunchELF_ISR.
- A USB drive. The ISO is larger than 4 GB, so for tests 1 to 3 format it as
  exFAT. For the disc tests 4 and 5 FAT32 is fine too. Use MBR, not GPT. Many
  USB 3 sticks don't work on a PS2; try another one if yours isn't seen.
- The game as an ISO file (a CHD has to be converted first), or the disc.


PREPARE THE DRIVE

1. Copy everything inside the "drive" folder to the top of the USB drive.
2. For tests 1 to 3, copy your ISO there too and call it game.iso.

    game.iso
    irxme-test/      the programs to start
    mods/


RUN THE TESTS, IN THIS ORDER

In wLaunchELF open mass:/irxme-test/ and start one. Switch the console off
between tests.

1-game-only.elf
    Neutrino and the ISO, without PS2-IRX-ME. The game should start.
    If it doesn't, the drive or the ISO is the problem.

2-self-test.elf
    A blue screen with results for about 20 seconds: take a photo. Then the game
    starts. FILM what comes next: the message "Checking memory card" shows two
    lines of numbers instead, for about two seconds.
    Right: around 15 modules, a rising number of frames, and 0 errors.

3-mods.elf
    The game with file replacement and
    the mods in the kit. Play for a while.

4-disc-self-test.elf and 5-disc-mods.elf
    The same as 2 and 3, with the game's disc in the console.

6-mods-log.elf (ISO) and 7-disc-mods-log.elf (disc)
    If the mods don't work in 3 or 5: the same mods, but a blue screen first shows
    what happened to each one. Take a photo.


WHAT THE RESULT MEANS

Black screen, test 1 worked     The loader or a driver hangs. Which test, and did
                                the drive's light blink?
No blue screen, game starts     The loader never ran, or the core didn't load.
FAILED: find the mods folder    The core works, reading the drive doesn't. Check
                                that mods/ is at the top of the drive.
FAILED: anything else           Send the photo.
Errors above 0 in the message   Reading breaks when the game reads at the same
                                time.
White text, "starter"           It says which file is missing.
Movies stutter                  Normal over USB, also in test 1. Movies and music
                                need more than USB can deliver.

Please report: the photo, the film, your console's model number (SCPH-...), and
what drive you used. "Console" on the blue screen is its BIOS version.


CHANGE SOMETHING

Each .elf reads the .txt with the same name. For another drive replace usb by
mx4sio, ata or ilink; these have not been tried in any way. For another file name
change the line -dvd=mass:game.iso. Adding a line with -dbc makes Neutrino show
coloured borders while it starts, which helps to see where it hangs.

Your own mods go into mods/p3fes, in the same layout as next to the game on a PC:
DATA/, BTL/, and plugins in irxme/p3fes/ with a line in plugins.txt. Texture
replacements for PCSX2 have no effect on a console.


THE PS2'S INTERNAL HARD DISK (APA format, as used by HDLoader and OPL)

1. The game has to be installed on it already.
2. Copy the folder drive/mods to any normal partition of the disk, such as +OPL
   or __common. wLaunchELF can do that from a USB drive. Leave irxme-test on
   the USB drive.
3. Open 8-hdd-mods-log.txt and look at the line

       -dvd=hdl:Persona 3 FES

   After hdl: there has to be the title the game was installed with, exactly.
   The name of its partition works too.
4. Start 8-hdd-mods-log.elf. 9-hdd-mods.elf is the same without the blue screen.
   10-disc-hdd-mods-log.elf takes the game from its disc and only the mods from
   the hard disk.

This is new and has never run on a real console.
```
