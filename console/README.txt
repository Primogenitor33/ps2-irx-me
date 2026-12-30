PS2-IRX-ME: PLAY WITH MODS ON A PS2
===================================

Persona 3 FES (US, SLUS-21621) and Ratchet & Clank (US, SCUS-97199)

You need a PS2 that starts homebrew, wLaunchELF, and a USB drive (MBR; exFAT, or
FAT32 without files over 4 GB) or the PS2's internal hard disk.


SET IT UP

1. Persona 3 FES: copy the output of Aemulus to the drive, at the top or into a
   folder.

2. Copy everything in here to the same place and replace what is there. It has to
   be together:

       irxme.elf    neutrino    mods

   Hard disk: into a normal partition such as +OPL.

3. A game as an ISO file goes next to irxme.elf, with this name:

       p3fes.iso    rac1.iso

   On another drive than irxme.elf, the ISO goes to the top of that drive, and mods
   into the folder mods there. A game that is installed on the hard disk is found by
   itself, whatever its title is.

4. Ratchet & Clank: Aemulus doesn't support it, so put its mods into mods/rac1
   yourself. Changed game files go there with the folders they have in the game.
   Plugins go into mods/rac1/irxme/rac1, with a line each in its plugins.txt.

5. Start irxme.elf in wLaunchELF.

       Up, Down     choose a game          X        start it
       Square       its settings           O        back to the PS2 menu

   The settings say where the game is (disc, USB, hard disk ...), where its mods
   are, and whether it shows for 5 seconds which mods were loaded.


GOOD TO KNOW

irxme.elf makes two files. irxme.cfg next to it has your settings. overlay.vfs in the
folder of a game's mods is where mods save something. Updating doesn't touch them, but
keep your own plugins.txt for Ratchet & Clank.
If the game itself doesn't start, set its mods to "No mods" and try it alone.
Movies can stutter over USB. That is normal, also without mods.
Back up your memory card before you play with mods.
